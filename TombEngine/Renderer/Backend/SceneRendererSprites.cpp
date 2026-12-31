// Sprites (not a frame pass of their own): the unsorted sprites of the view and the classic sky sprites are expanded
// into GpuSprite records (four world space corners, colors and UVs) in a frame storage buffer, and drawn as instanced
// quads in runs sharing texture and state. Unsorted sprites draw in the distortion and scene passes, sky sprites in the
// sky pass; sorted sprites are drawn with the sorted faces.

#include "framework.h"
#include "Renderer/Backend/SceneRenderer.h"

#include "Game/camera.h"
#include "Renderer/Backend/GpuTypes.h"
#include "Renderer/ConstantBuffers/AtmosphericSkyBuffer.h"
#include "Renderer/RHI/ShaderLibrary.h"
#include "Renderer/Scene/RenderView.h"
#include "Renderer/Structures/RendererSprite.h"
#include "Renderer/Structures/RendererSpriteToDraw.h"
#include "Specific/level.h"
#include "Specific/Parallel.h"

using namespace TEN::Renderer::RHI;
using namespace TEN::Renderer::Structures;
using namespace TEN::Utils;

namespace TEN::Renderer::Backend
{
    // Same layout as SpriteUniforms in Sprites.hlsl.
    struct SpriteUniforms
    {
        unsigned int IsSoftParticle    = 0;
        unsigned int RenderType        = 0;
        float        NearPlane         = 1.0f;
        float        FarPlane          = 1.0f;
        float        Time              = 0.0f;
        float        MoonDiskCosRadius = 2.0f; // Above 1: no moon disc hides the sky sprites.
        float        Padding0          = 0.0f;
        float        Padding1          = 0.0f;
        Vector3      MoonDirection     = Vector3::Zero;
        float        Padding2          = 0.0f;
    };

    // Corner order of the sprite quads: top left, top right, bottom right, bottom left.
    constexpr unsigned int SPRITE_CORNER_INDICES[6] = { 0, 1, 3, 2, 3, 1 };

    // RGBA8 color, red in the low byte.
    static unsigned int PackSpriteColor(const Vector4& color)
    {
        auto toByte = [](float value) { return (unsigned int)(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f); };
        return toByte(color.x) | (toByte(color.y) << 8) | (toByte(color.z) << 16) | (toByte(color.w) << 24);
    }

    // Unit quad to world transform of a billboard type sprite. Mirrors pass the reflected sprite position.
    static Matrix GetSpriteWorldMatrix(const RendererSpriteToDraw& sprite, const Vector3& position, const RenderView& view)
    {
        auto scaleMatrix = Matrix::CreateScale(sprite.Width * sprite.Scale, sprite.Height * sprite.Scale, sprite.Scale);

        switch (sprite.Type)
        {
        case SpriteType::Billboard:
        {
            auto cameraUp = Vector3(view.Camera.View._12, view.Camera.View._22, view.Camera.View._32);
            return scaleMatrix * Matrix::CreateRotationZ(sprite.Rotation) * Matrix::CreateBillboard(position, Camera.pos.ToVector3(), cameraUp);
        }

        case SpriteType::CustomBillboard:
        {
            auto quadForward = Vector3(0.0f, 0.0f, 1.0f);
            return scaleMatrix * Matrix::CreateConstrainedBillboard(position, Camera.pos.ToVector3(), sprite.ConstrainAxis, nullptr, &quadForward);
        }

        case SpriteType::LookAtBillboard:
        {
            // Not camera facing: the quad is oriented along the fixed look at axis.
            auto rotation = Matrix::CreateRotationZ(sprite.Rotation) * Matrix::CreateLookAt(Vector3::Zero, sprite.LookAtAxis, Vector3::UnitZ);
            return scaleMatrix * rotation * Matrix::CreateTranslation(position);
        }

        default:
            return Matrix::Identity;
        }
    }

    // Corners of a camera facing sprite, as the unit quad transformed by GetSpriteWorldMatrix but without building
    // the scale, rotation and billboard matrices: the quad spans the right and up axes of the billboard.
    static void GetBillboardCorners(const RendererSpriteToDraw& sprite, const Vector3& position, const RenderView& view, Vector3* corners)
    {
        constexpr Vector2 UNIT_CORNERS[4] = { Vector2(-0.5f, 0.5f), Vector2(0.5f, 0.5f), Vector2(0.5f, -0.5f), Vector2(-0.5f, -0.5f) };

        auto cameraUp = Vector3(view.Camera.View._12, view.Camera.View._22, view.Camera.View._32);
        auto billboard = Matrix::CreateBillboard(position, Camera.pos.ToVector3(), cameraUp);
        auto right = Vector3(billboard._11, billboard._12, billboard._13);
        auto up = Vector3(billboard._21, billboard._22, billboard._23);

        float sine = std::sin(sprite.Rotation);
        float cosine = std::cos(sprite.Rotation);
        float width = sprite.Width * sprite.Scale;
        float height = sprite.Height * sprite.Scale;

        for (int i = 0; i < 4; i++)
        {
            float x = UNIT_CORNERS[i].x * width;
            float y = UNIT_CORNERS[i].y * height;
            corners[i] = position + right * (x * cosine - y * sine) + up * (x * sine + y * cosine);
        }
    }

    // Sprite shaders, the static corner index buffer of the quads and the linear clamp sampler.
    bool SceneRenderer::CreateSpriteResources()
    {
        _spritesVertexShader = LoadShader(*_device, _shaderDirectory, "Sprites", "VS");
        _spritesPixelShader = LoadShader(*_device, _shaderDirectory, "Sprites", "PS");
        _skySpritesPixelShader = LoadShader(*_device, _shaderDirectory, "Sprites", "PSSky");
        if (_spritesVertexShader == nullptr || _spritesPixelShader == nullptr || _skySpritesPixelShader == nullptr)
            return false;

        _spriteCornerBuffer = _device->CreateBuffer(BufferDesc{ (int)sizeof(SPRITE_CORNER_INDICES), 0, BufferUsage::Vertex, "Sprite.Corners" });
        if (_spriteCornerBuffer == nullptr)
            return false;

        UploadBuffer(_spriteCornerBuffer.get(), SPRITE_CORNER_INDICES, (int)sizeof(SPRITE_CORNER_INDICES));

        auto samplerDesc = SamplerDesc{};
        samplerDesc.AddressU = samplerDesc.AddressV = samplerDesc.AddressW = AddressMode::ClampToEdge;
        samplerDesc.Name = "LinearClamp";
        _linearClampSampler = _device->CreateSampler(samplerDesc);
        return (_linearClampSampler != nullptr);
    }

    // Sprites reference level atlas pages; the page index comes from the level sprite table.
    ITexture* SceneRenderer::GetSpriteTexture(const RendererSprite* sprite) const
    {
        if (sprite == nullptr || _levelGeometry.Sprites == nullptr)
            return nullptr;

        // Particles with the video sprite ID show the background video, with whole frame UVs.
        if (sprite == _videoSprite)
            return _isVideoActive ? _videoTexture.get() : nullptr;

        if (sprite == _whiteSprite)
            return (_whiteSpriteTexture != nullptr) ? _whiteSpriteTexture.get() : _whiteTexture.get();

        int spriteIndex = (int)(sprite - _levelGeometry.Sprites->data());
        if (spriteIndex < 0 || spriteIndex >= (int)g_Level.Sprites.size())
            return nullptr;

        int page = g_Level.Sprites[spriteIndex].tile;
        if (page < 0 || page >= (int)_spriteTextures.size())
            return nullptr;

        return _spriteTextures[page].ColorMap.get();
    }

    // Sprites that blend over the scene without adding or subtracting light (opaque, alpha test and alpha blended ones,
    // such as smoke) are lit by the dynamic lights of the view; laser effects keep their own colors.
    static bool IsLitSprite(const RendererSpriteToDraw& sprite)
    {
        if (sprite.renderType != SpriteRenderType::Default)
            return false;

        return (sprite.BlendMode == BlendMode::Opaque || sprite.BlendMode == BlendMode::AlphaTest || sprite.BlendMode == BlendMode::AlphaBlend ||
                sprite.BlendMode == BlendMode::FastAlphaBlend || sprite.BlendMode == BlendMode::PremultipliedAlphaBlend);
    }

    // Light of the point and spot lights of the view at a position, without a surface normal: particles are lit from
    // every side. Reads the dynamic light slice that CollectObjects writes first into the frame light buffer; per sprite
    // on the CPU, which costs far less than per pixel on the GPU for overdrawn particles.
    Vector3 SceneRenderer::GetSpriteLight(const Vector3& position) const
    {
        auto lighting = Vector3::Zero;
        int count = _roomLightCount & LIGHT_COUNT_MASK;
        const auto* lights = (const GpuLight*)_lightData.data();
        for (int i = 0; i < count; i++)
        {
            const auto& light = lights[i];
            if (light.Type != (unsigned int)LightType::Point && light.Type != (unsigned int)LightType::Spot)
                continue;

            auto lightVector = light.Position - position;
            float distanceSquared = lightVector.LengthSquared();
            if (distanceSquared >= (light.Out * light.Out))
                continue;

            float distance = std::sqrt(distanceSquared);
            float attenuation = std::clamp((light.Out - distance) / std::max(light.Out - light.In, 1.0f), 0.0f, 1.0f);
            if (light.Type == (unsigned int)LightType::Spot && distance > 0.0f)
            {
                float cosine = (-lightVector / distance).Dot(light.Direction);
                attenuation *= std::clamp((cosine - light.OutRange) / std::max(light.InRange - light.OutRange, 0.0001f), 0.0f, 1.0f);
            }

            lighting += light.Color * (light.Intensity * attenuation);
        }

        return lighting;
    }

    // As in the frontend, a mirror reflects the corners of 3D sprites, and the position of billboards,
    // which still face the camera. Returns false when the frame sprite capacity is exhausted.
    // Unmirrored sprites only reserve their record here, as ExpandSprites writes all of them in parallel at the end of
    // the collection.
    bool SceneRenderer::AddSprite(const RendererSpriteToDraw& sprite, const RenderView& view, const RendererMirror* mirror)
    {
        int spriteIndex = (int)(_spriteData.size() / sizeof(GpuSprite));
        if (spriteIndex >= INSTANCE_INDEX_COUNT)
            return false;

        _spriteData.resize(_spriteData.size() + sizeof(GpuSprite));
        // Mirror rendering re-adds sprites from their sources, reflected.
        _spriteSources.push_back(&sprite);

        if (mirror != nullptr)
            WriteSprite(sprite, view, mirror, ((GpuSprite*)_spriteData.data())[spriteIndex]);

        return true;
    }

    // Writes the records of the sprites reserved by AddSprite without a mirror, from the first sprite to the end.
    void SceneRenderer::ExpandSprites(int firstSprite, const RenderView& view)
    {
        constexpr auto PARALLEL_SPRITE_COUNT_MIN = 1024;

        int count = (int)_spriteSources.size() - firstSprite;
        if (count <= 0)
            return;

        auto* gpuSprites = (GpuSprite*)_spriteData.data();
        auto expand = [&](int start, int end)
        {
            for (int i = start; i < end; i++)
                WriteSprite(*_spriteSources[firstSprite + i], view, nullptr, gpuSprites[firstSprite + i]);
        };

        if (count < PARALLEL_SPRITE_COUNT_MIN)
            expand(0, count);
        else
            g_Parallel.AddTasks(count, expand).wait();
    }

    // Four world space corners, colors and UVs of a sprite. Only reads frame data, so sprites can be written in parallel.
    void SceneRenderer::WriteSprite(const RendererSpriteToDraw& sprite, const RenderView& view, const RendererMirror* mirror, GpuSprite& gpuSprite) const
    {
        Vector3 corners[4];
        if (sprite.Type == SpriteType::ThreeD)
        {
            corners[0] = sprite.vtx1;
            corners[1] = sprite.vtx2;
            corners[2] = sprite.vtx3;
            corners[3] = sprite.vtx4;
            if (mirror != nullptr)
            {
                for (auto& corner : corners)
                    corner = Vector3::Transform(corner, mirror->ReflectionMatrix);
            }
        }
        else if (sprite.Type == SpriteType::Billboard)
        {
            auto position = (mirror != nullptr) ? Vector3::Transform(sprite.pos, mirror->ReflectionMatrix) : sprite.pos;
            GetBillboardCorners(sprite, position, view, corners);
        }
        else
        {
            auto position = (mirror != nullptr) ? Vector3::Transform(sprite.pos, mirror->ReflectionMatrix) : sprite.pos;
            auto world = GetSpriteWorldMatrix(sprite, position, view);
            // Corners of the unit quad, in the order of SPRITE_CORNER_INDICES.
            corners[0] = Vector3::Transform(Vector3(-0.5f, 0.5f, 0.0f), world);
            corners[1] = Vector3::Transform(Vector3(0.5f, 0.5f, 0.0f), world);
            corners[2] = Vector3::Transform(Vector3(0.5f, -0.5f, 0.0f), world);
            corners[3] = Vector3::Transform(Vector3(-0.5f, -0.5f, 0.0f), world);
        }

        // Colors and UVs are per corner, in the same order as the corners.
        Vector4 colors[4] = { sprite.c1, sprite.c2, sprite.c3, sprite.c4 };
        const auto* uv = sprite.Sprite->UV;

        // Lit sprites brighten near the dynamic lights of the view, evaluated once at the center of the sprite.
        if (mirror == nullptr && IsLitSprite(sprite))
        {
            auto light = GetSpriteLight((corners[0] + corners[1] + corners[2] + corners[3]) * 0.25f);
            if (light != Vector3::Zero)
            {
                for (auto& color : colors)
                {
                    color.x = std::min(color.x * (1.0f + light.x), 1.0f);
                    color.y = std::min(color.y * (1.0f + light.y), 1.0f);
                    color.z = std::min(color.z * (1.0f + light.z), 1.0f);
                }
            }
        }

        for (int i = 0; i < 4; i++)
            gpuSprite.Corners[i] = GpuSpriteCorner{ corners[i], PackSpriteColor(colors[i]) };

        gpuSprite.UVX = Vector4(uv[0].x, uv[1].x, uv[2].x, uv[3].x);
        gpuSprite.UVY = Vector4(uv[0].y, uv[1].y, uv[2].y, uv[3].y);
    }

    // Sprites the frontend does not sort (opaque, alpha test, additive, distortion). The frontend SortAndPrepareSprites
    // already ordered them by sprite and blend mode, so consecutive sprites merge into few instanced draws.
    void SceneRenderer::CollectSprites(const RenderView& view)
    {
        _spriteData.clear();
        _spriteSources.clear();
        _spriteDraws.clear();

        // Alpha blended sprites are not in the batched list: they are sorted with the faces.
        for (int spriteToDraw : view.BatchedSprites)
        {
            const auto& sprite = view.SpritesToDraw[spriteToDraw];
            auto* texture = GetSpriteTexture(sprite.Sprite);
            if (texture == nullptr)
                continue;

            int spriteIndex = (int)(_spriteData.size() / sizeof(GpuSprite));
            if (!AddSprite(sprite, view))
                break;

            const auto* last = _spriteDraws.empty() ? nullptr : &_spriteDraws.back();
            if (last == nullptr || last->Texture != texture || last->BlendMode != sprite.BlendMode ||
                last->IsSoftParticle != sprite.SoftParticle || last->RenderType != (int)sprite.renderType)
            {
                _spriteDraws.push_back(SpriteDraw{ texture, sprite.BlendMode, spriteIndex, 0, sprite.SoftParticle, (int)sprite.renderType });
            }

            _spriteDraws.back().SpriteCount++;
        }
    }

    // Additive runs of the classic sky sprites; they never belong to mirrors or sorted draws.
    void SceneRenderer::CollectSkySprites(const RenderView& view, const FrameEnvironment& environment)
    {
        _skySpriteDraws.clear();
        _skySunDraws.clear();

        if (environment.SkySprites != nullptr)
        {
            for (const auto& sprite : *environment.SkySprites)
            {
                if (!AddSkySprite(sprite, view, _skySpriteDraws))
                    break;
            }
        }

        if (environment.SkySunSprite != nullptr)
            AddSkySprite(*environment.SkySunSprite, view, _skySunDraws);
    }

    // Returns false when the sprite buffer is full.
    bool SceneRenderer::AddSkySprite(const RendererSpriteToDraw& sprite, const RenderView& view, std::vector<SpriteDraw>& draws)
    {
        auto* texture = GetSpriteTexture(sprite.Sprite);
        if (texture == nullptr)
            return true;

        int spriteIndex = (int)(_spriteData.size() / sizeof(GpuSprite));
        if (!AddSprite(sprite, view))
            return false;

        if (draws.empty() || draws.back().Texture != texture)
            draws.push_back(SpriteDraw{ texture, BlendMode::Additive, spriteIndex, 0 });

        draws.back().SpriteCount++;
        return true;
    }

    // Stars and meteors: the moon disc of the atmospheric sky hides the stars and meteors behind it.
    void SceneRenderer::SetSkySpriteMoon(Vector3& direction, float& diskCosRadius) const
    {
        if (_atmosphericSkyUniforms == nullptr || !_frameEnvironment->SkyEffects.IsDomeDrawn)
            return;

        const auto& sky = *(const ConstantBuffers::CAtmosphericSkyBuffer*)_atmosphericSkyUniforms;
        if (sky.MoonEnabled <= 0.5f || sky.MoonVisibility <= 0.01f)
            return;

        direction = sky.MoonDirection;
        direction.Normalize();
        diskCosRadius = sky.MoonDiskCosRadius;
    }

    // One instanced draw of six corner indices per sprite. Pipeline, buffers and textures are rebound only when they
    // change from the previous run.
    void SceneRenderer::DrawSpriteRun(ICommandBuffer& commandBuffer, IRenderPass& renderPass, const SpriteDraw& draw,
                                     const IGraphicsPipeline*& lastPipeline, const ITexture*& lastTexture, bool isSky, DrawCategory category)
    {
        auto* pipeline = GetScenePipeline(isSky ? SceneShader::SkySprites : SceneShader::Sprites, draw.BlendMode);
        if (pipeline != lastPipeline)
        {
            renderPass.BindPipeline(pipeline);

            IBuffer* spriteBuffer = _spriteBuffer.Buffer.get();
            renderPass.BindVertexStorageBuffers(0, &spriteBuffer, 1);

            BufferBinding vertexBindings[2] = { { _spriteCornerBuffer.get(), 0 }, { _instanceIndexBuffer.get(), 0 } };
            renderPass.BindVertexBuffers(0, vertexBindings, 2);

            lastPipeline = pipeline;
            // A new pipeline also rebinds the textures of the run.
            lastTexture = nullptr;
        }

        // Opaque and alpha test share a pipeline, so the threshold is pushed with every run.
        auto pixelUniforms = DrawPixelUniforms{};
        pixelUniforms.AlphaThreshold = (draw.BlendMode == BlendMode::AlphaTest) ? ALPHA_TEST_THRESHOLD : 0.0f;
        pixelUniforms.BlendMode = (unsigned int)draw.BlendMode;
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 1, &pixelUniforms, sizeof(pixelUniforms));

        if (draw.Texture != lastTexture)
        {
            // Sky sprites read the cloud layers of the previous frame, transparent before the first layer draw.
            auto* cloudLayerA = (_cloudTargets[0] != nullptr) ? _cloudTargets[0].get() : _blackTexture.get();
            auto* cloudLayerB = (_cloudTargets[1] != nullptr) ? _cloudTargets[1].get() : _blackTexture.get();
            TextureSamplerBinding bindings[4] =
            {
                { draw.Texture, _isPointFilterEnabled ? _pointClampSampler.get() : _linearClampSampler.get() },
                { _sceneDepthCopy.get(), _pointClampSampler.get() },
                { cloudLayerA, _linearClampSampler.get() },
                { cloudLayerB, _linearClampSampler.get() }
            };
            renderPass.BindPixelSamplers(0, bindings, isSky ? 4 : 2);
            lastTexture = draw.Texture;
        }

        auto spriteUniforms = SpriteUniforms{ draw.IsSoftParticle ? 1u : 0u, (unsigned int)draw.RenderType, _nearPlane, _farPlane, _time };
        if (isSky)
            SetSkySpriteMoon(spriteUniforms.MoonDirection, spriteUniforms.MoonDiskCosRadius);

        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 3, &spriteUniforms, sizeof(spriteUniforms));

        CountDraw(category, draw.SpriteCount * 2);
        // Six corner indices per instance; the first instance is the index of the first sprite of the run.
        renderPass.Draw(6, draw.SpriteCount, 0, draw.FirstSprite);
    }

    // Opaque and alpha test sprites belong to the opaque pass, where they also write depth; the other runs draw in the
    // pass matching their blend mode.
    void SceneRenderer::DrawSprites(ICommandBuffer& commandBuffer, IRenderPass& renderPass, ScenePass pass, bool isMirrored)
    {
        constexpr const char* GROUP_NAMES[] = { "Sprites prepass", "Opaque sprites", "Sprites alpha edges", "Additive sprites", "Distortion sprites" };

        const auto& draws = isMirrored ? _mirrorSpriteDraws : _spriteDraws;
        if (draws.empty())
            return;

        commandBuffer.PushDebugGroup(GROUP_NAMES[(int)pass]);

        const IGraphicsPipeline* lastPipeline = nullptr;
        const ITexture* lastTexture = nullptr;
        for (const auto& draw : draws)
        {
            bool isOpaque = (draw.BlendMode == BlendMode::Opaque || draw.BlendMode == BlendMode::AlphaTest);
            if (isOpaque ? (pass == ScenePass::Opaque) : (GetPassBlendMode(pass) == draw.BlendMode))
                DrawSpriteRun(commandBuffer, renderPass, draw, lastPipeline, lastTexture);
        }

        commandBuffer.PopDebugGroup();
    }
}
