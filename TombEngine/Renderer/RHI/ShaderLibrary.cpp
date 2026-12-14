#include "framework.h"
#include "Renderer/RHI/ShaderLibrary.h"

#include "Renderer/RHI/ShaderCache.h"

namespace TEN::Renderer::RHI
{
    std::unique_ptr<IShader> LoadShader(IDevice& device, const std::filesystem::path& cacheDirectory, const std::string& name, const std::string& entryPoint,
                                        const std::string& permutation)
    {
        auto baseName = GetShaderBaseName(name, entryPoint, permutation);

        auto desc = ShaderDesc{};
        auto code = std::vector<unsigned char>{};
        if (!ReadCachedShader(cacheDirectory, baseName, desc, code))
        {
            TENLog("Compiled shader not found in the shader cache: " + baseName, LogLevel::Error);
            return nullptr;
        }

        desc.Code = code.data();
        desc.CodeSize = (int)code.size();
        desc.EntryPoint = entryPoint;
        desc.Name = baseName;

        // The code vector goes out of scope on return; CreateShader copies the bytecode where it needs it.
        return device.CreateShader(desc);
    }
}
