// Sky pass ("Sky" in FRAME_PASSES, after the distortion pass and before the scene pass): clears the full resolution
// scene target to the fog color and, when a sky room is visible, draws the sky background, the volumetric cloud
// layers, the sun and moon discs, the aurora, the horizon meshes and the god rays. The scene pass then loads the
// result. Clouds raymarch at the resolution chosen by the frontend, god rays at half resolution. The dust storm,
// drawn later inside the scene pass, also lives here.

#include "framework.h"
#include "Renderer/Backend/SceneRenderer.h"

#include <glm/gtc/packing.hpp>

#include "Renderer/RHI/ShaderLibrary.h"
#include "Renderer/Scene/RenderView.h"

using namespace TEN::Renderer::RHI;

namespace TEN::Renderer::Backend
{
    // Same layout as CloudCameraUniforms in Shaders/VolumetricClouds.hlsl.
    struct CloudCameraUniforms
    {
        Matrix  InverseView       = Matrix::Identity;
        Matrix  InverseProjection = Matrix::Identity;
        Vector4 CameraPosition    = Vector4::Zero;
    };

    // Raymarch, composite and sun occlusion pipelines, plus the 1x1 occlusion targets read back for the lens flares.
    bool SceneRenderer::CreateCloudResources()
    {
        _cloudVertexShader = LoadShader(*_device, _shaderDirectory, "VolumetricClouds", "VS");
        _cloudCompositePixelShader = LoadShader(*_device, _shaderDirectory, "VolumetricClouds", "PSCloudComposite");
        _cloudOcclusionPixelShader = LoadShader(*_device, _shaderDirectory, "VolumetricClouds", "PSCloudOcclusion");
        if (_cloudVertexShader == nullptr || _cloudCompositePixelShader == nullptr || _cloudOcclusionPixelShader == nullptr)
            return false;

        // Both passes are opaque fullscreen triangles: the composite shader blends with its copy of the scene.
        auto desc = GraphicsPipelineDesc{};
        desc.VertexShader = _cloudVertexShader.get();
        desc.Rasterizer.Cull = RHI::CullMode::None;
        desc.DepthStencil.EnableDepthTest = false;
        desc.DepthStencil.EnableDepthWrite = false;
        desc.NumColorTargets = 1;
        desc.ColorTargets[0].Format = PixelFormat::RGBA16Float;
        desc.Name = "Clouds.Raymarch";

        // Same order as the options of the raymarch TEN_SHADER line, which name the compiled variants.
        constexpr const char* RAYMARCH_OPTION_NAMES[] = { "CLOUD_LOW_QUALITY", "CLOUD_NO_LIGHTNING", "CLOUD_NO_MORPH" };
        for (int variant = 0; variant < CLOUD_RAYMARCH_VARIANT_COUNT; variant++)
        {
            auto name = std::string();
            for (int option = 0; option < (int)std::size(RAYMARCH_OPTION_NAMES); option++)
            {
                if (variant & (1 << option))
                    name += (name.empty() ? "" : ".") + std::string(RAYMARCH_OPTION_NAMES[option]);
            }

            _cloudRaymarchPixelShaders[variant] = LoadShader(*_device, _shaderDirectory, "VolumetricClouds", "PS", name);
            if (_cloudRaymarchPixelShaders[variant] == nullptr)
                return false;

            desc.PixelShader = _cloudRaymarchPixelShaders[variant].get();
            _cloudRaymarchPipelines[variant] = _device->CreateGraphicsPipeline(desc);
            if (_cloudRaymarchPipelines[variant] == nullptr)
                return false;
        }

        desc.PixelShader = _cloudCompositePixelShader.get();
        desc.ColorTargets[0].Format = SCENE_COLOR_FORMAT;
        desc.Name = "Clouds.Composite";
        _cloudCompositePipeline = _device->CreateGraphicsPipeline(desc);

        desc.PixelShader = _cloudOcclusionPixelShader.get();
        desc.ColorTargets[0].Format = PixelFormat::R32Float;
        desc.Name = "Clouds.Occlusion";
        _cloudOcclusionPipeline = _device->CreateGraphicsPipeline(desc);

        auto targetDesc = TextureDesc{};
        targetDesc.Width = 1;
        targetDesc.Height = 1;
        targetDesc.Format = PixelFormat::R32Float;
        targetDesc.Usage = TextureUsage::ColorTarget | TextureUsage::Sampler;
        for (int layer = 0; layer < CLOUD_LAYER_COUNT; layer++)
        {
            targetDesc.Name = "Clouds.Occlusion" + std::to_string(layer);
            _cloudOcclusionTargets[layer] = _device->CreateTexture(targetDesc);
            if (_cloudOcclusionTargets[layer] == nullptr)
                return false;
        }

        // Cloud noise tiles.
        auto samplerDesc = SamplerDesc{};
        samplerDesc.Name = "LinearWrap";
        _linearWrapSampler = _device->CreateSampler(samplerDesc);

        return (_cloudCompositePipeline != nullptr && _cloudOcclusionPipeline != nullptr && _linearWrapSampler != nullptr);
    }

    // Square or cubic noise texture of the given size, uploaded from data.
    std::unique_ptr<ITexture> SceneRenderer::CreateCloudNoiseTexture(const char* name, TextureType type, PixelFormat format, int size,
                                                                     const unsigned char* data, int byteSize)
    {
        auto desc = TextureDesc{};
        desc.Type = type;
        desc.Width = desc.Height = size;
        desc.DepthOrLayers = (type == TextureType::Texture3D) ? size : 1;
        desc.Format = format;
        desc.Name = name;

        auto texture = _device->CreateTexture(desc);
        if (texture != nullptr)
            UploadTexture(texture.get(), data, byteSize);

        return texture;
    }

    // Fixed height clouds sample the 3D noise at wrapped Y=0, where linear sampling blends the first and last Y slices
    // equally. The plane stores their byte sums, which half floats represent exactly, for bilinear sampling in XZ.
    static std::vector<unsigned int> BuildCloudNoisePlane(const CloudNoiseData& noise)
    {
        int size = noise.Noise3DSize;
        auto plane = std::vector<unsigned int>(size * size * 2);
        for (int z = 0; z < size; z++)
        {
            for (int x = 0; x < size; x++)
            {
                const auto* first = noise.Noise3D + ((z * size) * size + x) * 4;
                const auto* last = first + (size - 1) * size * 4;
                int index = (z * size + x) * 2;
                plane[index] = glm::packHalf2x16(glm::vec2(first[0] + last[0], first[1] + last[1]));
                plane[index + 1] = glm::packHalf2x16(glm::vec2(first[2] + last[2], first[3] + last[3]));
            }
        }

        return plane;
    }

    // Uploads the frontend cloud noise once: the two used channels of the 3D noise as separate R8 volumes, the Y=0
    // plane and the 2D Worley noise.
    void SceneRenderer::EnsureCloudNoise(const CloudNoiseData& noise)
    {
        if (_device == nullptr || _cloudNoisePerlin != nullptr || noise.Noise3D == nullptr || noise.Worley2D == nullptr)
            return;

        int size = noise.Noise3DSize;
        int texelCount = size * size * size;
        auto perlin = std::vector<unsigned char>(texelCount);
        auto value = std::vector<unsigned char>(texelCount);
        for (int i = 0; i < texelCount; i++)
        {
            perlin[i] = noise.Noise3D[i * 4 + 0];
            value[i] = noise.Noise3D[i * 4 + 1];
        }

        _cloudNoisePerlin = CreateCloudNoiseTexture("Clouds.NoisePerlin", TextureType::Texture3D, PixelFormat::R8Unorm, size, perlin.data(), texelCount);
        _cloudNoiseValue = CreateCloudNoiseTexture("Clouds.NoiseValue", TextureType::Texture3D, PixelFormat::R8Unorm, size, value.data(), texelCount);
        auto plane = BuildCloudNoisePlane(noise);
        _cloudNoisePlane = CreateCloudNoiseTexture("Clouds.NoisePlane", TextureType::Texture2D, PixelFormat::RGBA16Float, size,
                                                   (const unsigned char*)plane.data(), size * size * 8);
        _cloudWorley2D = CreateCloudNoiseTexture("Clouds.Worley2D", TextureType::Texture2D, PixelFormat::RG8Unorm, noise.Worley2DSize,
                                                 noise.Worley2D, noise.Worley2DSize * noise.Worley2DSize * 2);

        // The cloud passes need every texture; a partial set is released so the next frame tries again.
        if (_cloudNoisePerlin == nullptr || _cloudNoiseValue == nullptr || _cloudNoisePlane == nullptr || _cloudWorley2D == nullptr)
        {
            _cloudNoisePerlin = nullptr;
            _cloudNoiseValue = nullptr;
            _cloudNoisePlane = nullptr;
            _cloudWorley2D = nullptr;
        }
    }

    // Cloud layer targets and their histories, at the cloud resolution of the frontend uniforms. New targets are
    // cleared.
    bool SceneRenderer::EnsureCloudTargets(ICommandBuffer& commandBuffer, int width, int height)
    {
        if (_cloudTargets[0] != nullptr && _cloudTargets[0]->GetDesc().Width == width && _cloudTargets[0]->GetDesc().Height == height)
            return true;

        auto desc = TextureDesc{};
        desc.Width = width;
        desc.Height = height;
        desc.Format = PixelFormat::RGBA16Float;
        desc.Usage = TextureUsage::ColorTarget | TextureUsage::Sampler;
        for (int layer = 0; layer < CLOUD_LAYER_COUNT; layer++)
        {
            desc.Name = "Clouds.Layer" + std::to_string(layer);
            _cloudTargets[layer] = _device->CreateTexture(desc);
            desc.Name += ".History";
            _cloudHistoryTargets[layer] = _device->CreateTexture(desc);
            if (_cloudTargets[layer] == nullptr || _cloudHistoryTargets[layer] == nullptr)
                return false;

            ClearColorTarget(commandBuffer, _cloudTargets[layer].get());
            ClearColorTarget(commandBuffer, _cloudHistoryTargets[layer].get());
            _isCloudTargetEmpty[layer] = true;
        }

        return true;
    }

    // Clears a color target with an empty render pass.
    void SceneRenderer::ClearColorTarget(ICommandBuffer& commandBuffer, ITexture* texture)
    {
        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = texture;
        colorTarget.Load = LoadOp::Clear;
        commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        commandBuffer.EndRenderPass();
    }

    // True when the frontend queued a cloud draw for the given side of the horizon meshes and the noise is uploaded.
    bool SceneRenderer::HasCloudDraws(bool isAfterHorizons) const
    {
        const auto* draws = _frameEnvironment->CloudDraws;
        if (draws == nullptr || _cloudNoisePerlin == nullptr)
            return false;

        for (const auto& draw : *draws)
        {
            if (draw.IsAfterHorizons == isAfterHorizons)
                return true;
        }

        return false;
    }

    // True when the raymarch of a layer would produce nothing: no density, lightning or debug view. A transparent ray
    // result can still inherit opacity from reprojected clouds, so the history must be empty too.
    bool SceneRenderer::SkipCloudLayer(const CloudLayerDraw& draw) const
    {
        const auto& uniforms = draw.Uniforms;
        bool isHistoryEmpty = uniforms.TemporalEnabled != 2 || (draw.IsHistoryUsed && _isCloudTargetEmpty[draw.Layer]);
        return draw.IsRaymarched && uniforms.IsDensityEmpty != 0 &&
               uniforms.LightningEnabled == 0 && uniforms.DebugView == 0 && isHistoryEmpty;
    }

    // True when the sky can be drawn at the start of the scene pass instead of in a pass of its own, which is possible
    // when nothing reads the sky as a texture: no cloud composite, discs, aurora or god rays. Cloud target clears and
    // occlusion queries can still run before it, as they do not read the scene color.
    bool SceneRenderer::CanDrawSkyWithScene(const RenderView& view) const
    {
        if (!IsSkyVisible(view))
            return true;

        if (HasSkyDiscsOrAurora() || _frameEnvironment->GodRays.IsDrawn)
            return false;

        const auto* draws = _frameEnvironment->CloudDraws;
        if (draws == nullptr || _cloudNoisePerlin == nullptr)
            return true;

        for (const auto& draw : *draws)
        {
            if (draw.Layer >= 0 && draw.Layer < CLOUD_LAYER_COUNT && !draw.IsCleared && !SkipCloudLayer(draw))
                return false;
        }

        return true;
    }

    // Replays the frontend cloud draws before or after the horizon meshes, outside of the sky render pass.
    void SceneRenderer::DrawCloudLayers(ICommandBuffer& commandBuffer, bool isAfterHorizons)
    {
        const auto& cameraPosition = _frameEnvironment->CameraPosition;
        auto cameraUniforms = CloudCameraUniforms{ _view.Invert(), _projection.Invert(), Vector4(cameraPosition.x, cameraPosition.y, cameraPosition.z, 1.0f) };

        commandBuffer.PushDebugGroup("Clouds");
        for (const auto& draw : *_frameEnvironment->CloudDraws)
        {
            if (draw.IsAfterHorizons != isAfterHorizons || draw.Layer < 0 || draw.Layer >= CLOUD_LAYER_COUNT)
                continue;

            // Cleared layers carry no uniforms; their targets only exist once a layer was drawn.
            if (draw.IsCleared)
            {
                if (_cloudTargets[draw.Layer] != nullptr && !_isCloudTargetEmpty[draw.Layer])
                {
                    ClearColorTarget(commandBuffer, _cloudTargets[draw.Layer].get());
                    _isCloudTargetEmpty[draw.Layer] = true;
                }

                continue;
            }

            int width = std::max((int)draw.Uniforms.CloudRenderSize.x, 1);
            int height = std::max((int)draw.Uniforms.CloudRenderSize.y, 1);
            if (!EnsureCloudTargets(commandBuffer, width, height))
                break;

            commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &draw.Uniforms, sizeof(draw.Uniforms));
            commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 3, &cameraUniforms, sizeof(cameraUniforms));

            // Per layer order: optional history reset, raymarch, optional sun occlusion query, then composite over the
            // scene.
            if (draw.IsHistoryReset)
                ClearColorTarget(commandBuffer, _cloudHistoryTargets[draw.Layer].get());

            bool& isTargetEmpty = _isCloudTargetEmpty[draw.Layer];
            bool isLayerSkipped = SkipCloudLayer(draw);
            if (isLayerSkipped)
            {
                if (!isTargetEmpty)
                    ClearColorTarget(commandBuffer, _cloudTargets[draw.Layer].get());

                isTargetEmpty = true;
            }
            else if (draw.IsRaymarched)
            {
                RaymarchCloudLayer(commandBuffer, draw);
                isTargetEmpty = false;
            }

            if (draw.IsOcclusionQueried)
                QueryCloudOcclusion(commandBuffer, draw);

            if (!isLayerSkipped)
                CompositeCloudLayer(commandBuffer, draw.Layer);
        }

        commandBuffer.PopDebugGroup();
    }

    // Raymarch shader variant of a layer: features its uniforms switch off are compiled out (see
    // VolumetricCloudsCore.hlsli).
    static int GetCloudRaymarchVariant(const ConstantBuffers::CVolumetricCloudBuffer& uniforms)
    {
        constexpr auto VARIANT_LOW_QUALITY  = 1 << 0;
        constexpr auto VARIANT_NO_LIGHTNING = 1 << 1;
        constexpr auto VARIANT_NO_MORPH     = 1 << 2;

        int variant = 0;
        if (uniforms.QualityLevel < 0.5f)
            variant |= VARIANT_LOW_QUALITY;

        if (uniforms.LightningEnabled == 0)
            variant |= VARIANT_NO_LIGHTNING;

        if (uniforms.MorphActive <= 0.5f)
            variant |= VARIANT_NO_MORPH;

        return variant;
    }

    // Pass 1: the current target becomes the history of the temporal reprojection, then the layer is raymarched.
    void SceneRenderer::RaymarchCloudLayer(ICommandBuffer& commandBuffer, const CloudLayerDraw& draw)
    {
        if (draw.IsHistoryUsed)
            _cloudTargets[draw.Layer].swap(_cloudHistoryTargets[draw.Layer]);

        auto* target = _cloudTargets[draw.Layer].get();
        auto* history = _cloudHistoryTargets[draw.Layer].get();

        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = target;
        colorTarget.Load = LoadOp::Clear;

        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        renderPass->BindPipeline(_cloudRaymarchPipelines[GetCloudRaymarchVariant(draw.Uniforms)].get());

        TextureSamplerBinding bindings[5] =
        {
            { history, _linearClampSampler.get() },
            { _cloudNoisePerlin.get(), _linearWrapSampler.get() },
            { _cloudWorley2D.get(), _linearWrapSampler.get() },
            { _cloudNoiseValue.get(), _linearWrapSampler.get() },
            { _cloudNoisePlane.get(), _linearWrapSampler.get() }
        };
        renderPass->BindPixelSamplers(0, bindings, 5);

        CountDraw(DrawCategory::Sky, 1);
        renderPass->Draw(3, 1, 0, 0);
        commandBuffer.EndRenderPass();
    }

    // Sun transmittance through the layer, from rays toward the sun and the layer coverage around it on screen. The value
    // is read back without stalling and reaches the lens flares some frames later.
    void SceneRenderer::QueryCloudOcclusion(ICommandBuffer& commandBuffer, const CloudLayerDraw& draw)
    {
        auto* target = _cloudOcclusionTargets[draw.Layer].get();

        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = target;
        colorTarget.Load = LoadOp::Clear;

        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        renderPass->BindPipeline(_cloudOcclusionPipeline.get());

        TextureSamplerBinding bindings[5] =
        {
            { _cloudTargets[draw.Layer].get(), _linearClampSampler.get() },
            { _cloudNoisePerlin.get(), _linearWrapSampler.get() },
            { _cloudWorley2D.get(), _linearWrapSampler.get() },
            { _cloudNoiseValue.get(), _linearWrapSampler.get() },
            { _cloudNoisePlane.get(), _linearWrapSampler.get() }
        };
        renderPass->BindPixelSamplers(0, bindings, 5);

        CountDraw(DrawCategory::Sky, 1);
        renderPass->Draw(3, 1, 0, 0);
        commandBuffer.EndRenderPass();

        int layer = draw.Layer;
        _readback.Record(*_device, *commandBuffer.BeginCopyPass(), target, [this, layer](const TextureDesc& desc, const unsigned char* data)
        {
            _cloudTransmittances[layer] = std::clamp(*(const float*)data, 0.0f, 1.0f);
            _isCloudTransmittanceRead[layer] = true;
        });
        commandBuffer.EndCopyPass();
    }

    // Returns true once per completed readback of the layer transmittance.
    bool SceneRenderer::ReadCloudTransmittance(int layer, float& transmittance)
    {
        if (layer < 0 || layer >= CLOUD_LAYER_COUNT || !_isCloudTransmittanceRead[layer])
            return false;

        transmittance = _cloudTransmittances[layer];
        _isCloudTransmittanceRead[layer] = false;
        return true;
    }

    // Pass 2: read the old scene color and promote the full-screen composite to the new scene color.
    void SceneRenderer::CompositeCloudLayer(ICommandBuffer& commandBuffer, int layer)
    {
        auto* compositeTarget = _targetPool.Acquire(_sceneTarget->GetDesc());
        if (compositeTarget == nullptr)
            return;

        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = compositeTarget;
        colorTarget.Load = LoadOp::DontCare;

        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        renderPass->BindPipeline(_cloudCompositePipeline.get());

        TextureSamplerBinding bindings[2] =
        {
            { _cloudTargets[layer].get(), _linearClampSampler.get() },
            { _sceneTarget.get(), _linearClampSampler.get() }
        };
        renderPass->BindPixelSamplers(0, bindings, 2);

        CountDraw(DrawCategory::Sky, 1);
        renderPass->Draw(3, 1, 0, 0);
        commandBuffer.EndRenderPass();
        _targetPool.Exchange(compositeTarget, _sceneTarget);
    }

    // Half resolution radial blur pipeline and the additive composite pipeline of the god rays.
    bool SceneRenderer::CreateGodRayResources()
    {
        _godRayVertexShader = LoadShader(*_device, _shaderDirectory, "GodRay", "VS");
        _godRayPixelShader = LoadShader(*_device, _shaderDirectory, "GodRay", "PSGodRay");
        _godRayCompositePixelShader = LoadShader(*_device, _shaderDirectory, "GodRay", "PSGodRayComposite");
        if (_godRayVertexShader == nullptr || _godRayPixelShader == nullptr || _godRayCompositePixelShader == nullptr)
            return false;

        auto desc = GraphicsPipelineDesc{};
        desc.VertexShader = _godRayVertexShader.get();
        desc.PixelShader = _godRayPixelShader.get();
        desc.Rasterizer.Cull = RHI::CullMode::None;
        desc.DepthStencil.EnableDepthTest = false;
        desc.DepthStencil.EnableDepthWrite = false;
        desc.NumColorTargets = 1;
        desc.ColorTargets[0].Format = PixelFormat::R11G11B10Float;
        desc.Name = "GodRays.Blur";
        _godRayPipeline = _device->CreateGraphicsPipeline(desc);

        desc.PixelShader = _godRayCompositePixelShader.get();
        desc.ColorTargets[0].Format = SCENE_COLOR_FORMAT;
        desc.ColorTargets[0].Blend = GetBlendState(BlendMode::Additive);
        desc.Name = "GodRays.Composite";
        _godRayCompositePipeline = _device->CreateGraphicsPipeline(desc);

        return (_godRayPipeline != nullptr && _godRayCompositePipeline != nullptr);
    }

    // Horizon silhouette at half resolution, drawn once per frame for the god rays and the lens flares, which test
    // it because the sky pass draws the horizon meshes without depth. The frame releases it after the post-process.
    ITexture* SceneRenderer::GetHorizonMask(ICommandBuffer& commandBuffer)
    {
        if (_horizonMask != nullptr)
            return _horizonMask;

        const auto& sceneDesc = _sceneTarget->GetDesc();

        auto desc = TextureDesc{};
        desc.Width = std::max(sceneDesc.Width / 2, 1);
        desc.Height = std::max(sceneDesc.Height / 2, 1);
        desc.Format = PixelFormat::R11G11B10Float;
        desc.Usage = TextureUsage::ColorTarget | TextureUsage::Sampler;
        desc.Name = "Sky.HorizonMask";
        _horizonMask = _targetPool.Acquire(desc);
        if (_horizonMask == nullptr)
            return nullptr;

        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = _horizonMask;
        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        DrawHorizonMeshes(commandBuffer, *renderPass, *_frameView, _frameEnvironment->InterpolationFactor, 0, true);
        commandBuffer.EndRenderPass();
        return _horizonMask;
    }

    // God rays: a horizon silhouette and a radial blur at half resolution, then an additive composite. The blur
    // reads both cloud layers, the silhouette and a copy of the sky.
    void SceneRenderer::DrawGodRays(ICommandBuffer& commandBuffer)
    {
        const auto& godRays = _frameEnvironment->GodRays;
        if (!godRays.IsDrawn)
            return;

        // The underwater shafts draw without cloud layers, which then read as transparent.
        const auto& sceneDesc = _sceneTarget->GetDesc();
        if (_cloudTargets[0] == nullptr && !EnsureCloudTargets(commandBuffer, std::max(sceneDesc.Width / 4, 1), std::max(sceneDesc.Height / 4, 1)))
            return;

        auto desc = TextureDesc{};
        desc.Width = std::max(sceneDesc.Width / 2, 1);
        desc.Height = std::max(sceneDesc.Height / 2, 1);
        desc.Format = PixelFormat::R11G11B10Float;
        desc.Usage = TextureUsage::ColorTarget | TextureUsage::Sampler;
        desc.Name = "Sky.GodRays";
        auto* maskTarget = GetHorizonMask(commandBuffer);
        auto* rayTarget = _targetPool.Acquire(desc);
        if (maskTarget != nullptr && rayTarget != nullptr)
        {
            commandBuffer.PushDebugGroup("God rays");

            // Radial blur.
            commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &godRays.Uniforms, sizeof(godRays.Uniforms));
            auto colorTarget = ColorTargetInfo{};
            colorTarget.Texture = rayTarget;
            auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
            renderPass->BindPipeline(_godRayPipeline.get());

            TextureSamplerBinding bindings[4] =
            {
                { _cloudTargets[0].get(), _linearClampSampler.get() },
                { _cloudTargets[1].get(), _linearClampSampler.get() },
                { maskTarget, _linearClampSampler.get() },
                { _sceneTarget.get(), _linearClampSampler.get() }
            };
            renderPass->BindPixelSamplers(0, bindings, 4);
            CountDraw(DrawCategory::Sky, 1);
            renderPass->Draw(3, 1, 0, 0);
            commandBuffer.EndRenderPass();

            // Additive composite.
            colorTarget.Texture = _sceneTarget.get();
            colorTarget.Load = LoadOp::Load;
            renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
            DrawFullscreen(*renderPass, _godRayCompositePipeline.get(), TextureSamplerBinding{ rayTarget, _linearClampSampler.get() });
            commandBuffer.EndRenderPass();
            commandBuffer.PopDebugGroup();
        }

        _targetPool.Release(rayTarget);
    }

    // Alpha blended fullscreen pipeline of the dust storm, compatible with the scene pass depth format.
    bool SceneRenderer::CreateDustStormResources()
    {
        _dustStormVertexShader = LoadShader(*_device, _shaderDirectory, "DustStorm", "VS");
        _dustStormPixelShader = LoadShader(*_device, _shaderDirectory, "DustStorm", "PSDustStorm");
        if (_dustStormVertexShader == nullptr || _dustStormPixelShader == nullptr)
            return false;

        // Drawn inside the scene pass, without depth test.
        auto desc = GraphicsPipelineDesc{};
        desc.VertexShader = _dustStormVertexShader.get();
        desc.PixelShader = _dustStormPixelShader.get();
        desc.Rasterizer.Cull = RHI::CullMode::None;
        desc.DepthStencil.EnableDepthTest = false;
        desc.DepthStencil.EnableDepthWrite = false;
        desc.DepthFormat = PixelFormat::D32Float;
        desc.NumColorTargets = 1;
        desc.ColorTargets[0].Format = SCENE_COLOR_FORMAT;
        desc.ColorTargets[0].Blend = GetBlendState(BlendMode::AlphaBlend);
        desc.Name = "DustStorm";
        _dustStormPipeline = _device->CreateGraphicsPipeline(desc);
        return (_dustStormPipeline != nullptr);
    }

    // Dust storm: a fullscreen raymarch over the transparent geometry, clamped by the prepass depth and limited to
    // outdoor rooms by the outdoor mask in the alpha of the prepass normals.
    void SceneRenderer::DrawDustStorm(ICommandBuffer& commandBuffer, IRenderPass& renderPass)
    {
        const auto& dustStorm = _frameEnvironment->DustStorm;
        if (!dustStorm.IsDrawn)
            return;

        commandBuffer.PushDebugGroup("Dust storm");
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &dustStorm.Uniforms, sizeof(dustStorm.Uniforms));
        renderPass.BindPipeline(_dustStormPipeline.get());

        TextureSamplerBinding bindings[2] =
        {
            { _sceneDepthCopy.get(), _pointClampSampler.get() },
            { _normalTarget.get(), _pointClampSampler.get() }
        };
        renderPass.BindPixelSamplers(0, bindings, 2);
        CountDraw(DrawCategory::Sky, 1);
        renderPass.Draw(3, 1, 0, 0);

        // Later scene draws read the shadow uniforms from the same slot.
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &_shadowUniforms, sizeof(_shadowUniforms));
        commandBuffer.PopDebugGroup();
    }

    // Scene target with the depth of the prepass, which the sky pipelines test but never write, so the sky covers only
    // the texels left empty by the scene geometry.
    IRenderPass* SceneRenderer::BeginSceneTargetPass(ICommandBuffer& commandBuffer, LoadOp load, StoreOp depthStore)
    {
        const auto& fogColor = _frameEnvironment->FogColor;

        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = _sceneTarget.get();
        colorTarget.Load = load;
        colorTarget.ClearColor[0] = fogColor.x;
        colorTarget.ClearColor[1] = fogColor.y;
        colorTarget.ClearColor[2] = fogColor.z;
        colorTarget.ClearColor[3] = 1.0f;

        auto depthTarget = DepthTargetInfo{};
        depthTarget.Texture = _depthTarget.get();
        depthTarget.Load = LoadOp::Load;
        depthTarget.Store = depthStore;

        return commandBuffer.BeginRenderPass(&colorTarget, 1, &depthTarget);
    }

    // Sky of the view before the scene pass, which loads the result. Cloud layers composite over the sky background
    // and, for the bleed overlay, over the horizon meshes. When CanDrawSkyWithScene allows it, only the cloud work
    // that does not read the scene runs here and the scene pass draws the sky itself.
    void SceneRenderer::RenderSkyPass(ICommandBuffer& commandBuffer)
    {
        const auto& view = *_frameView;

        _isSkyDrawnWithScene = CanDrawSkyWithScene(view);
        if (_isSkyDrawnWithScene)
        {
            if (IsSkyVisible(view))
            {
                if (HasCloudDraws(false))
                    DrawCloudLayers(commandBuffer, false);

                if (HasCloudDraws(true))
                    DrawCloudLayers(commandBuffer, true);
            }

            return;
        }

        auto* renderPass = BeginSceneTargetPass(commandBuffer, LoadOp::Clear, StoreOp::Store);
        if (!IsSkyVisible(view))
        {
            commandBuffer.EndRenderPass();
            return;
        }

        DrawSkyBackground(commandBuffer, *renderPass, view, 0);

        // Cloud, disc and aurora draws start render passes of their own, so the sky pass is closed around them and
        // resumed with a load.
        if (HasCloudDraws(false) || HasSkyDiscsOrAurora())
        {
            commandBuffer.EndRenderPass();
            if (HasCloudDraws(false))
                DrawCloudLayers(commandBuffer, false);

            DrawSkyDiscsAndAurora(commandBuffer);
            renderPass = BeginSceneTargetPass(commandBuffer, LoadOp::Load, StoreOp::Store);
        }

        DrawSkyHorizons(commandBuffer, *renderPass, view, _frameEnvironment->InterpolationFactor, 0);
        commandBuffer.EndRenderPass();

        if (HasCloudDraws(true))
            DrawCloudLayers(commandBuffer, true);

        DrawGodRays(commandBuffer);
    }
}
