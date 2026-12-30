// 2D overlay composition, run by FinishFrame after the frame passes (or alone when no scene was rendered). The UiFrame
// of the frontend becomes runs of textured quads (faded scene background, texts, HUD bars, sprites, images, screen
// overlays) and ranges of 3D objects (inventory and display items), drawn in the frontend order into the window
// resolution final target. Menus then get their own glow and antialiasing. The scene background is sharpened by
// FSR 1 RCAS when it was upscaled.

#include "framework.h"
#include "Renderer/Backend/SceneRenderer.h"

#include "Renderer/RHI/ShaderLibrary.h"
#include "Renderer/Structures/RendererBucket.h"
#include "Renderer/Structures/RendererMesh.h"
#include "Renderer/Structures/RendererSprite.h"
#include "Specific/trutils.h"

using namespace TEN::Renderer::RHI;
using namespace TEN::Renderer::Structures;

namespace TEN::Renderer::Backend
{
    // Display space of the frontend HUD sprites and bars.
    constexpr auto DISPLAY_WIDTH  = 800.0f;
    constexpr auto DISPLAY_HEIGHT = 600.0f;

    // 2D and 3D space object draws blend alpha tested buckets, and every bucket of a fading object.
    static BlendMode GetOverlayObjectBlendMode(BlendMode blendMode, float alpha)
    {
        if (blendMode == BlendMode::AlphaTest)
            return BlendMode::AlphaBlend;

        if (alpha < ALPHA_BLEND_THRESHOLD && (blendMode == BlendMode::Opaque || blendMode == BlendMode::FastAlphaBlend))
            return BlendMode::AlphaBlend;

        return blendMode;
    }

    // RGBA8 vertex color, red in the low byte.
    static unsigned int PackOverlayColor(const Vector4& color)
    {
        auto toByte = [](float value) { return (unsigned int)std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f); };
        return toByte(color.x) | (toByte(color.y) << 8) | (toByte(color.z) << 16) | (toByte(color.w) << 24);
    }

    // The game font, read by the shared parser, which leaves its texture in RGBA8, BC1, BC2 or BC3.
    bool SceneRenderer::LoadFont(const std::string& path)
    {
        _font = FontData{};
        if (!_font.Metrics.Load(path))
            return false;

        const auto& metrics = _font.Metrics;
        auto desc = TextureDesc{};
        desc.Width = metrics.TextureWidth;
        desc.Height = metrics.TextureHeight;
        desc.Name = "Font";
        switch (metrics.TextureFormat)
        {
        case Font::TEXTURE_FORMAT_RGBA8:
            desc.Format = PixelFormat::RGBA8Unorm;
            break;

        case Font::TEXTURE_FORMAT_BC1:
            desc.Format = PixelFormat::BC1Unorm;
            break;

        case Font::TEXTURE_FORMAT_BC2:
            desc.Format = PixelFormat::BC2Unorm;
            break;

        case Font::TEXTURE_FORMAT_BC3:
            desc.Format = PixelFormat::BC3Unorm;
            break;

        default:
            TENLog("Scene renderer: unsupported font texture format " + std::to_string(metrics.TextureFormat) + " in " + path, LogLevel::Error);
            return false;
        }

        _font.Texture = _device->CreateTexture(desc);
        if (_font.Texture == nullptr)
            return false;

        UploadTexture(_font.Texture.get(), metrics.TextureData.data(), (int)metrics.TextureData.size());
        return true;
    }

    // Text, bar and RCAS pipelines over the overlay vertex layout, and the game font. Must run after
    // CreateUpscaleResources, which loads the RCAS shader.
    bool SceneRenderer::CreateOverlayResources(const std::string& fontPath)
    {
        _overlayVertexShader = LoadShader(*_device, _shaderDirectory, "Overlay", "VS");
        _overlayPixelShader = LoadShader(*_device, _shaderDirectory, "Overlay", "PS");
        _overlayBarPixelShader = LoadShader(*_device, _shaderDirectory, "Overlay", "PSBar");
        if (_overlayVertexShader == nullptr || _overlayPixelShader == nullptr || _overlayBarPixelShader == nullptr)
            return false;

        auto desc = GraphicsPipelineDesc{};
        desc.VertexShader = _overlayVertexShader.get();
        desc.PixelShader = _overlayPixelShader.get();
        desc.Layout.NumBuffers = 1;
        desc.Layout.Buffers[0] = VertexBufferLayout{ 0, (int)sizeof(OverlayVertex), VertexInputRate::Vertex };
        desc.Layout.Attributes[0] = VertexAttribute{ 0, 0, VertexElementFormat::Float2, (int)offsetof(OverlayVertex, Position) };
        desc.Layout.Attributes[1] = VertexAttribute{ 1, 0, VertexElementFormat::Float2, (int)offsetof(OverlayVertex, UV) };
        desc.Layout.Attributes[2] = VertexAttribute{ 2, 0, VertexElementFormat::UByte4Norm, (int)offsetof(OverlayVertex, Color) };
        desc.Layout.NumAttributes = 3;
        desc.Rasterizer.Cull = RHI::CullMode::None;
        desc.DepthStencil.EnableDepthTest = false;
        desc.DepthStencil.EnableDepthWrite = false;
        desc.NumColorTargets = 1;
        desc.ColorTargets[0].Format = _device->GetSwapchainFormat();

        // Colors are premultiplied.
        auto& blend = desc.ColorTargets[0].Blend;
        blend.EnableBlend = true;
        blend.SrcColor = blend.SrcAlpha = BlendFactor::One;
        blend.DstColor = blend.DstAlpha = BlendFactor::OneMinusSrcAlpha;
        desc.Name = "Overlay";
        _overlayPipeline = _device->CreateGraphicsPipeline(desc);
        _overlayPipelineDesc = desc;

        // Bars are opaque.
        desc.PixelShader = _overlayBarPixelShader.get();
        desc.ColorTargets[0].Blend = BlendState{};
        desc.Name = "Overlay.Bar";
        _overlayBarPipeline = _device->CreateGraphicsPipeline(desc);

        // The upscaled scene is sharpened by RCAS while it is drawn as the opaque background quad.
        desc.PixelShader = _rcasPixelShader.get();
        desc.Name = "Overlay.RCAS";
        _rcasPipeline = _device->CreateGraphicsPipeline(desc);

        return (_overlayPipeline != nullptr && _overlayBarPipeline != nullptr && _rcasPipeline != nullptr && LoadFont(fontPath));
    }

    // Overlay pipelines share the layout and shaders of the text pipeline and differ by blend mode.
    IGraphicsPipeline* SceneRenderer::GetOverlayPipeline(BlendMode blendMode)
    {
        if (blendMode == BlendMode::PremultipliedAlphaBlend)
            return _overlayPipeline.get();

        auto& pipeline = _overlayPipelines[std::clamp((int)blendMode, 0, 15)];
        if (pipeline == nullptr)
        {
            auto desc = _overlayPipelineDesc;
            desc.ColorTargets[0].Blend = GetBlendState(blendMode);
            desc.Name = "Overlay.BlendMode" + std::to_string((int)blendMode);
            pipeline = _device->CreateGraphicsPipeline(desc);
        }

        return pipeline.get();
    }

    // Quad from four corners in target pixels, merged into the previous run when texture and blend mode match.
    void SceneRenderer::AddOverlayCorners(ITexture* texture, const Vector2* corners, const Vector2* uvs, const Vector4& color, BlendMode blendMode)
    {
        unsigned int packedColor = PackOverlayColor(color);
        int firstVertex = (int)(_overlayVertexData.size() / sizeof(OverlayVertex));
        // Corners are given from the top left, in clockwise order; the quad is split into two triangles.
        const int order[6] = { 0, 1, 2, 0, 2, 3 };
        for (int index : order)
        {
            auto vertex = OverlayVertex{ corners[index], uvs[index], packedColor };
            const auto* bytes = (const unsigned char*)&vertex;
            _overlayVertexData.insert(_overlayVertexData.end(), bytes, bytes + sizeof(OverlayVertex));
        }

        const auto* last = _overlayDraws.empty() ? nullptr : &_overlayDraws.back();
        if (last == nullptr || last->Texture != texture || last->IsBar || last->BlendMode != blendMode)
        {
            auto draw = OverlayDraw{ texture, firstVertex, 0 };
            draw.BlendMode = blendMode;
            _overlayDraws.push_back(draw);
        }

        _overlayDraws.back().VertexCount += 6;
    }

    // Axis aligned quad from a top left position and a size in target pixels.
    void SceneRenderer::AddOverlayQuad(ITexture* texture, const Vector2& position, const Vector2& size, const Vector2& uvMin, const Vector2& uvMax, const Vector4& color,
                                      BlendMode blendMode)
    {
        Vector2 corners[4] = { position, Vector2(position.x + size.x, position.y), position + size, Vector2(position.x, position.y + size.y) };
        Vector2 uvs[4] = { uvMin, Vector2(uvMax.x, uvMin.y), uvMax, Vector2(uvMin.x, uvMax.y) };
        AddOverlayCorners(texture, corners, uvs, color, blendMode);
    }

    // Display sprite recorded by the frontend DrawDisplaySprites, from the 800x600 display space.
    void SceneRenderer::AddOverlaySprite(const OverlaySprite& sprite)
    {
        auto* texture = GetSpriteTexture(sprite.Sprite);
        if (texture == nullptr)
            return;

        const auto& desc = _finalTarget->GetDesc();
        auto displayToTarget = Vector2(desc.Width / DISPLAY_WIDTH, desc.Height / DISPLAY_HEIGHT);
        Vector2 corners[4] = {};
        for (int i = 0; i < 4; i++)
            corners[i] = sprite.Corners[i] * displayToTarget;

        AddOverlayCorners(texture, corners, sprite.Sprite->UV, sprite.Color, sprite.BlendMode);
    }

    // Screen overlays: additive lightning flash, then the binocular or laser sight sprite fitted to the screen with the
    // red aiming point of the laser sight.
    void SceneRenderer::AddScreenOverlays(const UiFrame& ui)
    {
        const auto& desc = _finalTarget->GetDesc();
        auto targetSize = Vector2((float)desc.Width, (float)desc.Height);

        if (ui.FlashColor != Vector3::Zero)
        {
            auto color = Vector4(ui.FlashColor.x, ui.FlashColor.y, ui.FlashColor.z, 1.0f);
            AddOverlayQuad(_whiteTexture.get(), Vector2::Zero, targetSize, Vector2::Zero, Vector2::One, color, BlendMode::Additive);
        }

        auto* opticTexture = GetSpriteTexture(ui.OpticSprite);
        if (opticTexture == nullptr)
            return;

        // The laser sight sprite is fitted to the screen aspect; the binocular one is stretched.
        const auto& sprite = *ui.OpticSprite;
        auto uvStart = Vector2::Zero;
        auto uvEnd = Vector2::One;
        if (ui.IsLaserSight)
        {
            float screenAspect = targetSize.x / targetSize.y;
            float imageAspect = sprite.Width / (float)sprite.Height;
            float difference = (screenAspect > imageAspect) ? ((screenAspect - imageAspect) / screenAspect / 2.0f) : ((imageAspect - screenAspect) / imageAspect / 2.0f);
            auto& start = (screenAspect > imageAspect) ? uvStart.y : uvStart.x;
            auto& end = (screenAspect > imageAspect) ? uvEnd.y : uvEnd.x;
            start += difference;
            end -= difference;
        }

        auto scale = Vector2(sprite.Width / (float)opticTexture->GetDesc().Width, sprite.Height / (float)opticTexture->GetDesc().Height);
        AddOverlayQuad(opticTexture, Vector2::Zero, targetSize, uvStart * scale + sprite.UV[0], uvEnd * scale + sprite.UV[0], Vector4::One, BlendMode::AlphaBlend);

        // Aiming point: 4 by 4 pixels at the screen center.
        if (ui.IsLaserSight)
            AddOverlayQuad(_whiteTexture.get(), targetSize / 2.0f - Vector2(2.0f), Vector2(4.0f), Vector2::Zero, Vector2::One, Vector4(1.0f, 0.0f, 0.0f, 1.0f), BlendMode::Opaque);
    }

    // Glyph layout of DirectXTK SpriteFont::DrawString without rotation: offsets accumulate per glyph, whitespace
    // only advances and new lines restart at the line spacing.
    void SceneRenderer::AddOverlayText(const OverlayText& text, const Vector2& scale)
    {
        if (_font.Texture == nullptr)
            return;

        const auto& font = _font.Metrics;
        float inverseWidth = 1.0f / font.TextureWidth;
        float inverseHeight = 1.0f / font.TextureHeight;

        float x = 0.0f;
        float y = 0.0f;
        for (wchar_t character : TEN::Utils::ToWString(text.Text))
        {
            if (character == L'\r')
                continue;

            if (character == L'\n')
            {
                x = 0.0f;
                y += font.LineSpacing;
                continue;
            }

            const auto* glyphPointer = font.FindGlyph(character);
            if (glyphPointer == nullptr)
                continue;

            const auto& glyph = *glyphPointer;
            // Negative offsets never push a glyph before the start of the line.
            x = std::max(x + glyph.XOffset, 0.0f);

            float width = (float)(glyph.Right - glyph.Left);
            float height = (float)(glyph.Bottom - glyph.Top);
            // Whitespace glyphs with no visible area only advance the pen and emit no quad.
            if (!iswspace(character) || width > 1.0f || height > 1.0f)
            {
                auto position = Vector2(text.Position.x * scale.x + x * text.Scale * scale.y, (text.Position.y + (y + glyph.YOffset) * text.Scale) * scale.y);
                auto size = Vector2(width, height) * text.Scale * scale.y;
                AddOverlayQuad(_font.Texture.get(), position, size, Vector2(glyph.Left * inverseWidth, glyph.Top * inverseHeight),
                    Vector2(glyph.Right * inverseWidth, glyph.Bottom * inverseHeight), text.Color);
            }

            x += width + glyph.XAdvance;
        }
    }

    // HUD bar: a 9 slice border from the border sprite and the inner sprite clipped at the percentage. The
    // display space layout of RendererHudBar and GetHudBarTransform is rebuilt here for this target's aspect.
    void SceneRenderer::AddOverlayBar(const OverlayBar& bar)
    {
        constexpr auto DISPLAY_ASPECT = DISPLAY_WIDTH / DISPLAY_HEIGHT;
        constexpr auto BORDER_SIZE    = 1.0f;

        auto* borderTexture = (bar.Border != nullptr) ? GetSpriteTexture(bar.Border) : GetOverlayImageTexture(bar.BorderPath);
        auto* innerTexture = (bar.Inner != nullptr) ? GetSpriteTexture(bar.Inner) : GetOverlayImageTexture(bar.InnerPath);
        if (borderTexture == nullptr || innerTexture == nullptr)
            return;

        const auto& desc = _finalTarget->GetDesc();
        float aspect = (float)desc.Width / (float)desc.Height;
        auto scale = Vector2::One;
        auto sourcePivot = bar.Position;
        auto targetPivot = bar.Position;
        if (aspect >= 1.0f)
        {
            scale.y = aspect / DISPLAY_ASPECT;
        }
        else
        {
            scale.x = DISPLAY_ASPECT / aspect;
            sourcePivot = Vector2(bar.Position.x + bar.Size.x * 0.5f, bar.Position.y);
            targetPivot = bar.VerticalPosition;
        }

        auto toTarget = [&](float x, float y)
        {
            auto point = (Vector2(x, y) - sourcePivot) * scale + targetPivot;
            return Vector2(point.x * desc.Width / DISPLAY_WIDTH, point.y * desc.Height / DISPLAY_HEIGHT);
        };

        // Image files cover their whole texture.
        auto getSpriteUniforms = [](const RendererSprite* sprite, ITexture& texture, bool isInner)
        {
            auto uniforms = OverlayBarUniforms{};
            if (sprite != nullptr)
            {
                uniforms.BarStartUV = sprite->UV[0];
                uniforms.BarScale = Vector2(sprite->Width / (float)texture.GetDesc().Width, sprite->Height / (float)texture.GetDesc().Height);
            }

            uniforms.IsInner = isInner ? 1 : 0;
            return uniforms;
        };

        auto addQuad = [&](ITexture* texture, const OverlayBarUniforms& uniforms, const Vector2& min, const Vector2& max, const Vector2& uvMin, const Vector2& uvMax)
        {
            int firstVertex = (int)(_overlayVertexData.size() / sizeof(OverlayVertex));
            auto topLeft = toTarget(min.x, min.y);
            AddOverlayQuad(texture, topLeft, toTarget(max.x, max.y) - topLeft, uvMin, uvMax, Vector4::One);

            // Each bar part is its own draw with its uniforms.
            _overlayDraws.back() = OverlayDraw{ texture, firstVertex, 6, true, uniforms };
        };

        // Border: 9 slices with the UV split of RendererHudBar.
        auto border = Vector2(BORDER_SIZE * DISPLAY_ASPECT, BORDER_SIZE);
        float xs[4] = { bar.Position.x - border.x, bar.Position.x, bar.Position.x + bar.Size.x, bar.Position.x + bar.Size.x + border.x };
        float ys[4] = { bar.Position.y - border.y, bar.Position.y, bar.Position.y + bar.Size.y, bar.Position.y + bar.Size.y + border.y };
        const float uvs[4] = { 0.0f, 0.25f, 0.75f, 1.0f };

        auto borderUniforms = getSpriteUniforms(bar.Border, *borderTexture, false);
        for (int row = 0; row < 3; row++)
        {
            for (int column = 0; column < 3; column++)
            {
                addQuad(borderTexture, borderUniforms, Vector2(xs[column], ys[row]), Vector2(xs[column + 1], ys[row + 1]),
                    Vector2(uvs[column], uvs[row]), Vector2(uvs[column + 1], uvs[row + 1]));
            }
        }

        // Inner bar, clipped in the shader at the percentage.
        auto innerUniforms = getSpriteUniforms(bar.Inner, *innerTexture, true);
        innerUniforms.Percent = bar.Percent;
        innerUniforms.PoisonFactor = bar.IsPoisoned ? (std::sin((bar.Frame % 30) / 30.0f * PI_MUL_2) * 0.5f + 0.5f) : 0.0f;
        addQuad(innerTexture, innerUniforms, bar.Position, bar.Position + bar.Size, Vector2::Zero, Vector2::One);
    }

    // Image files of the 2D layer are decoded on first use and kept for the session.
    void SceneRenderer::LoadOverlayImages(const UiFrame& ui)
    {
        for (const auto& image : ui.Images)
            LoadOverlayImage(image.Path);

        for (const auto& bar : ui.Bars)
        {
            LoadOverlayImage(bar.BorderPath);
            LoadOverlayImage(bar.InnerPath);
        }
    }

    // Failed loads are cached as null textures, so a missing file is reported only once.
    void SceneRenderer::LoadOverlayImage(const std::string& path)
    {
        if (path.empty() || path == OVERLAY_VIDEO_PATH || _overlayImages.find(path) != _overlayImages.end())
            return;

        _overlayImages[path] = LoadTextureFile(path, "Overlay.Image");
    }

    // Decodes an image file into a texture without mips, as averaging straight alpha texels brightens transparent edges.
    // Returns null, with a warning, when the file is missing or cannot be decoded.
    std::unique_ptr<ITexture> SceneRenderer::LoadTextureFile(const std::string& path, const std::string& name)
    {
        auto file = std::ifstream(path, std::ios::binary);
        auto data = std::vector<unsigned char>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        auto texture = CreateLevelTexture(data, name, false);
        if (texture == nullptr)
            TENLog("Scene renderer: cannot load image " + path, LogLevel::Warning);

        return texture;
    }

    // The reserved video path maps to the background video frame while a video plays.
    ITexture* SceneRenderer::GetOverlayImageTexture(const std::string& path) const
    {
        if (path == OVERLAY_VIDEO_PATH)
            return (_isVideoActive ? _videoTexture.get() : nullptr);

        auto it = _overlayImages.find(path);
        return ((it != _overlayImages.end()) ? it->second.get() : nullptr);
    }

    // Presented frame: the last scene faded as the menu background, then the 2D layer in the frontend draw order.
    // String coordinates are in the screen resolution of the frontend.
    void SceneRenderer::CollectOverlay(const UiFrame& ui)
    {
        _overlayVertexData.clear();
        _overlayDraws.clear();
        _overlayObjectDraws.clear();
        _overlayInstanceData.clear();
        _overlayBoneData.clear();

        // Scene background, sharpened by RCAS when the color target holds an upscaled scene.
        const auto& desc = _finalTarget->GetDesc();
        auto targetSize = Vector2((float)desc.Width, (float)desc.Height);
        if (_hasScene && ui.BackgroundFade > 0.0f)
        {
            auto color = Vector4(ui.BackgroundFade, ui.BackgroundFade, ui.BackgroundFade, 1.0f);
            AddOverlayQuad(_colorTarget.get(), Vector2::Zero, targetSize, Vector2::Zero, Vector2::One, color, BlendMode::Opaque);
            _overlayDraws.back().IsSharpened = _isColorTargetUpscaled;
        }

        if (ui.ScreenWidth <= 0 || ui.ScreenHeight <= 0)
            return;

        // Layers in the frontend draw order.
        auto textScale = Vector2(targetSize.x / ui.ScreenWidth, targetSize.y / ui.ScreenHeight);
        for (const auto& layer : ui.Layers)
        {
            int end = layer.First + layer.Count;
            switch (layer.Type)
            {
            case OverlayLayerType::Texts:
                for (int i = layer.First; i < end && i < (int)ui.Texts.size(); i++)
                    AddOverlayText(ui.Texts[i], textScale);

                break;

            case OverlayLayerType::Bars:
                for (int i = layer.First; i < end && i < (int)ui.Bars.size(); i++)
                    AddOverlayBar(ui.Bars[i]);

                break;

            case OverlayLayerType::Sprites:
                for (int i = layer.First; i < end && i < (int)ui.Sprites.size(); i++)
                    AddOverlaySprite(ui.Sprites[i]);

                break;

            case OverlayLayerType::Images:
                for (int i = layer.First; i < end && i < (int)ui.Images.size(); i++)
                {
                    const auto& image = ui.Images[i];
                    auto* texture = GetOverlayImageTexture(image.Path);
                    if (texture != nullptr)
                        AddOverlayQuad(texture, image.Min * targetSize, (image.Max - image.Min) * targetSize, image.UVMin, image.UVMax, image.Color, image.BlendMode);
                }

                break;

            case OverlayLayerType::ScreenOverlays:
                AddScreenOverlays(ui);
                break;

            case OverlayLayerType::Objects:
                AddOverlayObjects(ui, layer);
                break;
            }
        }
    }

    // Objects of one layer share a depth buffer cleared before them, as for menus and display items. Buckets are
    // ordered per mesh, static buckets before animated ones.
    void SceneRenderer::AddOverlayObjects(const UiFrame& ui, const OverlayLayer& layer)
    {
        if (!_isLevelLoaded)
            return;

        int firstDraw = (int)_overlayObjectDraws.size();
        int end = std::min(layer.First + layer.Count, (int)ui.Objects.size());
        for (int objectIndex = layer.First; objectIndex < end; objectIndex++)
        {
            const auto& object = ui.Objects[objectIndex];
            int meshEnd = std::min(object.FirstMesh + object.MeshCount, (int)ui.ObjectMeshes.size());
            for (int meshIndex = object.FirstMesh; meshIndex < meshEnd; meshIndex++)
            {
                const auto& mesh = ui.ObjectMeshes[meshIndex];
                if (mesh.Mesh == nullptr)
                    continue;

                // Bones and instance of the mesh, then one draw per bucket.
                int boneOffset = (int)(_overlayBoneData.size() / sizeof(Matrix));
                int boneCount = std::clamp((int)ui.ObjectBones.size() - mesh.FirstBone, 0, mesh.BoneCount);
                if (boneCount > 0)
                {
                    const auto* bones = (const unsigned char*)(ui.ObjectBones.data() + mesh.FirstBone);
                    _overlayBoneData.insert(_overlayBoneData.end(), bones, bones + (boneCount * sizeof(Matrix)));
                }

                auto instance = GpuObjectInstance{};
                instance.World = mesh.World;
                instance.Color = object.Color;
                instance.AmbientLight = object.AmbientLight;
                // Skinning packs the bone offset in the low 24 bits and the skinning mode in the high 8 bits.
                instance.Skinning = ((unsigned int)boneOffset & 0xFFFFFF) | ((unsigned int)((boneCount > 0) ? SKINNING_FULL : SKINNING_NONE) << 24);

                int instanceIndex = (int)(_overlayInstanceData.size() / sizeof(GpuObjectInstance));
                const auto* bytes = (const unsigned char*)&instance;
                _overlayInstanceData.insert(_overlayInstanceData.end(), bytes, bytes + sizeof(instance));

                // Two sweeps over the buckets keep static buckets before animated ones.
                for (int animated = 0; animated < 2; animated++)
                {
                    for (const auto& bucket : mesh.Mesh->Buckets)
                    {
                        if (bucket.Animated != (animated == 1) || bucket.NumIndices <= 0)
                            continue;

                        bool isAlphaTested = object.IsAlphaTested && (bucket.BlendMode == BlendMode::AlphaTest);
                        _overlayObjectDraws.push_back(OverlayObjectDraw{ &bucket, instanceIndex, objectIndex, GetOverlayObjectBlendMode(bucket.BlendMode, object.Color.w), isAlphaTested });
                    }
                }
            }
        }

        int drawCount = (int)_overlayObjectDraws.size() - firstDraw;
        if (drawCount == 0)
            return;

        // The overlay draw of an object range stores the range of object draws in its vertex fields.
        auto draw = OverlayDraw{};
        draw.FirstVertex = firstDraw;
        draw.VertexCount = drawCount;
        draw.IsObjects = true;
        _overlayDraws.push_back(draw);
    }

    // Object draws read the material, light and decal buffers of the scene; frames without a scene fill them here.
    void SceneRenderer::UploadOverlayData(bool hasScene)
    {
        UploadFrameStorage(_overlayVertexBuffer, _overlayVertexData, (int)sizeof(OverlayVertex), BufferUsage::Vertex, "Frame.OverlayVertices");
        if (_overlayObjectDraws.empty())
            return;

        UploadFrameStorage(_overlayInstanceBuffer, _overlayInstanceData, (int)sizeof(GpuObjectInstance), BufferUsage::GraphicsStorageRead, "Frame.OverlayInstances");
        UploadFrameStorage(_overlayBoneBuffer, _overlayBoneData, (int)sizeof(Matrix), BufferUsage::GraphicsStorageRead, "Frame.OverlayBones");
        if (hasScene)
            return;

        CollectMaterials(0.0f);
        UploadMaterials();

        // Created empty if no scene was rendered yet.
        auto noData = std::vector<unsigned char>{};
        if (_lightBuffer.Buffer == nullptr)
            UploadFrameStorage(_lightBuffer, noData, (int)sizeof(GpuLight), BufferUsage::GraphicsStorageRead, "Frame.Lights");

        if (_decalBuffer.Buffer == nullptr)
            UploadFrameStorage(_decalBuffer, noData, (int)sizeof(GpuDecal), BufferUsage::GraphicsStorageRead, "Frame.Decals");

        if (_lightClusterBuffer.Buffer == nullptr)
            UploadFrameStorage(_lightClusterBuffer, noData, (int)sizeof(unsigned int) * 2, BufferUsage::GraphicsStorageRead, "Frame.LightClusters");
    }

    // One quad run inside an open pass. Bars push their own uniforms, the sharpened scene background the RCAS constants.
    void SceneRenderer::DrawOverlayQuad(ICommandBuffer& commandBuffer, IRenderPass& renderPass, const OverlayDraw& draw,
                                        const BufferBinding& vertices, IGraphicsPipeline*& lastPipeline)
    {
        auto* pipeline = draw.IsBar ? _overlayBarPipeline.get() : (draw.IsSharpened ? _rcasPipeline.get() : GetOverlayPipeline(draw.BlendMode));
        if (pipeline != lastPipeline)
        {
            renderPass.BindPipeline(pipeline);
            renderPass.BindVertexBuffers(0, &vertices, 1);
            lastPipeline = pipeline;
        }

        if (draw.IsBar)
            commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 0, &draw.Bar, sizeof(draw.Bar));
        else if (draw.IsSharpened)
            PushRcasUniforms(commandBuffer);

        // The point filter of the level script applies to sprites, images and bars, not to the text and the scene.
        bool isPointFiltered = (_isPointFilterEnabled && draw.Texture != _font.Texture.get() && draw.Texture != _colorTarget.get());
        auto binding = TextureSamplerBinding{ draw.Texture, isPointFiltered ? _pointClampSampler.get() : _linearClampSampler.get() };
        renderPass.BindPixelSamplers(0, &binding, 1);
        renderPass.Draw(draw.VertexCount, 1, draw.FirstVertex, 0);
    }

    // Overlay of a frame presented independently of the game thread: the SMAA resolve draws the scene background in
    // place of the first quad run. The scene and overlay data belong to this submitted frame, even when the game is
    // recording the next scene.
    void SceneRenderer::DrawIndependentOverlay(ICommandBuffer& commandBuffer, ITexture* target)
    {
        const auto& desc = _presentFrame.Scene->GetDesc();
        auto uniforms = OverlayUniforms{ Vector2(1.0f / desc.Width, 1.0f / desc.Height) };
        commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 0, &uniforms, sizeof(uniforms));

        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = target;
        colorTarget.Load = LoadOp::DontCare;
        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        DrawSmaaBlend(commandBuffer, *renderPass, _presentFrame.Scene.get(), _presentFrame.Weights, _presentFrame.SmaaMode, true);

        auto vertices = BufferBinding{ _presentFrame.Vertices.Buffer.get(), 0 };
        IGraphicsPipeline* lastPipeline = nullptr;
        for (auto draw = _presentFrame.Draws.begin() + 1; draw != _presentFrame.Draws.end(); ++draw)
            DrawOverlayQuad(commandBuffer, *renderPass, *draw, vertices, lastPipeline);

        commandBuffer.EndRenderPass();
    }

    // Quad runs up to the next object range, in one pass; returns the index of the first draw not drawn.
    int SceneRenderer::DrawOverlayQuads(ICommandBuffer& commandBuffer, int firstDraw, bool isFirstPass, bool resolveSmaa)
    {
        // Object passes overwrite vertex slot 0.
        const auto& desc = _finalTarget->GetDesc();
        auto uniforms = OverlayUniforms{ Vector2(1.0f / desc.Width, 1.0f / desc.Height) };
        commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 0, &uniforms, sizeof(uniforms));

        auto colorTarget = ColorTargetInfo{};
        colorTarget.Texture = _finalTarget.get();
        colorTarget.Load = resolveSmaa ? LoadOp::DontCare : (isFirstPass ? LoadOp::Clear : LoadOp::Load);
        colorTarget.ClearColor[3] = 1.0f;

        auto* renderPass = commandBuffer.BeginRenderPass(&colorTarget, 1, nullptr);
        auto vertexBinding = BufferBinding{ _overlayVertexBuffer.Buffer.get(), 0 };

        IGraphicsPipeline* lastPipeline = nullptr;
        if (resolveSmaa)
            DrawDeferredSmaa(commandBuffer, *renderPass);

        int drawIndex = firstDraw + (resolveSmaa ? 1 : 0);
        for (; drawIndex < (int)_overlayDraws.size(); drawIndex++)
        {
            const auto& draw = _overlayDraws[drawIndex];
            if (draw.IsObjects)
                break;

            DrawOverlayQuad(commandBuffer, *renderPass, draw, vertexBinding, lastPipeline);
            CountDraw(DrawCategory::Overlay, draw.VertexCount / 3);
        }

        commandBuffer.EndRenderPass();
        return drawIndex;
    }

    // Object range in its own pass over the final target, with the overlay depth target as a cleared depth buffer.
    // The emissive output goes to the overlay emissive target, for the menu glow. At native scale both are the scene
    // depth and prepass emissive targets, whose scene contents were already consumed; below it, window sized copies.
    void SceneRenderer::DrawOverlayObjects(ICommandBuffer& commandBuffer, const UiFrame& ui, const OverlayDraw& draw, bool isFirstPass, bool isFirstObjectPass)
    {
        const auto& desc = _finalTarget->GetDesc();

        // Every uniform slot of the object shaders holds data before the first draw, as in RenderFrame.
        auto drawVertexUniforms = DrawVertexUniforms{ NO_VALUE };
        auto skyVertexUniforms = SkyVertexUniforms{};
        auto fogBulbUniforms = FogBulbUniforms{};
        auto drawPixelUniforms = DrawPixelUniforms{};
        auto framePixelUniforms = FramePixelUniforms{};
        framePixelUniforms.CameraDirection = -Vector3::UnitZ;
        framePixelUniforms.Gamma = ui.Gamma;
        framePixelUniforms.InverseViewportSize = Vector2(1.0f / desc.Width, 1.0f / desc.Height);
        commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 1, &drawVertexUniforms, sizeof(drawVertexUniforms));
        commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 2, &skyVertexUniforms, sizeof(skyVertexUniforms));
        commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 3, &fogBulbUniforms, sizeof(fogBulbUniforms));
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 0, &framePixelUniforms, sizeof(framePixelUniforms));
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 1, &drawPixelUniforms, sizeof(drawPixelUniforms));
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &_shadowUniforms, sizeof(_shadowUniforms));

        // Final target and emissive target; the emissive one is cleared only by the first object range of the frame.
        ColorTargetInfo colorTargets[2] = {};
        colorTargets[0].Texture = _finalTarget.get();
        colorTargets[0].Load = isFirstPass ? LoadOp::Clear : LoadOp::Load;
        colorTargets[0].ClearColor[3] = 1.0f;
        colorTargets[1].Texture = _overlayTargets.Emissive;
        colorTargets[1].Load = isFirstObjectPass ? LoadOp::Clear : LoadOp::Load;

        auto depthTarget = DepthTargetInfo{};
        depthTarget.Texture = _overlayTargets.Depth;
        depthTarget.Load = LoadOp::Clear;
        depthTarget.Store = StoreOp::DontCare;
        depthTarget.ClearDepth = 1.0f;

        commandBuffer.PushDebugGroup("Overlay objects");
        auto* renderPass = commandBuffer.BeginRenderPass(colorTargets, 2, &depthTarget);

        IBuffer* storageBuffers[4] = { _animatedFramesBuffer.get(), _animatedSetsBuffer.get(), _overlayInstanceBuffer.Buffer.get(), _overlayBoneBuffer.Buffer.get() };

        const IGraphicsPipeline* lastPipeline = nullptr;
        // Tracks which object the current frame uniforms belong to, to avoid pushing them again for each bucket.
        int lastObject = NO_VALUE;
        auto state = BucketBindState{};

        for (int i = draw.FirstVertex; i < draw.FirstVertex + draw.VertexCount; i++)
        {
            const auto& objectDraw = _overlayObjectDraws[i];
            const auto& object = ui.Objects[objectDraw.Object];

            auto* pipeline = GetScenePipeline(SceneShader::Inventory, objectDraw.BlendMode);
            if (pipeline == nullptr)
                continue;

            if (pipeline != lastPipeline)
            {
                renderPass->BindPipeline(pipeline);
                renderPass->BindVertexStorageBuffers(0, storageBuffers, 4);
                BindScenePixelStorage(*renderPass);
                BindLevelGeometry(*renderPass, MeshSource::Moveables, true);
                lastPipeline = pipeline;
                state = BucketBindState{};
            }

            // Each object has its own camera and animation frame.
            if (objectDraw.Object != lastObject)
            {
                auto frameVertexUniforms = FrameVertexUniforms{};
                frameVertexUniforms.ViewProjection = object.ViewProjection;
                frameVertexUniforms.Frame = object.Frame;
                frameVertexUniforms.InterpolatedFrame = object.InterpolatedFrame;
                commandBuffer.PushUniforms(RHI::ShaderStage::Vertex, 0, &frameVertexUniforms, sizeof(frameVertexUniforms));
                lastObject = objectDraw.Object;
            }

            auto drawInfo = BucketDrawInfo{};
            drawInfo.IsAlphaTestDisabled = !objectDraw.IsAlphaTested;
            BindBucket(commandBuffer, *renderPass, *objectDraw.Bucket, _moveableTextures, objectDraw.BlendMode, 0, drawInfo, state);
            DrawBucket(*renderPass, MeshSource::Moveables, *objectDraw.Bucket, 1, objectDraw.Instance);
        }

        commandBuffer.EndRenderPass();
        commandBuffer.PopDebugGroup();
    }

    // Quad runs and object ranges in the frontend draw order; the first pass clears the final target.
    void SceneRenderer::RenderOverlay(ICommandBuffer& commandBuffer, const UiFrame& ui)
    {
        commandBuffer.PushDebugGroup("Overlay");

        // At full brightness the resolve itself can draw the scene background. Menus resolve into the color target instead,
        // because their post-process writes the final frame over the antialiasing source that the resolve reads, and freeze
        // mode presents the same background again without a new scene.
        bool resolveSmaa = _deferredSmaaWeights != nullptr && _hasScene && ui.BackgroundFade == 1.0f && !ui.IsMenu;
        if (_deferredSmaaWeights != nullptr && ui.BackgroundFade > 0.0f && !resolveSmaa)
            ResolveDeferredSmaa(commandBuffer);

        int drawIndex = 0;
        bool isFirstPass = true;
        bool isFirstObjectPass = true;
        // The loop body always runs once, so an empty overlay still clears the final target in the first pass.
        do
        {
            if (drawIndex < (int)_overlayDraws.size() && _overlayDraws[drawIndex].IsObjects)
            {
                DrawOverlayObjects(commandBuffer, ui, _overlayDraws[drawIndex], isFirstPass, isFirstObjectPass);
                isFirstObjectPass = false;
                drawIndex++;
            }
            else
            {
                drawIndex = DrawOverlayQuads(commandBuffer, drawIndex, isFirstPass, resolveSmaa && isFirstPass);
            }

            isFirstPass = false;
        }
        while (drawIndex < (int)_overlayDraws.size());

        commandBuffer.PopDebugGroup();
    }

    // Menus apply glow and antialiasing to the whole menu image. The glow comes from the object emissive only, so menus
    // without objects skip it.
    void SceneRenderer::RenderMenuPostProcess(ICommandBuffer& commandBuffer, const UiFrame& ui)
    {
        bool isGlowActive = (_hasEmissiveMaps && !_overlayObjectDraws.empty());
        if (!ui.IsMenu || (!isGlowActive && ui.AntialiasingMode == 0))
            return;

        commandBuffer.PushDebugGroup("Menu post-process");

        // Every uniform slot of the fullscreen shaders holds data before their draws, as in RenderFrame.
        auto framePixelUniforms = FramePixelUniforms{};
        auto drawPixelUniforms = DrawPixelUniforms{};
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 0, &framePixelUniforms, sizeof(framePixelUniforms));
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 1, &drawPixelUniforms, sizeof(drawPixelUniforms));
        commandBuffer.PushUniforms(RHI::ShaderStage::Pixel, 2, &_shadowUniforms, sizeof(_shadowUniforms));

        // The final target, combined with the glow or copied as is, goes to the antialiasing source, which is then
        // antialiased or copied back into the final target.
        if (isGlowActive)
        {
            commandBuffer.PushDebugGroup("Glow");
            BlurEmissive(commandBuffer, _overlayTargets.Emissive, _overlayTargets.Glow);
            commandBuffer.PopDebugGroup();

            TextureSamplerBinding bindings[2] = { { _finalTarget.get(), _linearClampSampler.get() }, { _overlayTargets.Glow, _linearClampSampler.get() } };
            RenderFullscreenPass(commandBuffer, _glowCombinePipeline.get(), _overlayTargets.AntialiasingSource, bindings, 2, "Glow combine");
        }
        else
        {
            commandBuffer.BlitTexture(_finalTarget.get(), _overlayTargets.AntialiasingSource);
        }

        if (ui.AntialiasingMode != 0)
            RenderAntialiasing(commandBuffer, ui.AntialiasingMode, _overlayTargets.AntialiasingSource, _finalTarget.get());
        else
            commandBuffer.BlitTexture(_overlayTargets.AntialiasingSource, _finalTarget.get());

        commandBuffer.PopDebugGroup();
    }
}
