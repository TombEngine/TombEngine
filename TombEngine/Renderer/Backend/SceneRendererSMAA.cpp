// Antialiasing resolve: FXAA or SMAA 1x (medium or ultra preset), called at the end of the post-process pass (and by
// the overlay composition) when an antialiasing mode is set. Reads an antialiasing source and writes the given target
// at its resolution: the frame target or the upscale source after the post-process, the final target for the overlay.
// SMAA uses pooled edge, weight and mask targets and the precomputed area and search textures in SMAA/.

#include "framework.h"
#include "Renderer/Backend/SceneRenderer.h"

#include "Renderer/Backend/SMAA/AreaTex.h"
#include "Renderer/Backend/SMAA/SearchTex.h"
#include "Renderer/RHI/ShaderLibrary.h"

using namespace TEN::Renderer::RHI;

namespace TEN::Renderer::Backend
{
    // Values of the antialiasing mode setting; any other nonzero value selects the SMAA ultra preset.
    constexpr auto ANTIALIASING_MODE_LOW    = 1;
    constexpr auto ANTIALIASING_MODE_MEDIUM = 2;

    // Stencil reference written by edge detection and tested by the blending weights pass.
    constexpr auto SMAA_EDGE_STENCIL = 1;

    // Edge detection marks the pixels that need blending weights. Other pixels keep the cleared weights of zero.
    std::unique_ptr<IGraphicsPipeline> SceneRenderer::CreateSMAAPipeline(const SmaaPreset& preset, int pass, const char* name)
    {
        // Output format per pass: edges, blending weights, and the final blended image in the swapchain format.
        const PixelFormat formats[SMAA_PASS_COUNT] = { PixelFormat::RG8Unorm, PixelFormat::RGBA8Unorm, _device->GetSwapchainFormat() };

        auto desc = GetFullscreenPipelineDesc(preset.VertexShader.get(), preset.PixelShaders[pass].get(), formats[pass], name);
        if (pass < 2 && _smaaMaskFormat == PixelFormat::D16Unorm)
        {
            // The fullscreen triangle writes zero for edge pixels. The weight pass tests against that depth.
            desc.DepthFormat = _smaaMaskFormat;
            desc.DepthStencil.EnableDepthTest = true;
            desc.DepthStencil.EnableDepthWrite = (pass == 0);
            desc.DepthStencil.DepthCompare = (pass == 0) ? CompareOp::Always : CompareOp::Equal;
        }
        else if (pass < 2 && _smaaMaskFormat != PixelFormat::Unknown)
        {
            desc.DepthFormat = _smaaMaskFormat;
            desc.DepthStencil.EnableStencilTest = true;
            desc.DepthStencil.StencilCompare = (pass == 0) ? CompareOp::Always : CompareOp::Equal;
            desc.DepthStencil.StencilPassOp = (pass == 0) ? StencilOp::Replace : StencilOp::Keep;
            desc.DepthStencil.StencilReference = SMAA_EDGE_STENCIL;
        }

        return _device->CreateGraphicsPipeline(desc);
    }

    // Picks a depth or stencil format for the edge mask (none if unsupported), builds the three pipelines of both
    // presets and uploads the area and search lookup textures.
    bool SceneRenderer::CreateSMAAResources()
    {
        const char* shaderNames[SMAA_PRESET_COUNT] = { "SMAAMedium", "SMAAUltra" };
        const char* entryPoints[SMAA_PASS_COUNT] = { "PSEdgeDetection", "PSBlendingWeight", "PSNeighborhoodBlending" };

        _smaaMaskFormat = PixelFormat::Unknown;
        for (auto format : { PixelFormat::D16Unorm, PixelFormat::D24UnormS8Uint, PixelFormat::D32FloatS8Uint })
        {
            if (_device->SupportsTextureFormat(format, TextureType::Texture2D, TextureUsage::DepthStencilTarget))
            {
                _smaaMaskFormat = format;
                break;
            }
        }

        for (int preset = 0; preset < SMAA_PRESET_COUNT; preset++)
        {
            auto& resources = _smaaPresets[preset];
            resources.VertexShader = LoadShader(*_device, _shaderDirectory, shaderNames[preset], "VS");
            if (resources.VertexShader == nullptr)
                return false;

            for (int pass = 0; pass < SMAA_PASS_COUNT; pass++)
            {
                resources.PixelShaders[pass] = LoadShader(*_device, _shaderDirectory, shaderNames[preset], entryPoints[pass]);
                if (resources.PixelShaders[pass] == nullptr)
                    return false;

                auto name = std::string(shaderNames[preset]) + "." + entryPoints[pass];
                resources.Pipelines[pass] = CreateSMAAPipeline(resources, pass, name.c_str());
                if (resources.Pipelines[pass] == nullptr)
                    return false;
            }

            // Resolve for an opaque scene, which skips the blend where the 2x2 weights are zero.
            resources.OpaqueBlendShader = LoadShader(*_device, _shaderDirectory, shaderNames[preset], "PSNeighborhoodBlendingOpaque");
            if (resources.OpaqueBlendShader == nullptr)
                return false;

            auto name = std::string(shaderNames[preset]) + ".PSNeighborhoodBlendingOpaque";
            resources.OpaqueBlendPipeline = CreateFullscreenPipeline(resources.VertexShader.get(),
                resources.OpaqueBlendShader.get(), _device->GetSwapchainFormat(), name.c_str());
        }

        auto desc = TextureDesc{};
        desc.Width = AREATEX_WIDTH;
        desc.Height = AREATEX_HEIGHT;
        desc.Format = PixelFormat::RG8Unorm;
        desc.Name = "SMAA.Area";
        _smaaAreaTexture = _device->CreateTexture(desc);

        desc.Width = SEARCHTEX_WIDTH;
        desc.Height = SEARCHTEX_HEIGHT;
        desc.Format = PixelFormat::R8Unorm;
        desc.Name = "SMAA.Search";
        _smaaSearchTexture = _device->CreateTexture(desc);
        if (_smaaAreaTexture == nullptr || _smaaSearchTexture == nullptr)
            return false;

        UploadTexture(_smaaAreaTexture.get(), areaTexBytes, (int)sizeof(areaTexBytes));
        UploadTexture(_smaaSearchTexture.get(), searchTexBytes, (int)sizeof(searchTexBytes));
        return true;
    }

    // Descriptions of the intermediate SMAA targets for an output target, also used to reserve them in the pool.
    void SceneRenderer::GetSMAATargetDescs(const TextureDesc& targetDesc, TextureDesc& edgesDesc, TextureDesc& weightsDesc, TextureDesc& maskDesc) const
    {
        edgesDesc = TextureDesc{};
        edgesDesc.Width = targetDesc.Width;
        edgesDesc.Height = targetDesc.Height;
        edgesDesc.Format = PixelFormat::RG8Unorm;
        edgesDesc.Usage = TextureUsage::ColorTarget | TextureUsage::Sampler;

        weightsDesc = edgesDesc;
        weightsDesc.Format = PixelFormat::RGBA8Unorm;

        maskDesc = edgesDesc;
        maskDesc.Format = _smaaMaskFormat;
        maskDesc.Usage = TextureUsage::DepthStencilTarget;
    }

    // FXAA for the low antialiasing mode, SMAA 1x with the medium or ultra preset for the medium and high modes,
    // from the post-processed source image to the target. With deferSmaa the neighborhood blending is left to the
    // overlay pass (see DrawDeferredSmaa).
    void SceneRenderer::RenderAntialiasing(ICommandBuffer& commandBuffer, int antialiasingMode, ITexture* source, ITexture* target, bool deferSmaa, bool forceOpaque)
    {
        if (antialiasingMode == ANTIALIASING_MODE_LOW)
        {
            auto binding = TextureSamplerBinding{ source, _linearClampSampler.get() };
            RenderFullscreenPass(commandBuffer, _fxaaPipeline.get(), target, &binding, 1, "FXAA");
            return;
        }

        // SMAA: edge detection, blending weights, neighborhood blending.
        const auto& resources = _smaaPresets[(antialiasingMode == ANTIALIASING_MODE_MEDIUM) ? 0 : 1];
        const auto& desc = target->GetDesc();
        auto metrics = Vector4(1.0f / desc.Width, 1.0f / desc.Height, (float)desc.Width, (float)desc.Height);
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &metrics, sizeof(metrics));

        auto edgesDesc = TextureDesc{};
        auto weightsDesc = TextureDesc{};
        auto maskDesc = TextureDesc{};
        GetSMAATargetDescs(desc, edgesDesc, weightsDesc, maskDesc);

        auto* edgesTarget = _targetPool.Acquire(edgesDesc);
        auto* weightsTarget = _targetPool.Acquire(weightsDesc);
        auto* maskTarget = (_smaaMaskFormat != PixelFormat::Unknown) ? _targetPool.Acquire(maskDesc) : nullptr;

        // Keep the edge mask until the weights pass tests it.
        auto edgeMask = DepthTargetInfo{};
        edgeMask.Texture = maskTarget;
        edgeMask.Store = StoreOp::Store;

        auto weightMask = edgeMask;
        weightMask.Load = LoadOp::Load;
        weightMask.Store = StoreOp::DontCare;

        // Edge detection discards texels without edges, so its target and the weights target are cleared.
        // Edge detection samples the source with point filtering; the other passes rely on bilinear filtering, which
        // the SMAA lookups and neighborhood blending expect.
        auto* linear = _linearClampSampler.get();
        TextureSamplerBinding edgeBindings[1] = { { source, _pointClampSampler.get() } };
        TextureSamplerBinding weightBindings[3] = { { edgesTarget, linear }, { _smaaAreaTexture.get(), linear }, { _smaaSearchTexture.get(), linear } };
        TextureSamplerBinding blendBindings[2] = { { source, linear }, { weightsTarget, linear } };

        commandBuffer.PushDebugGroup("SMAA");
        RenderFullscreenPass(commandBuffer, resources.Pipelines[0].get(), edgesTarget, edgeBindings, 1, "Edge detection", LoadOp::Clear,
            (maskTarget != nullptr) ? &edgeMask : nullptr);
        RenderFullscreenPass(commandBuffer, resources.Pipelines[1].get(), weightsTarget, weightBindings, 3, "Blending weights", LoadOp::Clear,
            (maskTarget != nullptr) ? &weightMask : nullptr);
        if (deferSmaa)
        {
            _deferredSmaaWeights = weightsTarget;
            _deferredSmaaSource = source;
            _deferredSmaaOpaque = forceOpaque;
            _deferredSmaaMode = antialiasingMode;
        }
        else
        {
            RenderFullscreenPass(commandBuffer, resources.Pipelines[2].get(), target, blendBindings, 2, "Neighborhood blending");
            _targetPool.Release(weightsTarget);
        }

        _targetPool.Release(edgesTarget);
        if (maskTarget != nullptr)
            _targetPool.Release(maskTarget);

        commandBuffer.PopDebugGroup();
    }

    // Neighborhood blending pass inside an open render pass. The opaque variant skips pixels whose weights are all zero.
    void SceneRenderer::DrawSmaaBlend(ICommandBuffer& commandBuffer, IRenderPass& renderPass, ITexture* source,
                                      ITexture* weights, int mode, bool isOpaque)
    {
        const auto& desc = source->GetDesc();
        auto metrics = Vector4(1.0f / desc.Width, 1.0f / desc.Height, (float)desc.Width, (float)desc.Height);
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &metrics, sizeof(metrics));

        const auto& preset = _smaaPresets[(mode == ANTIALIASING_MODE_MEDIUM) ? 0 : 1];
        auto* linear = _linearClampSampler.get();
        TextureSamplerBinding bindings[] = { { source, linear }, { weights, linear } };
        renderPass.BindPipeline(isOpaque ? preset.OpaqueBlendPipeline.get() : preset.Pipelines[2].get());
        renderPass.BindPixelSamplers(0, bindings, 2);
        renderPass.Draw(3, 1, 0, 0);
    }

    // Deferred SMAA keeps the blending weights after the post-process and runs the neighborhood blending as the first
    // draw of the overlay pass, so the resolve itself draws the scene background instead of a separate fullscreen pass.
    void SceneRenderer::DrawDeferredSmaa(ICommandBuffer& commandBuffer, IRenderPass& renderPass)
    {
        DrawSmaaBlend(commandBuffer, renderPass, _deferredSmaaSource, _deferredSmaaWeights, _deferredSmaaMode, _deferredSmaaOpaque);
        CountDraw(DrawCategory::Fullscreen, 1);
    }

    // Resolves a deferred SMAA into the color target in its own render pass, when the overlay cannot do it.
    void SceneRenderer::ResolveDeferredSmaa(ICommandBuffer& commandBuffer)
    {
        auto target = ColorTargetInfo{};
        target.Texture = _colorTarget.get();
        target.Load = LoadOp::DontCare;
        auto* renderPass = commandBuffer.BeginRenderPass(&target, 1, nullptr);
        DrawDeferredSmaa(commandBuffer, *renderPass);
        commandBuffer.EndRenderPass();
        ReleaseDeferredSmaa();
    }

    // Drops a deferred SMAA without resolving it, returning its weights target to the pool.
    void SceneRenderer::ReleaseDeferredSmaa()
    {
        if (_deferredSmaaWeights != nullptr)
            _targetPool.Release(_deferredSmaaWeights);

        _deferredSmaaWeights = nullptr;
        _deferredSmaaSource = nullptr;
    }
}
