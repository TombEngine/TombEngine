#include "framework.h"
#include "Specific/Screenshot.h"

#include "Renderer/Renderer.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"

using TEN::Renderer::g_Renderer;

std::optional<std::string> SaveScreenshot()
{
	char fileName[64];
	auto rawTime = time(nullptr);
	strftime(fileName, sizeof(fileName), "TEN-%Y-%m-%d_%H-%M-%S.png", localtime(&rawTime));

	auto dirPath = g_GameFlow->GetGameDir() + "Screenshots";
	try
	{
		if (!std::filesystem::is_directory(dirPath))
			std::filesystem::create_directory(dirPath);
	}
	catch (const std::filesystem::filesystem_error& ex)
	{
		TENLog(fmt::format("Failed to create screenshot folder '{}': {}", dirPath, ex.what()), LogLevel::Warning);
		return std::nullopt;
	}

	auto path = dirPath + "/" + fileName;
	g_Renderer.RequestScreenshot(path);
	TENLog(fmt::format("Saving screenshot to '{}'.", path), LogLevel::Info);
	return std::string(fileName);
}
