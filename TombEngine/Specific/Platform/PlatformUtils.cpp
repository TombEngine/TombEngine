#include "framework.h"
#include "Specific/Platform/PlatformUtils.h"

#ifndef SDL_PLATFORM_WIN32
#include <csignal>
#include <execinfo.h>
#endif
#include <filesystem>
#include <fstream>

#include "Game/control/control.h"

namespace TEN::Platform
{
#ifndef SDL_PLATFORM_WIN32
	// Function names come from the symbols the Linux build exports; addr2line resolves the offsets of the others.
	static void LogStackTrace()
	{
		constexpr auto STACK_DEPTH = 32;

		void* frames[STACK_DEPTH];
		int frameCount = backtrace(frames, STACK_DEPTH);

		char** symbols = backtrace_symbols(frames, frameCount);
		if (symbols == nullptr)
			return;

		auto stackTrace = std::string("Stack trace:\n");
		for (int i = 0; i < frameCount; i++)
			stackTrace += std::string(symbols[i]) + "\n";

		free(symbols);
		TENLog(stackTrace, LogLevel::Error);
	}

	static void HandleSignal(int signalNumber)
	{
		const char* signalName = "Unknown signal";

		switch (signalNumber)
		{
		case SIGSEGV: signalName = "Segmentation fault (SIGSEGV)"; break;
		case SIGABRT: signalName = "Abort (SIGABRT)"; break;
		case SIGFPE:  signalName = "Floating-point exception (SIGFPE)"; break;
		case SIGBUS:  signalName = "Bus error (SIGBUS)"; break;
		case SIGILL:  signalName = "Illegal instruction (SIGILL)"; break;
		}

		TENLog("Unhandled signal: " + std::string(signalName) + ".", LogLevel::Error);

		// Print stack trace if engine is in debug mode.
		if (DebugMode)
			LogStackTrace();

		// Re-raise with the default handler to produce a core dump.
		std::signal(signalNumber, SIG_DFL);
		std::raise(signalNumber);
	}

	void InstallSignalHandlers()
	{
		struct sigaction action = {};
		action.sa_handler = HandleSignal;
		sigemptyset(&action.sa_mask);
		action.sa_flags = SA_RESETHAND;

		for (int signalNumber : { SIGSEGV, SIGABRT, SIGFPE, SIGBUS, SIGILL })
			sigaction(signalNumber, &action, nullptr);
	}
#endif

	bool WriteTitleLevel(const std::string& levelPath, const void* data, unsigned int size)
	{
		try
		{
			auto dir = std::filesystem::path(levelPath).parent_path();
			if (!dir.empty())
				std::filesystem::create_directories(dir);

			auto file = std::ofstream(std::filesystem::path(levelPath), std::ios::binary);
			if (!file)
				throw std::ios_base::failure("Failed to create title level file.");

			file.write((const char*)data, size);
			if (!file)
				throw std::ios_base::failure("Failed to write to title level file.");
		}
		catch (const std::exception& ex)
		{
			TENLog("Error while generating title level file: " + std::string(ex.what()), LogLevel::Error);
			return false;
		}

		return true;
	}
}
