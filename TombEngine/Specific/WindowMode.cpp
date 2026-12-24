#include "framework.h"
#include "Specific/WindowMode.h"

#include "Specific/configuration.h"
#include "Specific/EngineMain.h"

namespace TEN::Window
{
	// Full screen mode of the configured resolution. The frontend lays out the 2D layer and culls rooms at the configured
	// resolution while the renderer draws at the window size, so both must match. The desktop resolution keeps borderless
	// full screen without a mode change; any other resolution switches the display to its closest mode.
	static bool SetFullscreenMode(SDL_Window* window)
	{
		auto display = SDL_GetDisplayForWindow(window);
		const auto* desktopMode = SDL_GetDesktopDisplayMode(display);
		if (desktopMode == nullptr)
			return SDL_SetWindowFullscreenMode(window, nullptr);

		if (desktopMode->w == g_Configuration.ScreenWidth && desktopMode->h == g_Configuration.ScreenHeight)
			return SDL_SetWindowFullscreenMode(window, nullptr);

		// Focus changes apply the window mode again; the current mode is kept to avoid a needless mode change.
		const auto* currentMode = SDL_GetWindowFullscreenMode(window);
		if (currentMode != nullptr && currentMode->w == g_Configuration.ScreenWidth && currentMode->h == g_Configuration.ScreenHeight)
			return true;

		auto mode = SDL_DisplayMode{};
		if (!SDL_GetClosestFullscreenDisplayMode(display, g_Configuration.ScreenWidth, g_Configuration.ScreenHeight, desktopMode->refresh_rate, false, &mode))
		{
			TENLog(fmt::format("No {}x{} full screen display mode: {}", g_Configuration.ScreenWidth, g_Configuration.ScreenHeight, SDL_GetError()), LogLevel::Warning);
			return SDL_SetWindowFullscreenMode(window, nullptr);
		}

		TENLog(fmt::format("Full screen display mode {}x{} at {:.0f} Hz.", mode.w, mode.h, mode.refresh_rate), LogLevel::Info);
		return SDL_SetWindowFullscreenMode(window, &mode);
	}

	// Applies the configured window mode and the configured size to the SDL window: the window size in windowed mode,
	// the display mode in full screen.
	void ApplyWindowMode()
	{
		auto* window = g_Platform->GetSDL3Window();
		if (window == nullptr)
			return;

		if (!g_Configuration.EnableWindowedMode)
		{
			if (!SetFullscreenMode(window))
				TENLog(std::string("Cannot set the full screen display mode: ") + SDL_GetError(), LogLevel::Warning);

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
