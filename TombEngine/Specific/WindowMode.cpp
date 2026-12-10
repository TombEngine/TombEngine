#include "framework.h"
#include "Specific/WindowMode.h"

#include "Specific/configuration.h"
#include "Specific/EngineMain.h"

namespace TEN::Window
{
	// Applies the configured window mode and, in windowed mode, the configured size to the SDL window.
	void ApplyWindowMode()
	{
		auto* window = g_Platform->GetSDL3Window();
		if (window == nullptr)
			return;

		if (!g_Configuration.EnableWindowedMode)
		{
			SDL_SetWindowAlwaysOnTop(window, true);
			SDL_SetWindowFullscreen(window, true);

			SDL_SyncWindow(window);
			return;
		}

		SDL_SetWindowFullscreen(window, false);
		SDL_SetWindowAlwaysOnTop(window, false);
		SDL_SetWindowBordered(window, true);

		SDL_SetWindowSize(window, g_Configuration.ScreenWidth, g_Configuration.ScreenHeight);
		SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);

		SDL_RestoreWindow(window);
		SDL_RaiseWindow(window);
		SDL_SyncWindow(window);
	}

	// Switches between full screen and windowed mode and saves the choice.
	void ToggleWindowMode()
	{
		g_Configuration.EnableWindowedMode = !g_Configuration.EnableWindowedMode;
		SaveConfiguration();
		ApplyWindowMode();
	}
}
