#include "framework.h"
#include "Specific/Platform/MacOSSubsystem.h"

#include "Specific/Platform/PlatformUtils.h"

#ifdef SDL_PLATFORM_MACOS

#include <mach-o/dyld.h>

namespace TEN::Platform
{
	void MacOSSubsystem::Initialize()
	{
		// Inherit UTF-8 locale from the environment (standard on macOS).
		setlocale(LC_ALL, "");
	}

	void MacOSSubsystem::Tick()
	{
		// No periodic macOS-specific work required.
	}

	void MacOSSubsystem::Shutdown()
	{
		// No macOS-specific shutdown required.
	}

	SDL_Window* MacOSSubsystem::GetSDL3Window()
	{
		return _window;
	}

	void MacOSSubsystem::SetSDL3Window(SDL_Window* window)
	{
		_window = window;
	}

	std::string MacOSSubsystem::GetBinaryPath(bool includeExeName)
	{
		uint32_t bufSize = 0;
		_NSGetExecutablePath(nullptr, &bufSize);

		auto buffer = std::vector<char>(bufSize);
		if (_NSGetExecutablePath(buffer.data(), &bufSize) != 0)
		{
			TENLog("Can't get current assembly path", LogLevel::Error);
			return std::string();
		}

		// Resolve symlinks via realpath.
		char resolved[PATH_MAX] = {};
		if (realpath(buffer.data(), resolved) == nullptr)
		{
			TENLog("Can't resolve assembly path", LogLevel::Error);
			return std::string();
		}

		auto result = std::string(resolved);
		std::replace(result.begin(), result.end(), '\\', '/');

		if (includeExeName)
			return result;

		size_t pos = result.find_last_of("/");
		return (pos != std::string::npos) ? result.substr(0, pos + 1) : std::string();
	}

	VideoMemoryInfo MacOSSubsystem::GetVideoMemoryInfo(const std::string& adapterName)
	{
		// Not reported yet.
		return {};
	}

	void MacOSSubsystem::InstallCrashHandler()
	{
		InstallSignalHandlers();
	}

	void MacOSSubsystem::CheckPrerequisites()
	{
		// No macOS-specific prerequisites to check.
	}

	void MacOSSubsystem::ConfigureConsole()
	{
		// No macOS-specific console things to configure.
	}

	void MacOSSubsystem::HideConsole()
	{
		// No-op on macOS; console hiding is not applicable.
	}

	void MacOSSubsystem::ShowErrorMessage(const std::string& msg)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tomb Engine", msg.c_str(), _window);
	}

	void MacOSSubsystem::InitialiseAudioCodecs()
	{
		// No-op: BASS handles MSADPCM internally on macOS.
	}

	void MacOSSubsystem::ReleaseAudioCodecs()
	{
		// No-op: BASS handles MSADPCM internally on macOS.
	}

	bool MacOSSubsystem::CreateDummyTitleLevel(const std::string& levelPath)
	{
		return WriteTitleLevel(levelPath, TITLE_LEVEL_DATA, TITLE_LEVEL_SIZE);
	}

	std::unique_ptr<ISubsystem> CreatePlatformSubsystem()
	{
		return std::make_unique<MacOSSubsystem>();
	}
}

#endif
