#pragma once

// Mode and size of the game window, owned by the game. The window follows the configured resolution and windowed
// mode: its size in windowed mode, the display mode in full screen. The frontend lays out frames at the configured
// resolution and the renderer draws at the window size, so the two always match.

namespace TEN::Window
{
	void ApplyWindowMode();
	void ToggleWindowMode();
}
