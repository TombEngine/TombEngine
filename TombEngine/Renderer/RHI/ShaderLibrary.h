#pragma once

#include "Renderer/RHI/RHIDevice.h"

namespace TEN::Renderer::RHI
{
    // Loads a shader from the cache folder of the device format, filled by the shader cache (ShaderCache.h). The
    // stage, resource counts and thread group size are stored with the code.
    std::unique_ptr<IShader> LoadShader(IDevice& device, const std::filesystem::path& cacheDirectory, const std::string& name, const std::string& entryPoint,
                                        const std::string& permutation = {});
}
