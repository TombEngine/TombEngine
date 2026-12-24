#include "framework.h"
#include "Renderer/RHI/ShaderCache.h"

// Compiled shaders are cached in one file per variant, named <File>.<Entry>[.<Permutation>].bin, in a folder per format
// and build type. Each file starts with the key of the sources, settings and compiler it was built from, followed by
// the stage, resource counts and code, so a changed source or compiler recompiles exactly the variants it affects.

namespace TEN::Renderer::RHI
{
    constexpr auto CACHE_MAGIC   = 0x534E4554u; // "TENS".
    constexpr auto CACHE_VERSION = 1u;

    struct CacheHeader
    {
        unsigned int       Magic                = 0;
        unsigned int       Version              = 0;
        unsigned long long Key                  = 0;
        int                Stage                = 0;
        int                NumSamplers          = 0;
        int                NumStorageTextures   = 0;
        int                NumStorageBuffers    = 0;
        int                NumUniformBuffers    = 0;
        int                NumRWStorageTextures = 0;
        int                NumRWStorageBuffers  = 0;
        int                ThreadCountX         = 1;
        int                ThreadCountY         = 1;
        int                ThreadCountZ         = 1;
        int                CodeSize             = 0;
    };

    // FNV-1a, 64 bit.
    static unsigned long long HashBytes(unsigned long long hash, const void* data, size_t size)
    {
        constexpr auto FNV_PRIME = 1099511628211ull;

        const auto* bytes = (const unsigned char*)data;
        for (size_t i = 0; i < size; i++)
            hash = (hash ^ bytes[i]) * FNV_PRIME;

        return hash;
    }

    static unsigned long long HashText(unsigned long long hash, const std::string& text)
    {
        // The terminator separates consecutive strings.
        return HashBytes(hash, text.c_str(), text.size() + 1);
    }

    static bool ReadTextFile(const std::filesystem::path& path, std::string& text)
    {
        auto file = std::ifstream(path, std::ios::binary);
        if (!file.is_open())
            return false;

        text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        return true;
    }

    // Hash of a source and of every file it includes, followed recursively in include order.
    static unsigned long long HashSourceTree(const std::filesystem::path& path, unsigned long long hash, std::unordered_set<std::string>& visited)
    {
        auto key = path.lexically_normal().generic_string();
        if (!visited.insert(key).second)
            return hash;

        auto text = std::string();
        if (!ReadTextFile(path, text))
            return HashText(hash, "missing:" + key);

        hash = HashText(hash, text);

        auto stream = std::stringstream(text);
        auto line = std::string();
        while (std::getline(stream, line))
        {
            auto directive = line.find("#include");
            auto start = line.find('"', directive);
            auto end = (start != std::string::npos) ? line.find('"', start + 1) : std::string::npos;
            if (directive == std::string::npos || end == std::string::npos ||
                line.find_first_not_of(" \t") != directive)
            {
                continue;
            }

            hash = HashSourceTree(path.parent_path() / line.substr(start + 1, end - start - 1), hash, visited);
        }

        return hash;
    }

    static unsigned long long GetVariantKey(const ShaderCacheJob& job, const ShaderVariant& variant, unsigned long long sourceHash)
    {
        constexpr auto FNV_OFFSET = 14695981039346656037ull;

        auto hash = HashBytes(FNV_OFFSET, &CACHE_VERSION, sizeof(CACHE_VERSION));
        hash = HashBytes(hash, &sourceHash, sizeof(sourceHash));
        hash = HashText(hash, GetShaderCompilerIdentity(job.Desc.Format, job.Desc.LibraryDirectories));
        hash = HashText(hash, GetShaderFormatName(job.Desc.Format));
        hash = HashText(hash, job.Desc.IsDebug ? "debug" : "release");
        hash = HashText(hash, GetShaderBaseName(variant.File, variant.EntryPoint, variant.Permutation));
        return HashText(hash, variant.HlslVersion);
    }

    static std::filesystem::path GetCachePath(const std::filesystem::path& cacheDirectory, const std::string& baseName)
    {
        return cacheDirectory / (baseName + ".bin");
    }

    static bool ReadHeader(std::ifstream& file, CacheHeader& header)
    {
        file.read((char*)&header, sizeof(header));
        return file.good() && header.Magic == CACHE_MAGIC && header.Version == CACHE_VERSION && header.CodeSize > 0;
    }

    static bool IsCached(const std::filesystem::path& path, unsigned long long key)
    {
        auto file = std::ifstream(path, std::ios::binary);
        auto header = CacheHeader{};
        return file.is_open() && ReadHeader(file, header) && header.Key == key;
    }

    // Written to a temporary file first, so an interrupted run never leaves a truncated variant behind.
    static bool WriteCachedShader(const std::filesystem::path& path, unsigned long long key, const ShaderDesc& desc, const std::vector<unsigned char>& code)
    {
        auto header = CacheHeader{};
        header.Magic = CACHE_MAGIC;
        header.Version = CACHE_VERSION;
        header.Key = key;
        header.Stage = (int)desc.Stage;
        header.NumSamplers = desc.NumSamplers;
        header.NumStorageTextures = desc.NumStorageTextures;
        header.NumStorageBuffers = desc.NumStorageBuffers;
        header.NumUniformBuffers = desc.NumUniformBuffers;
        header.NumRWStorageTextures = desc.NumRWStorageTextures;
        header.NumRWStorageBuffers = desc.NumRWStorageBuffers;
        header.ThreadCountX = desc.ThreadCountX;
        header.ThreadCountY = desc.ThreadCountY;
        header.ThreadCountZ = desc.ThreadCountZ;
        header.CodeSize = (int)code.size();

        auto temporaryPath = path;
        temporaryPath += ".tmp";
        {
            auto file = std::ofstream(temporaryPath, std::ios::binary | std::ios::trunc);
            file.write((const char*)&header, sizeof(header));
            file.write((const char*)code.data(), code.size());
            if (!file.good())
                return false;
        }

        auto error = std::error_code();
        std::filesystem::rename(temporaryPath, path, error);
        return !error;
    }

    static bool IsDirectoryWritable(const std::filesystem::path& directory)
    {
        auto error = std::error_code();
        std::filesystem::create_directories(directory, error);

        auto probePath = directory / "write.probe";
        bool isWritable = std::ofstream(probePath, std::ios::trunc).is_open();
        std::filesystem::remove(probePath, error);
        return isWritable;
    }

    static std::filesystem::path FindShaderCacheRoot(const std::filesystem::path& gameDirectory)
    {
        auto gameCache = gameDirectory / "Shaders" / "Cache";
        if (IsDirectoryWritable(gameCache))
            return gameCache;

        auto* preferencePath = SDL_GetPrefPath("TombEngine", "TombEngine");
        if (preferencePath == nullptr)
            return gameCache;

        auto userCache = std::filesystem::u8path(preferencePath) / "ShaderCache";
        SDL_free(preferencePath);
        TENLog("Shader cache: game folder not writable, using " + userCache.string() + ".", LogLevel::Info);
        return userCache;
    }

    // Shader sources of a development checkout, searched from the executable directory upwards.
    static std::filesystem::path FindCheckoutSourceDirectory()
    {
        constexpr auto SEARCH_DEPTH_MAX = 6;

        const char* basePath = SDL_GetBasePath();
        if (basePath == nullptr)
            return {};

        auto error = std::error_code();
        auto directory = std::filesystem::u8path(basePath).parent_path(); // Without the trailing separator.
        for (int i = 0; i < SEARCH_DEPTH_MAX && !directory.empty(); i++)
        {
            auto candidate = directory / "TombEngine" / "Shaders";
            if (std::filesystem::exists(candidate / "ShaderInterop.hlsli", error))
                return candidate;

            directory = directory.parent_path();
        }

        return {};
    }

    static std::vector<std::filesystem::path> GetCompilerLibraryDirectories(const std::filesystem::path& gameDirectory)
    {
        auto directories = std::vector<std::filesystem::path>{};

        const char* basePath = SDL_GetBasePath();
        if (basePath != nullptr)
        {
            auto executableDirectory = std::filesystem::u8path(basePath).parent_path(); // Without the trailing separator.
            directories.push_back(executableDirectory);
            directories.push_back(executableDirectory.parent_path() / "Frameworks");
        }

        directories.push_back(gameDirectory);
        return directories;
    }

    ShaderCacheDesc CreateShaderCacheDesc(const std::string& gameDirectory, ShaderFormat format, bool isDebug)
    {
        auto gamePath = std::filesystem::u8path(gameDirectory);

        auto desc = ShaderCacheDesc{};
        desc.SourceDirectory = isDebug ? FindCheckoutSourceDirectory() : std::filesystem::path();
        if (desc.SourceDirectory.empty())
            desc.SourceDirectory = gamePath / "Shaders";

        desc.CacheDirectory = FindShaderCacheRoot(gamePath) / (std::string(GetShaderFormatName(format)) + (isDebug ? "-debug" : ""));
        desc.LibraryDirectories = GetCompilerLibraryDirectories(gamePath);
        desc.Format = format;
        desc.IsDebug = isDebug;
        return desc;
    }

    std::string GetShaderBaseName(const std::string& file, const std::string& entryPoint, const std::string& permutation)
    {
        return file + "." + entryPoint + (permutation.empty() ? "" : "." + permutation);
    }

    // Fills the job with the variants to compile and their keys. Returns false when no shader source is found.
    bool FindStaleShaders(ShaderCacheJob& job)
    {
        auto variants = ParseShaderVariants(job.Desc.SourceDirectory);
        if (variants.empty())
        {
            TENLog("Shader cache: no shader sources in " + job.Desc.SourceDirectory.string() + ".", LogLevel::Error);
            return false;
        }

        auto sourceHashes = std::unordered_map<std::string, unsigned long long>{};
        for (auto& variant : variants)
        {
            auto sourceHash = sourceHashes.find(variant.File);
            if (sourceHash == sourceHashes.end())
            {
                auto visited = std::unordered_set<std::string>{};
                auto hash = HashSourceTree(job.Desc.SourceDirectory / (variant.File + ".hlsl"), 0, visited);
                sourceHash = sourceHashes.emplace(variant.File, hash).first;
            }

            auto key = GetVariantKey(job, variant, sourceHash->second);
            auto baseName = GetShaderBaseName(variant.File, variant.EntryPoint, variant.Permutation);
            if (IsCached(GetCachePath(job.Desc.CacheDirectory, baseName), key))
                continue;

            job.Variants.push_back(std::move(variant));
            job.Keys.push_back(key);
        }

        return true;
    }

    static void CompileVariant(ShaderCacheJob& job, int index)
    {
        const auto& variant = job.Variants[index];
        auto baseName = GetShaderBaseName(variant.File, variant.EntryPoint, variant.Permutation);

        auto code = std::vector<unsigned char>{};
        auto messages = std::string();
        bool isCompiled = CompileShaderVariant(job.Desc.SourceDirectory, variant, job.Desc.Format, job.Desc.IsDebug, code, messages);
        if (!isCompiled || !WriteCachedShader(GetCachePath(job.Desc.CacheDirectory, baseName), job.Keys[index], variant.Desc, code))
        {
            TENLog(fmt::format("Shader compilation failed for {} ({}):\n{}", baseName, GetShaderFormatName(job.Desc.Format),
                               messages.empty() ? "the cache file could not be written." : messages), LogLevel::Error);
            job.Failed++;
        }

        job.Completed++;
    }

    // Compiles the stale variants on worker threads that take the next variant until none is left.
    bool CompileStaleShaders(ShaderCacheJob& job, int threadCount)
    {
        if (job.Variants.empty())
            return true;

        if (!LoadShaderCompiler(job.Desc.Format, job.Desc.LibraryDirectories))
        {
            TENLog(fmt::format("Shader cache: no compiler for {} shaders.", GetShaderFormatName(job.Desc.Format)), LogLevel::Error);
            job.Failed = (int)job.Variants.size();
            job.Completed = (int)job.Variants.size();
            return false;
        }

        auto error = std::error_code();
        std::filesystem::create_directories(job.Desc.CacheDirectory, error);

        auto next = std::atomic<int>(0);
        auto worker = [&job, &next]()
        {
            for (int index = next++; index < (int)job.Variants.size(); index = next++)
                CompileVariant(job, index);
        };

        auto threads = std::vector<std::thread>{};
        for (int i = 0; i < std::clamp(threadCount, 1, (int)job.Variants.size()); i++)
            threads.emplace_back(worker);

        for (auto& thread : threads)
            thread.join();

        return (job.Failed == 0);
    }

    bool ReadCachedShader(const std::filesystem::path& cacheDirectory, const std::string& baseName, ShaderDesc& desc,
                          std::vector<unsigned char>& code)
    {
        auto file = std::ifstream(GetCachePath(cacheDirectory, baseName), std::ios::binary);
        auto header = CacheHeader{};
        if (!file.is_open() || !ReadHeader(file, header))
            return false;

        code.resize(header.CodeSize);
        file.read((char*)code.data(), header.CodeSize);
        if (!file.good())
            return false;

        desc.Stage = (ShaderStage)header.Stage;
        desc.NumSamplers = header.NumSamplers;
        desc.NumStorageTextures = header.NumStorageTextures;
        desc.NumStorageBuffers = header.NumStorageBuffers;
        desc.NumUniformBuffers = header.NumUniformBuffers;
        desc.NumRWStorageTextures = header.NumRWStorageTextures;
        desc.NumRWStorageBuffers = header.NumRWStorageBuffers;
        desc.ThreadCountX = header.ThreadCountX;
        desc.ThreadCountY = header.ThreadCountY;
        desc.ThreadCountZ = header.ThreadCountZ;
        return true;
    }

    // Validation run of the -compileshaders option: compiles every format a compiler is available for into the cache.
    bool CompileAllShaderFormats(const std::string& gameDirectory, bool isDebug)
    {
        constexpr ShaderFormat FORMATS[] = { ShaderFormat::Dxbc, ShaderFormat::Spirv, ShaderFormat::Dxil, ShaderFormat::Glsl, ShaderFormat::Msl };

        bool isCompiled = true;
        for (auto format : FORMATS)
        {
            auto job = ShaderCacheJob{};
            job.Desc = CreateShaderCacheDesc(gameDirectory, format, isDebug);
            if (!LoadShaderCompiler(format, job.Desc.LibraryDirectories))
            {
                TENLog(fmt::format("Shader cache: no compiler for {}, skipped.", GetShaderFormatName(format)), LogLevel::Warning);
                continue;
            }

            if (!FindStaleShaders(job))
                return false;

            bool isFormatCompiled = CompileStaleShaders(job, std::max(1, (int)std::thread::hardware_concurrency()));
            TENLog(fmt::format("Shader cache: {} {} shaders compiled, {} failed.", (int)job.Variants.size() - job.Failed,
                               GetShaderFormatName(format), (int)job.Failed), isFormatCompiled ? LogLevel::Info : LogLevel::Error);
            isCompiled &= isFormatCompiled;
        }

        return isCompiled;
    }
}
