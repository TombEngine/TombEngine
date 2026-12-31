#pragma once

namespace TEN::Platform
{
#ifndef SDL_PLATFORM_WIN32
	// Title level written when a game has none. Windows embeds it as a resource; elsewhere CMake compiles
	// Resources/title.bin into an array.
	extern const unsigned char TITLE_LEVEL_DATA[];
	extern const unsigned int  TITLE_LEVEL_SIZE;

	void InstallSignalHandlers();
#endif

	bool WriteTitleLevel(const std::string& levelPath, const void* data, unsigned int size);
}
