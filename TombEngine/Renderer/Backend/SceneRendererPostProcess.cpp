// Distortion and post-process passes, plus the shared fullscreen pipeline helpers. "Distortion" in FRAME_PASSES runs
// before the sky pass and accumulates distortion surfaces into the half resolution distortion target. "Post-process"
// runs after the glow pass: a single fullscreen pass at scene resolution that composes the scene target with
// distortion, glow, the DOF layers and lens flares and applies color scheme, fade, cinematic bars, tint and gamma.
// It writes the frame target directly, or through FXAA/SMAA (SceneRendererSMAA.cpp) and the FSR 1 upscale source.

#include "framework.h"
#include "Renderer/Backend/SceneRenderer.h"

#include "Renderer/Backend/GpuTypes.h"
#include "Renderer/RHI/ShaderLibrary.h"
#include "Renderer/Scene/RenderView.h"
#include "Renderer/Structures/RendererBucket.h"
#include "Renderer/Structures/RendererRoom.h"

using namespace TEN::Renderer::RHI;
using namespace TEN::Renderer::Structures;

namespace TEN::Renderer::Backend
{
    // Same layout as PostProcessUniforms in Shaders/PostProcess.hlsl.
    struct PostProcessUniforms
    {
        Vector3      Tint                = Vector3(0.5f);
        float        Gamma               = 1.0f;
        unsigned int ColorScheme         = 0;
        float        ColorSchemeStrength = 0.0f;
        float        ScreenFade          = 1.0f;
        float        CinematicBarsHeight = 0.0f;
        float        ViewportHeight      = 1.0f;
        float        ViewportWidth       = 1.0f;
        float        NearPlane           = 1.0f;
        float        FarPlane            = 1.0f;
        unsigned int IsDistortionActive  = 0;
        float        Time                = 0.0f;
        unsigned int LensFlareCount      = 0;
        unsigned int IsGlowActive        = 0;
        unsigned int IsDofActive         = 0;
        unsigned int ToneMapper          = 0;
        float        Exposure            = 1.0f;
        unsigned int Padding             = 0;
        Vector4      LensFlarePositions[LENS_FLARES_MAX] = {}; // Normalized device xy, depth.
        Vector4      LensFlareColors[LENS_FLARES_MAX]    = {};
    };

    static_assert(sizeof(PostProcessUniforms) == 336, "PostProcessUniforms must match PostProcess.hlsl.");

    // Opaque fullscreen triangle with one color target and no depth, the base of every screen space pipeline.
    GraphicsPipelineDesc SceneRenderer::GetFullscreenPipelineDesc(IShader* vertexShader, IShader* pixelShader, PixelFormat format, const char* name)
    {
        auto desc = GraphicsPipelineDesc{};
        desc.VertexShader = vertexShader;
        desc.PixelShader = pixelShader;
        desc.Rasterizer.Cull = RHI::CullMode::None;
        desc.DepthStencil.EnableDepthTest = false;
        desc.DepthStencil.EnableDepthWrite = false;
        desc.NumColorTargets = 1;
        desc.ColorTargets[0].Format = format;
        desc.Name = name;
        return desc;
    }

    std::unique_ptr<IGraphicsPipeline> SceneRenderer::CreateFullscreenPipeline(IShader* vertexShader, IShader* pixelShader, PixelFormat format, const char* name)
    {
        return _device->CreateGraphicsPipeline(GetFullscreenPipelineDesc(vertexShader, pixelShader, format, name));
    }

    // Post-process and FXAA pipelines; both write the swapchain format.
    bool SceneRenderer::CreatePostProcessResources()
    {
        _postProcessVertexShader = LoadShader(*_device, _shaderDirectory, "PostProcess", "VS");
        _postProcessPixelShader = LoadShader(*_device, _shaderDirectory, "PostProcess", "PS");
        if (_postProcessVertexShader == nullptr || _postProcessPixelShader == nullptr)
            return false;

        _postProcessPipeline = CreateFullscreenPipeline(_postProcessVertexShader.get(), _postProcessPixelShader.get(), _device->GetSwapchainFormat(), "PostProcess");

        // Without distortion, depth of field, glow and lens flares the compose reads only the scene.
        _simplePostProcessShader = LoadShader(*_device, _shaderDirectory, "PostProcess", "PSSimple");
        if (_simplePostProcessShader == nullptr)
            return false;

        _simplePostProcessPipeline = CreateFullscreenPipeline(_postProcessVertexShader.get(), _simplePostProcessShader.get(), _device->GetSwapchainFormat(), "PostProcess simple");

        _fxaaPixelShader = LoadShader(*_device, _shaderDirectory, "PostProcess", "PSFXAA");
        if (_fxaaPixelShader == nullptr)
            return false;

        _fxaaPipeline = CreateFullscreenPipeline(_postProcessVertexShader.get(), _fxaaPixelShader.get(), _device->GetSwapchainFormat(), "FXAA");
        return (_postProcessPipeline != nullptr && _fxaaPipeline != nullptr);
    }

    // Enables the distortion pass: true when any collected sprite, object bucket or visible room bucket distorts.
    // Must run after the sprites and objects of the frame are collected.
    bool SceneRenderer::HasDistortionDraws(const RenderView& view) const
    {
        for (const auto& draw : _spriteDraws)
        {
            if (draw.BlendMode == BlendMode::Distortion)
                return true;
        }

        for (const auto& draw : _objectDraws)
        {
            if (draw.Bucket->BlendMode == BlendMode::Distortion)
                return true;
        }

        for (const auto* room : view.RoomsToDraw)
        {
            for (const auto& bucket : room->Buckets)
            {
                if (bucket.BlendMode == BlendMode::Distortion && bucket.NumIndices > 0)
                    return true;
            }
        }

        return false;
    }

    // Distortion surfaces and sprites accumulate their payload in the half resolution distortion target.
    void SceneRenderer::RenderDistortion(ICommandBuffer& commandBuffer)
    {
        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = _distortionTarget.get();

        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        DrawRooms(commandBuffer, *renderPass, ScenePass::Distortion);
        DrawObjects(commandBuffer, *renderPass, ScenePass::Distortion);
        DrawSprites(commandBuffer, *renderPass, ScenePass::Distortion);
        DrawSprites(commandBuffer, *renderPass, ScenePass::Distortion, true);
        commandBuffer.EndRenderPass();
    }

    // Single fullscreen pass from the scene target to the frame target, or to the upscale source below native scale.
    // With antialiasing it writes the antialiasing source, which FXAA or SMAA then resolve into that output.
    void SceneRenderer::RenderPostProcess(ICommandBuffer& commandBuffer)
    {
        const auto& environment = *_frameEnvironment;
        _isColorTargetUpscaled = false;

        // Per frame parameters for the compose shader; the optional layers are gated by the Is*Active flags so that
        // their textures are only sampled when the corresponding pass actually ran this frame.
        auto uniforms = PostProcessUniforms{};
        uniforms.Tint = environment.Tint;
        uniforms.Gamma = std::max(environment.Gamma, 0.01f);
        uniforms.ColorScheme = (unsigned int)environment.ColorScheme;
        uniforms.ColorSchemeStrength = (environment.ColorScheme != 0) ? environment.ColorSchemeStrength : 0.0f;
        uniforms.ScreenFade = environment.ScreenFade;
        uniforms.CinematicBarsHeight = environment.CinematicBarsHeight;
        uniforms.ViewportHeight = (float)_sceneTarget->GetDesc().Height;
        uniforms.ViewportWidth = (float)_sceneTarget->GetDesc().Width;
        uniforms.NearPlane = _nearPlane;
        uniforms.FarPlane = _farPlane;
        uniforms.IsDistortionActive = _hasDistortion ? 1 : 0;
        uniforms.Time = _time;
        uniforms.IsGlowActive = _hasVisibleEmissive ? 1 : 0;
        uniforms.IsDofActive = _isDofActive ? (unsigned int)GetDOFLayers(environment) : 0;
        uniforms.ToneMapper = (unsigned int)_toneMapping.Operator;
        uniforms.Exposure = _toneMapping.Exposure;

        // Flares are projected here to normalized device coordinates; the frontend collection already dropped those
        // behind the camera.
        for (int i = 0; i < environment.LensFlareCount; i++)
        {
            auto clipPosition = Vector4::Transform(Vector4(environment.LensFlarePositions[i].x, environment.LensFlarePositions[i].y, environment.LensFlarePositions[i].z, 1.0f), _viewProjection);
            if (clipPosition.w <= EPSILON)
                continue;

            uniforms.LensFlarePositions[uniforms.LensFlareCount] = Vector4(clipPosition.x / clipPosition.w, clipPosition.y / clipPosition.w, clipPosition.z / clipPosition.w, 0.0f);
            uniforms.LensFlareColors[uniforms.LensFlareCount] = Vector4(environment.LensFlareColors[i].x, environment.LensFlareColors[i].y, environment.LensFlareColors[i].z, 0.0f);
            uniforms.LensFlareCount++;
        }

        // The sky pass draws the horizon meshes without depth, so the flares also test their silhouette.
        auto* horizonMask = (uniforms.LensFlareCount > 0 && HasVisibleHorizon()) ? GetHorizonMask(commandBuffer) : nullptr;

        // With antialiasing the compose result goes to an intermediate source and the AA pass writes outputTarget;
        // the final destination is the upscale source when the FSR 1 pass follows, otherwise the frame target.
        bool isAntialiased = (environment.AntialiasingMode != 0);
        auto* outputTarget = _isUpscaleActive ? _upscaleSource.get() : _colorTarget.get();

        // SMAA blending is deferred to the overlay pass unless the upscale pass needs its result first.
        bool isSmaaDeferred = !_isUpscaleActive;
        bool useSimplePostProcess = _simplePostProcessPipeline != nullptr && !uniforms.IsDistortionActive &&
                                    !uniforms.IsGlowActive && !uniforms.IsDofActive && uniforms.LensFlareCount == 0;
        auto format = outputTarget->GetDesc().Format;
        bool isLinearUnorm = format == PixelFormat::RGBA8Unorm || format == PixelFormat::BGRA8Unorm;
        bool isNeutralColor = uniforms.ToneMapper == (unsigned int)ToneMapper::None && uniforms.Exposure == 1.0f &&
                              uniforms.Tint == Vector3(0.5f, 0.5f, 0.5f) && uniforms.Gamma == 1.0f &&
                              uniforms.ColorScheme == 0 && uniforms.ScreenFade == 1.0f && uniforms.CinematicBarsHeight == 0.0f;

        // A neutral compose into linear UNORM8 would not change RGB, so it is skipped and SMAA reads the scene target
        // directly. The deferred SMAA resolve sets the output alpha.
        if (isSmaaDeferred && environment.AntialiasingMode > 1 && useSimplePostProcess && isLinearUnorm && isNeutralColor &&
            _smaaPresets[(environment.AntialiasingMode == 2) ? 0 : 1].OpaqueBlendPipeline != nullptr)
        {
            RenderAntialiasing(commandBuffer, environment.AntialiasingMode, _sceneTarget.get(), outputTarget, true, true);
            return;
        }

        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &uniforms, sizeof(uniforms));
        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = isAntialiased ? _antialiasingSource.get() : outputTarget;
        // Every pixel is overwritten by the fullscreen triangle, so the previous contents are not loaded.
        colorTarget.Load = LoadOp::DontCare;

        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        renderPass->BindPipeline(useSimplePostProcess ? _simplePostProcessPipeline.get() : _postProcessPipeline.get());

        // The depth target is never sampled: occlusion tests of the distortion and lens flares read the prepass copy.
        TextureSamplerBinding bindings[8] =
        {
            { _sceneTarget.get(), _linearClampSampler.get() },
            { _distortionTarget.get(), _linearClampSampler.get() },
            { _sceneDepthCopy.get(), _pointClampSampler.get() },
            { _glowTarget.get(), _linearClampSampler.get() },
            { (_dofTargets[0] != nullptr) ? _dofTargets[0].get() : _blackTexture.get(), _linearClampSampler.get() },
            { (_dofTargets[1] != nullptr) ? _dofTargets[1].get() : _blackTexture.get(), _linearClampSampler.get() },
            { _isBloomActive ? _bloomTarget : _blackTexture.get(), _linearClampSampler.get() },
            { (_horizonMaskTarget != nullptr) ? _horizonMaskTarget : _blackTexture.get(), _linearClampSampler.get() }
        };
        renderPass->BindPixelSamplers(0, bindings, useSimplePostProcess ? 1 : 8);

        CountDraw(DrawCategory::Fullscreen, 1);
        renderPass->Draw(3, 1, 0, 0);
        commandBuffer.EndRenderPass();

        if (_isBloomActive)
        {
            _targetPool.Release(_bloomTarget);
            _bloomTarget = nullptr;
        }

        // The sky pass holds the horizon mask only for this pass and the god rays; release it once the flares read it.
        if (_horizonMaskTarget != nullptr)
        {
            _targetPool.Release(_horizonMaskTarget);
            _horizonMaskTarget = nullptr;
        }

        if (isAntialiased)
            RenderAntialiasing(commandBuffer, environment.AntialiasingMode, _antialiasingSource.get(), outputTarget, isSmaaDeferred);
    }
}
