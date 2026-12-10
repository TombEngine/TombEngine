// Shadow map ("Shadow map" in FRAME_PASSES, the first pass of the frame): the shadow casting objects are drawn into
// the six faces of an omnidirectional cube map around the shadow light (point or spot), stored as a depth array of the
// configured size and sampled with a comparison sampler. The scene pass samples it through the shadow uniforms, which
// also carry the frontend shadow spheres. Skipped when shadows are disabled or no caster was collected, and per face
// when the face holds no caster.

#include "framework.h"
#include "Renderer/Backend/SceneRenderer.h"

#include "Renderer/Backend/GpuTypes.h"
#include "Renderer/RHI/ShaderLibrary.h"
#include "Renderer/Structures/RendererItem.h"
#include "Renderer/Structures/RendererLight.h"
#include "Renderer/Structures/RendererMesh.h"
#include "Renderer/Structures/RendererObject.h"
#include "Specific/configuration.h"
#include "Specific/level.h"

using namespace TEN::Renderer::RHI;
using namespace TEN::Renderer::Structures;

namespace TEN::Renderer::Backend
{
    // Near plane of the cube face projections, in world units.
    constexpr auto SHADOW_NEAR_PLANE = 16.0f;

    // Texels around the caster rectangle of a face read by the 3x3 bilinear filter of Shadows.hlsli (SHADOW_BLUR 1).
    constexpr auto SHADOW_FILTER_MARGIN = 2.0f;

    // UV rectangle (min xy, max zw) of a caster sphere on a cube face, from the corners of its bounding box. A sphere
    // reaching behind the light near plane covers the whole face.
    static Vector4 GetShadowCasterRect(const Matrix& viewProjection, const Vector4& sphere)
    {
        auto rect = Vector4(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);
        for (int i = 0; i < 8; i++)
        {
            auto corner = Vector3(
                sphere.x + ((i & 1) ? sphere.w : -sphere.w),
                sphere.y + ((i & 2) ? sphere.w : -sphere.w),
                sphere.z + ((i & 4) ? sphere.w : -sphere.w));

            auto clip = Vector4::Transform(Vector4(corner.x, corner.y, corner.z, 1.0f), viewProjection);
            if (clip.w < SHADOW_NEAR_PLANE)
                return Vector4(0.0f, 0.0f, 1.0f, 1.0f);

            float u = clip.x / clip.w * 0.5f + 0.5f;
            float v = clip.y / clip.w * -0.5f + 0.5f;
            rect = Vector4(std::min(rect.x, u), std::min(rect.y, v), std::max(rect.z, u), std::max(rect.w, v));
        }

        return rect;
    }

    // Shadow pixel shader of objects, the comparison sampler, the dummy shadow map and texture array, and the shadow map
    // of the default size.
    bool SceneRenderer::CreateShadowResources()
    {
        _objectsShadowPixelShader = LoadShader(*_device, _shaderDirectory, "Objects", "PSShadow");
        if (_objectsShadowPixelShader == nullptr)
            return false;

        // Bilinear LessOrEqual comparison: each tap filters the lit fraction of four texels.
        auto samplerDesc = SamplerDesc{};
        samplerDesc.MipFilter = Filter::Nearest;
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = AddressMode::ClampToEdge;
        samplerDesc.EnableCompare = true;
        samplerDesc.Compare = CompareOp::LessOrEqual;
        samplerDesc.MaxLod = 0.0f;
        samplerDesc.Name = "ShadowComparison";
        _shadowSampler = _device->CreateSampler(samplerDesc);

        // Bound in place of the shadow map while the shadow map itself is the depth target.
        _dummyShadowMap = CreateShadowDepthArray(1, "Shadow.Dummy");

        // Color array bound in place of the sky reflections when no material reflects the sky.
        auto dummyDesc = TextureDesc{};
        dummyDesc.Type = TextureType::Texture2DArray;
        dummyDesc.DepthOrLayers = 2;
        dummyDesc.Format = PixelFormat::RGBA8Unorm;
        dummyDesc.Usage = TextureUsage::ColorTarget | TextureUsage::Sampler;
        dummyDesc.Name = "Dummy.TextureArray";
        _dummyTextureArray = _device->CreateTexture(dummyDesc);

        return (_shadowSampler != nullptr && _dummyShadowMap != nullptr && _dummyTextureArray != nullptr &&
                EnsureShadowMap(GameConfiguration::DEFAULT_SHADOW_MAP_SIZE));
    }

    // Six depth layers, one per cube face, written as depth targets and sampled by the comparison sampler.
    std::unique_ptr<ITexture> SceneRenderer::CreateShadowDepthArray(int size, const char* name)
    {
        auto desc = TextureDesc{};
        desc.Type = TextureType::Texture2DArray;
        desc.Width = size;
        desc.Height = size;
        desc.DepthOrLayers = 6;
        desc.Format = PixelFormat::D32Float;
        desc.Usage = TextureUsage::DepthStencilTarget | TextureUsage::Sampler;
        desc.Name = name;
        return _device->CreateTexture(desc);
    }

    // Recreated when the configured size changes.
    bool SceneRenderer::EnsureShadowMap(int size)
    {
        size = std::max(size, 64);
        if (_shadowMap != nullptr && _shadowMap->GetDesc().Width == size)
            return true;

        _shadowMap = CreateShadowDepthArray(size, "Shadow.CubeMap");
        return (_shadowMap != nullptr);
    }

    // Shadow caster rules: the object must cast shadows, and with the player-only setting only objects marked for player
    // shadows do.
    bool SceneRenderer::IsShadowCaster(int objectID) const
    {
        if (!_isShadowMapActive)
            return false;

        // Moveable slots without an object, or flagged as no shadow, never cast.
        const auto& object = (*_levelGeometry.MoveableObjects)[objectID];
        if (!object.has_value() || object->ShadowType == ShadowMode::None)
            return false;

        return (!_isPlayerShadowOnly || object->ShadowType == ShadowMode::Player);
    }

    // Objects receive shadows only when they do not cast them.
    unsigned int SceneRenderer::GetShadowReceiverMask(int objectID) const
    {
        const auto& object = (*_levelGeometry.MoveableObjects)[objectID];
        return (object.has_value() && object->ShadowType == ShadowMode::None) ? SHADOWABLE_MASK : 0;
    }

    // Copies the object draws collected since firstDraw into the shadow draw list, tagged with the caster bounds used to
    // cull them per cube face.
    void SceneRenderer::MarkShadowCasterDraws(int firstDraw, const Vector4& bounds)
    {
        int firstShadowDraw = (int)_shadowDraws.size();
        _shadowDraws.insert(_shadowDraws.end(), _objectDraws.begin() + firstDraw, _objectDraws.end());
        for (int i = firstShadowDraw; i < (int)_shadowDraws.size(); i++)
            _shadowDraws[i].Bounds = bounds;
    }

    // Sphere enclosing the meshes of an item at its interpolated pose, for the culling of the shadow map faces.
    Vector4 SceneRenderer::GetItemBounds(const RendererItem& item, float margin) const
    {
        // The largest axis length of the world matrix approximates its uniform scale, so mesh radii stay conservative.
        const auto& world = item.InterpolatedWorld;
        float scale = std::max({ world.Right().Length(), world.Up().Length(), world.Backward().Length() });

        auto bounds = BoundingSphere(world.Translation(), 0.0f);
        int meshCount = std::min((int)item.MeshIndex.size(), (int)BONE_COUNT_MAX);
        for (int i = 0; i < meshCount; i++)
        {
            const auto& sphere = (*_levelGeometry.Meshes)[item.MeshIndex[i]]->Sphere;
            auto meshSphere = BoundingSphere(Vector3::Transform(sphere.Center, item.InterpolatedAnimationTransforms[i] * world), sphere.Radius * scale);
            BoundingSphere::CreateMerged(bounds, bounds, meshSphere);
        }

        return Vector4(bounds.Center.x, bounds.Center.y, bounds.Center.z, bounds.Radius + margin);
    }

    // Bounding box of the blob shadow spheres, computed once per frame; left unset if any sphere is not finite. The
    // margin covers rounding when the shader evaluates a sphere.
    static void SetBlobShadowBounds(GpuShadowUniforms& uniforms)
    {
        if (uniforms.SphereCount == 0)
            return;

        auto boundsMin = Vector3(FLT_MAX, FLT_MAX, FLT_MAX);
        auto boundsMax = -boundsMin;
        for (int i = 0; i < uniforms.SphereCount; i++)
        {
            const auto& sphere = uniforms.Spheres[i];
            if (!std::isfinite(sphere.x) || !std::isfinite(sphere.y) || !std::isfinite(sphere.z) || !std::isfinite(sphere.w))
                return;

            auto center = Vector3(sphere);
            float scale = std::max({ std::abs(sphere.x), std::abs(sphere.y), std::abs(sphere.z), std::abs(sphere.w) });
            float radius = std::max(sphere.w, 0.0f) + std::max(1.0f, scale * 0.000002f);
            auto extent = Vector3(radius, radius, radius);
            boundsMin = Vector3::Min(boundsMin, center - extent);
            boundsMax = Vector3::Max(boundsMax, center + extent);
        }

        uniforms.BlobShadowBoundsMin = Vector4(boundsMin, 1.0f);
        uniforms.BlobShadowBoundsMax = Vector4(boundsMax, 0.0f);
    }

    // Cube face view projections as in the frontend, and the uniforms read by the scene shaders.
    // Runs after the object collection, which fills the shadow draws, and before the frame passes.
    void SceneRenderer::PrepareShadows(const FrameEnvironment& environment, float interpolationFactor)
    {
        // Look and up directions per cube face, in layer order of the shadow map array (-X, +X, -Y, +Y, +Z, -Z).
        static constexpr Vector3 FORWARD_VECTORS[6] =
        {
            Vector3(-1.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, -1.0f, 0.0f),
            Vector3(0.0f, 1.0f, 0.0f), Vector3(0.0f, 0.0f, 1.0f), Vector3(0.0f, 0.0f, -1.0f)
        };
        static constexpr Vector3 UP_VECTORS[6] =
        {
            Vector3(0.0f, -1.0f, 0.0f), Vector3(0.0f, -1.0f, 0.0f), Vector3(0.0f, 0.0f, -1.0f),
            Vector3(0.0f, 0.0f, 1.0f), Vector3(0.0f, -1.0f, 0.0f), Vector3(0.0f, -1.0f, 0.0f)
        };

        // Shadow spheres are filled before the early exit below, so they are present even without a shadow map.
        _shadowUniforms = GpuShadowUniforms{};
        _shadowUniforms.SphereCount = std::min(environment.ShadowSphereCount, SHADOW_SPHERES_MAX);
        memcpy(_shadowUniforms.Spheres, environment.ShadowSpheres, sizeof(Vector4) * _shadowUniforms.SphereCount);
        SetBlobShadowBounds(_shadowUniforms);

        const auto* light = environment.ShadowLight;
        if (light == nullptr || (light->Type != LightType::Point && light->Type != LightType::Spot) || _shadowDraws.empty() ||
            !EnsureShadowMap(environment.ShadowMapSize))
        {
            return;
        }

        _shadowUniforms.ShadowLight = ToGpuLight(*light, interpolationFactor, 1.0f);
        _shadowUniforms.CastShadows = 1;
        _shadowUniforms.ShadowMapSize = _shadowMap->GetDesc().Width;

        // A 90 degree square frustum per face tiles the full cube; the far plane is the light range.
        auto position = _shadowUniforms.ShadowLight.Position;
        auto projection = Matrix::CreatePerspectiveFieldOfView(PI / 2.0f, 1.0f, SHADOW_NEAR_PLANE, light->Out);
        for (int face = 0; face < 6; face++)
        {
            auto view = Matrix::CreateLookAt(position, position + FORWARD_VECTORS[face] * BLOCK(10), UP_VECTORS[face]);
            _shadowUniforms.LightViewProjections[face] = view * projection;
            _shadowFaceFrustums[face].Update(view, projection);
        }

        PrepareShadowFaces();
    }

    // Faces that hold casters and the rectangle the casters cover on each, from the caster spheres culled as in
    // RenderShadowMap. Faces without casters are neither cleared nor drawn, and the shaders treat them as lit.
    void SceneRenderer::PrepareShadowFaces()
    {
        float margin = SHADOW_FILTER_MARGIN / (float)_shadowUniforms.ShadowMapSize;
        auto emptyRect = Vector4(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);

        _shadowUniforms.ShadowFaceMask = 0;
        for (int face = 0; face < 6; face++)
        {
            auto rect = emptyRect;
            auto lastBounds = Vector4(0.0f, 0.0f, 0.0f, -FLT_MAX);
            const auto& viewProjection = _shadowUniforms.LightViewProjections[face];

            for (const auto& draw : _shadowDraws)
            {
                // Draws of one caster share its sphere.
                if (draw.Bounds == lastBounds)
                    continue;

                lastBounds = draw.Bounds;

                auto casterRect = Vector4(0.0f, 0.0f, 1.0f, 1.0f);
                if (draw.Bounds.w >= 0.0f)
                {
                    if (!_shadowFaceFrustums[face].SphereInFrustum(Vector3(draw.Bounds), draw.Bounds.w))
                        continue;

                    casterRect = GetShadowCasterRect(viewProjection, draw.Bounds);
                }

                rect = Vector4(std::min(rect.x, casterRect.x), std::min(rect.y, casterRect.y), std::max(rect.z, casterRect.z), std::max(rect.w, casterRect.w));
            }

            if (rect.x > rect.z)
                continue;

            _shadowUniforms.ShadowFaceMask |= (1 << face);
            _shadowUniforms.ShadowFaceBounds[face] = Vector4(
                std::max(rect.x - margin, 0.0f), std::max(rect.y - margin, 0.0f),
                std::min(rect.z + margin, 1.0f), std::min(rect.w + margin, 1.0f));
        }
    }

    // One pass per cube face that holds casters, with the instanced draws of the opaque and alpha tested shadow caster
    // buckets. Each face writes its depth layer of the shadow map.
    void SceneRenderer::RenderShadowMap(ICommandBuffer& commandBuffer)
    {
        if (!_shadowUniforms.CastShadows)
            return;

        // The camera vertex uniforms are copied per face with only the view projection replaced.
        const auto& cameraUniforms = _frameVertexUniforms;
        _isRenderingShadowMap = true;

        // Opaque casters use the variant without clip, which keeps early depth testing.
        auto* alphaTestedPipeline = GetScenePipeline(SceneShader::ObjectsShadow, BlendMode::Opaque);
        auto* opaquePipeline = GetScenePipeline(SceneShader::ObjectsShadow, BlendMode::Opaque, false);
        IBuffer* storageBuffers[4] = { _animatedFramesBuffer.get(), _animatedSetsBuffer.get(), _instanceBuffer.Buffer.get(), _boneBuffer.Buffer.get() };

        for (int face = 0; face < 6; face++)
        {
            if ((_shadowUniforms.ShadowFaceMask & (1 << face)) == 0)
                continue;

            auto faceUniforms = cameraUniforms;
            faceUniforms.ViewProjection = _shadowUniforms.LightViewProjections[face];
            commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 0, &faceUniforms, sizeof(faceUniforms));

            // Cleared to 1.0, the far value, for texels no caster covers.
            auto depthTarget = DepthTargetInfo{};
            depthTarget.Texture = _shadowMap.get();
            depthTarget.Layer = face;
            depthTarget.ClearDepth = 1.0f;

            auto* renderPass = commandBuffer.BeginRenderPass(nullptr, 0, &depthTarget);
            const IGraphicsPipeline* boundPipeline = nullptr;
            auto state = BucketBindState{};
            for (const auto& draw : _shadowDraws)
            {
                const auto& bucket = *draw.Bucket;
                if (bucket.BlendMode != BlendMode::Opaque && bucket.BlendMode != BlendMode::AlphaTest)
                    continue;

                // Casters outside the face frustum, including those beyond the light range, are skipped.
                if (draw.Bounds.w >= 0.0f && !_shadowFaceFrustums[face].SphereInFrustum(Vector3(draw.Bounds), draw.Bounds.w))
                    continue;

                auto* pipeline = (bucket.BlendMode == BlendMode::AlphaTest) ? alphaTestedPipeline : opaquePipeline;
                if (pipeline != boundPipeline)
                {
                    renderPass->BindPipeline(pipeline);
                    renderPass->BindVertexStorageBuffers(0, storageBuffers, 4);
                    BindScenePixelStorage(*renderPass);
                    BindLevelGeometry(*renderPass, MeshSource::Moveables, true);
                    boundPipeline = pipeline;
                    state = BucketBindState{};
                }

                const auto& pages = (draw.Source == MeshSource::Statics) ? _staticTextures : _moveableTextures;
                BindBucket(commandBuffer, *renderPass, bucket, pages, bucket.BlendMode, 0, BucketDrawInfo{}, state);
                DrawBucket(*renderPass, draw.Source, bucket, draw.InstanceCount, draw.FirstInstance);
            }

            commandBuffer.EndRenderPass();
        }

        // Restore the camera view projection for the following passes.
        commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 0, &cameraUniforms, sizeof(cameraUniforms));
        _isRenderingShadowMap = false;
    }
}
