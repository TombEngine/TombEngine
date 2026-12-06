#include "framework.h"
#include "Renderer/Renderer.h"

#include "Renderer/UI/ImGuiIntegration.h"
#include "Renderer/RendererUtils.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/configuration.h"
#include "Specific/memory/Vector.h"
#include "Specific/trutils.h"
#include "Specific/Video/Video.h"
#include "Specific/EngineMain.h"

extern GameConfiguration g_Configuration;

using namespace TEN::Renderer::Utils;
using namespace TEN::Video;

// Startup of the frontend: view sizes, font and common images, preallocated per-frame lists,
// HUD bars, volumetric cloud noise, video player and ImGui. The GPU device is created by the scene renderer.

namespace TEN::Renderer
{
	void Renderer::Initialize(const std::string& gameDir)
	{
		TENLog("Initializing renderer...", LogLevel::Info);

		// Only the frontend state is created here; the scene renderer creates the device and the window resources.
		UpdateViewSizes();
		InitializeCommonTextures();

		// Preallocate lists.
		// Debug primitives and dynamic lights live in preallocated vectors so that no allocation happens per frame.
		_lines3DToDraw = createVector<RendererLine3D>(MAX_LINES_3D);
		_triangles3DToDraw = createVector<RendererTriangle3D>(MAX_TRIANGLES_3D);

		for (auto& dynamicLightList : _dynamicLights)
			dynamicLightList = createVector<RendererLight>(MAX_DYNAMIC_LIGHTS);

		InitializeGameBars();
		InitializeVolumetricClouds();

		g_VideoPlayer.Initialize(gameDir);

		// Initialize ImGui debug overlay.
		ImGuiInit(g_Platform->GetSDL3Window());
	}

	// Rebuilds the size dependent matrices of the cached views when the configured screen resolution changes.
	// Gameplay rebuilds these via UpdateCameraMatrices() every frame, but title and pause paths reuse the last values.
	void Renderer::UpdateViewSizes()
	{
		auto size = GetConfiguredScreenResolution();
		if (size == _viewSize)
			return;

		_viewSize = size;
		for (auto* view : { &_gameCamera, &_oldGameCamera, &_currentGameCamera })
		{
			view->Camera.ViewSize = { (float)size.x, (float)size.y };
			view->Camera.InvViewSize = { 1.0f / size.x, 1.0f / size.y };
			view->Camera.Projection = Matrix::CreatePerspectiveFieldOfView(view->Camera.FOV, (float)size.x / (float)size.y, view->Camera.NearPlane, view->Camera.FarPlane);
			view->Camera.ViewProjection = view->Camera.View * view->Camera.Projection;
			view->Camera.Frustum.Update(view->Camera.View, view->Camera.Projection);
		}
	}

	// Loads the game font and the logo and loading bar images, and sets up the white sprite.
	void Renderer::InitializeCommonTextures()
	{
		auto fontPath = GetAssetPath("Textures/Font.spritefont");
		if (!std::filesystem::is_regular_file(fontPath) || !_gameFont.Load(fontPath))
			throw std::runtime_error("Font not found; path " + fontPath + " is missing.");

		_logo = LoadImage(GetAssetPath("Textures/Logo.png"));
		_loadingBarBorder = LoadImage(GetAssetPath("Textures/LoadingBarBorder.png"));
		_loadingBarInner = LoadImage(GetAssetPath("Textures/LoadingBarInner.png"));

		// Colored quads use the white texture of the scene renderer.
		_whiteSprite = RendererSprite{ 1, 1, { Vector2(0.0f, 0.0f), Vector2(1.0f, 0.0f), Vector2(1.0f, 1.0f), Vector2(0.0f, 1.0f) } };
	}
}
