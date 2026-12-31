#pragma once

// Requests a timestamped screenshot in the Screenshots folder of the game directory, which the renderer saves with its
// next frame. Returns the file name, or std::nullopt if the folder cannot be created.
std::optional<std::string> SaveScreenshot();
