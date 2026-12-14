#pragma once

#include "Renderer/RHI/ShaderCompiler.h"

namespace TEN::Renderer::RHI
{
    struct ShaderCacheDesc
    {
        std::filesystem::path              SourceDirectory    = {}; // Folder of the .hlsl sources.
        std::filesystem::path              CacheDirectory     = {}; // Folder of one format, from GetShaderCacheDirectory.
        std::vector<std::filesystem::path> LibraryDirectories = {}; // Folders searched for the compiler libraries.
        ShaderFormat                       Format             = ShaderFormat::None;
        bool                               IsDebug            = false;
    };

    // Variants whose cached code is missing, or was built from other sources, settings or compilers.
    struct ShaderCacheJob
    {
        ShaderCacheDesc                 Desc      = {};
        std::vector<ShaderVariant>      Variants  = {};
        std::vector<unsigned long long> Keys      = {};
        std::atomic<int>                Completed = { 0 };
        std::atomic<int>                Failed    = { 0 };
    };

    // Sources come from the Shaders folder of the game, or of the development checkout in debug builds. The cache is
    // the Shaders/Cache folder of the game when it is writable, otherwise a folder of the user. The compiler libraries
    // are searched next to the executable, in Frameworks inside a macOS bundle, then in the game folder.
    ShaderCacheDesc CreateShaderCacheDesc(const std::string& gameDirectory, ShaderFormat format, bool isDebug);
    std::string     GetShaderBaseName(const std::string& file, const std::string& entryPoint, const std::string& permutation);

    bool FindStaleShaders(ShaderCacheJob& job);
    bool CompileStaleShaders(ShaderCacheJob& job, int threadCount);
    bool ReadCachedShader(const std::filesystem::path& cacheDirectory, const std::string& baseName, ShaderDesc& desc,
                          std::vector<unsigned char>& code);

    bool CompileAllShaderFormats(const std::string& gameDirectory, bool isDebug);
}
