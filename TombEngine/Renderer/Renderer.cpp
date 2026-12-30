#include "framework.h"
#include "Renderer/Renderer.h"

#include "Renderer/Backend/SceneRenderer.h"
#include "Renderer/UI/ImGuiIntegration.h"
#include "Specific/clock.h"

// Global renderer instance and its lifetime: construction, release of level data, video sprite state, frame
// synchronization and small state accessors. GPU resources are owned by Backend::g_SceneRenderer.

namespace TEN::Renderer
{
	Renderer g_Renderer;

	// Placeholder cameras so the views are valid before the first frame; they are replaced by UpdateCameraMatrices.
	Renderer::Renderer() :
		_gameCamera({ 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1, 1, 0, 1, 10, 90),
		_oldGameCamera({ 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1, 1, 0, 1, 10, 90),
		_currentGameCamera({ 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1, 1, 0, 1, 10, 90)
	{
	}

	Renderer::~Renderer()
	{
		ImGuiShutdown();
		FreeRendererData();
	}

	// Releases the renderer data of the current level, including the meshes allocated by PrepareDataForTheRenderer.
	// GPU resources are not released here, they belong to the scene renderer.
	void Renderer::FreeRendererData()
	{
		_items.resize(0);
		_moveableObjects.resize(0);
		_staticObjects.clear();
		_sprites.resize(0);
		_rooms.resize(0);
		_animatedTextureSets.resize(0);

		_shadowLight = nullptr;

		_dynamicLightList = 0;
		for (auto& dynamicLightList : _dynamicLights)
			dynamicLightList.resize(0);
		_frozenLightCount = NO_VALUE;

		// A scene dumped at the end of the level may have recorded HUD objects and sprites of the level being freed.
		ClearUiFrame();

		for (auto& mesh : _meshes)
			delete mesh;
		_meshes.resize(0);

		_videoSprite = {};
	}

	// Blocks further debug primitives, debug messages and dynamic lights until the next PrepareScene.
	void Renderer::Lock()
	{
		_isLocked = true;
	}

	// Video frames fill the whole sprite; the scene renderer uploads the frame of the video handler.
	void Renderer::UpdateVideoSprite(int width, int height)
	{
		_videoSprite.Width = width;
		_videoSprite.Height = height;
		_videoSprite.UV[0] = Vector2(0.0f, 0.0f);
		_videoSprite.UV[1] = Vector2(1.0f, 0.0f);
		_videoSprite.UV[2] = Vector2(1.0f, 1.0f);
		_videoSprite.UV[3] = Vector2(0.0f, 1.0f);
	}

	// The video sprite counts as active while it has a size.
	void Renderer::ClearVideoSprite()
	{
		_videoSprite = {};
	}

	bool Renderer::IsVideoSpriteActive() const
	{
		return (_videoSprite.Width > 0);
	}

	// Debug key action: shaders compile on a worker thread and replace the pipelines at the start of a later frame.
	void Renderer::ReloadShaders()
	{
		Backend::g_SceneRenderer.ReloadShaders();
	}

	// Busy waits until at least two game ticks have elapsed, so the game never advances less than two ticks per call,
	// and returns the number of elapsed ticks.
	int Renderer::Synchronize()
	{
		constexpr auto TICK_COUNT_MIN = 2;

		int elapsedTicks = TimeSync();
		if (elapsedTicks < TICK_COUNT_MIN)
		{
			for (int i = elapsedTicks; i < TICK_COUNT_MIN; i++)
			{
				while (!TimeSync())
				{
				}
			}

			elapsedTicks = TICK_COUNT_MIN;
		}

		return elapsedTicks;
	}

	// Loading progress callback: value is a percentage, shown on the loading bar of the loading screen.
	void Renderer::UpdateProgress(float value)
	{
		RenderLoadingScreen(value);
	}

	// Frame rate averaged over 10 rendered frames.
	float Renderer::CalculateFrameRate()
	{
		constexpr auto FRAME_COUNT = 10;

		static int lastTime = clock();
		static int frameCount = 0;
		static float fps = 0.0f;

		frameCount++;
		if (frameCount == FRAME_COUNT)
		{
			auto currentTime = clock();
			double elapsedTime = (currentTime - lastTime) / (double)CLOCKS_PER_SEC;
			lastTime = currentTime;
			fps = (float)(frameCount / elapsedTime);
			frameCount = 0;
		}

		_fps = fps;
		return fps;
	}
}
