#pragma once

// Mode and size of the game window, owned by the game. The window follows the configured resolution and
// windowed mode; the renderer only reads the configured resolution.

namespace TEN::Window
{
	void ApplyWindowMode();
	void ToggleWindowMode();
}
