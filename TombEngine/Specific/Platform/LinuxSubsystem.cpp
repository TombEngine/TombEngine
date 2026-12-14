#include "framework.h"
#include "Specific/Platform/LinuxSubsystem.h"

#include "Specific/Platform/PlatformUtils.h"

#ifdef SDL_PLATFORM_LINUX

#include <unistd.h>

namespace TEN::Platform
{
	void LinuxSubsystem::Initialize()
	{
		// Inherit UTF-8 locale from the environment (standard on modern Linux).
		setlocale(LC_ALL, "");
	}

	void LinuxSubsystem::Tick()
	{
		// No periodic Linux-specific work required.
	}

	void LinuxSubsystem::Shutdown()
	{
		// No Linux-specific shutdown required.
	}

	SDL_Window* LinuxSubsystem::GetSDL3Window()
	{
		return _window;
	}

	void LinuxSubsystem::SetSDL3Window(SDL_Window* window)
	{
		_window = window;
	}

	std::string LinuxSubsystem::GetBinaryPath(bool includeExeName)
	{
		static const int MAX_PATH_LENGTH = 1024;
		char buffer[MAX_PATH_LENGTH] = {};

		ssize_t len = readlink("/proc/self/exe", buffer, MAX_PATH_LENGTH - 1);
		if (len <= 0)
		{
			TENLog("Can't get current assembly path", LogLevel::Error);
			return std::string();
		}

		buffer[len] = '\0';

		auto result = std::string(buffer, len);
		std::replace(result.begin(), result.end(), '\\', '/');

		if (includeExeName)
			return result;

		size_t pos = result.find_last_of("/");
		return (pos != std::string::npos) ? result.substr(0, pos + 1) : std::string();
	}

	VideoMemoryInfo LinuxSubsystem::GetVideoMemoryInfo(const std::string& adapterName)
	{
		// Not reported yet.
		return {};
	}

	void LinuxSubsystem::InstallCrashHandler()
	{
		InstallSignalHandlers();
	}

	void LinuxSubsystem::CheckPrerequisites()
	{
		// No Linux-specific prerequisites to check.
	}

	void LinuxSubsystem::ConfigureConsole()
	{
		// No Linux-specific console things to configure.
	}

	void LinuxSubsystem::HideConsole()
	{
		// No-op on Linux; console hiding is not applicable.
	}

	void LinuxSubsystem::ShowErrorMessage(const std::string& msg)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tomb Engine", msg.c_str(), _window);
	}

	void LinuxSubsystem::InitialiseAudioCodecs()
	{
		// No-op: BASS handles MSADPCM internally on Linux.
	}

	void LinuxSubsystem::ReleaseAudioCodecs()
	{
		// No-op: BASS handles MSADPCM internally on Linux.
	}

	bool LinuxSubsystem::CreateDummyTitleLevel(const std::string& levelPath)
	{
		return WriteTitleLevel(levelPath, TITLE_LEVEL_DATA, TITLE_LEVEL_SIZE);
	}

	std::unique_ptr<ISubsystem> CreatePlatformSubsystem()
	{
		return std::make_unique<LinuxSubsystem>();
	}
}

#endif
