#include "framework.h"
#include "Renderer/RHI/ShaderCompiler.h"

#ifdef SDL_PLATFORM_WIN32
#include <windows.h>
#include <d3dcompiler.h>
#endif

// Outside Windows, the WinAdapter.h of DXC declares BOOL as bool, while bass.h of the precompiled header declares it as
// int; DXC gets its own name for it.
#ifndef SDL_PLATFORM_WIN32
#define BOOL DXC_BOOL
#endif
#include <dxc/dxcapi.h>
#ifndef SDL_PLATFORM_WIN32
#undef BOOL
#endif

#include <spirv-cross/spirv_glsl.hpp>
#include <spirv-cross/spirv_msl.hpp>

// Shaders are written in HLSL and compiled at run time with the libraries shipped next to the executable: DXC
// (dxcompiler, plus dxil.dll on Windows to sign DXIL) for SPIR-V and DXIL, the d3dcompiler_47.dll of Windows for DXBC,
// and SPIRV-Cross, built into the engine, to translate SPIR-V into GLSL for OpenGL and MSL for Metal.

namespace TEN::Renderer::RHI
{
    constexpr auto SPIRV_CROSS_VERSION = "vulkan-sdk-1.4.363.0";

#if defined(SDL_PLATFORM_WIN32)
    constexpr auto DXC_LIBRARY_NAME  = "dxcompiler.dll";
    constexpr auto DXIL_LIBRARY_NAME = "dxil.dll";
#elif defined(SDL_PLATFORM_APPLE)
    constexpr auto DXC_LIBRARY_NAME  = "libdxcompiler.dylib";
    constexpr auto DXIL_LIBRARY_NAME = "";
#else
    constexpr auto DXC_LIBRARY_NAME  = "libdxcompiler.so";
    constexpr auto DXIL_LIBRARY_NAME = "";
#endif

#ifdef SDL_PLATFORM_WIN32
    using D3DCompileFromFileFunction = HRESULT(WINAPI*)(LPCWSTR fileName, const D3D_SHADER_MACRO* defines, ID3DInclude* include,
                                                         LPCSTR entryPoint, LPCSTR target, UINT flags, UINT effectFlags,
                                                         ID3DBlob** code, ID3DBlob** errors);
#endif

    struct CompilerLibraries
    {
        std::mutex            Mutex                = {};
        bool                  IsDxcSearched        = false;
        bool                  IsDxilAvailable      = false;
        DxcCreateInstanceProc DxcCreateInstance    = nullptr;
        bool                  IsD3DCompilerSearched = false;
#ifdef SDL_PLATFORM_WIN32
        D3DCompileFromFileFunction D3DCompileFromFile = nullptr;
#endif
    };

    static auto Libraries = CompilerLibraries{};

    // Releases a COM-style DXC or D3D object at the end of the scope.
    template <typename T>
    struct ComReference
    {
        T* Pointer = nullptr;

        ~ComReference()
        {
            if (Pointer != nullptr)
                Pointer->Release();
        }

        T** GetAddress()
        {
            return &Pointer;
        }

        T* operator ->() const
        {
            return Pointer;
        }
    };

    static std::string ToUtf8(const std::filesystem::path& path)
    {
        auto text = path.u8string();
        return std::string(text.begin(), text.end());
    }

    static std::wstring ToWide(const std::string& text)
    {
        return std::wstring(text.begin(), text.end());
    }

    static std::vector<std::string> SplitDefines(const std::string& permutation)
    {
        auto defines = std::vector<std::string>{};
        auto stream = std::stringstream(permutation);
        auto define = std::string();
        while (std::getline(stream, define, '.'))
        {
            if (!define.empty())
                defines.push_back(define);
        }

        return defines;
    }

    static std::vector<std::string> SplitList(const std::string& list)
    {
        auto items = std::vector<std::string>{};
        auto stream = std::stringstream(list);
        auto item = std::string();
        while (std::getline(stream, item, ','))
        {
            if (!item.empty())
                items.push_back(item);
        }

        return items;
    }

    static std::string JoinNames(const std::vector<std::string>& names, char separator)
    {
        auto result = std::string();
        for (const auto& name : names)
            result += (result.empty() ? "" : std::string(1, separator)) + name;

        return result;
    }

    // ==================
    // TEN_SHADER parsing
    // ==================

    static ShaderStage ParseStage(const std::string& stage)
    {
        if (stage == "Pixel")
            return ShaderStage::Pixel;

        if (stage == "Compute")
            return ShaderStage::Compute;

        return ShaderStage::Vertex;
    }

    // Reads "// TEN_SHADER: <Stage> <Entry> key=value ..." into a variant without permutation and its settings.
    static bool ParseShaderLine(const std::string& line, ShaderVariant& variant, std::unordered_map<std::string, std::string>& settings)
    {
        auto stream = std::stringstream(line);
        auto token = std::string();
        if (!(stream >> token) || token != "//")
            return false;

        if (!(stream >> token) || token != "TEN_SHADER:")
            return false;

        auto stage = std::string();
        if (!(stream >> stage >> variant.EntryPoint))
            return false;

        variant.Desc.Stage = ParseStage(stage);
        variant.Desc.EntryPoint = variant.EntryPoint;
        while (stream >> token)
        {
            auto separator = token.find('=');
            if (separator != std::string::npos)
                settings[token.substr(0, separator)] = token.substr(separator + 1);
        }

        return true;
    }

    static int GetSettingInt(const std::unordered_map<std::string, std::string>& settings, const char* key)
    {
        auto it = settings.find(key);
        return (it != settings.end()) ? std::atoi(it->second.c_str()) : 0;
    }

    static void ApplySettings(const std::unordered_map<std::string, std::string>& settings, ShaderVariant& variant)
    {
        variant.Desc.NumSamplers = GetSettingInt(settings, "samplers");
        variant.Desc.NumStorageTextures = GetSettingInt(settings, "storage_textures");
        variant.Desc.NumStorageBuffers = GetSettingInt(settings, "storage_buffers");
        variant.Desc.NumUniformBuffers = GetSettingInt(settings, "uniform_buffers");
        variant.Desc.NumRWStorageTextures = GetSettingInt(settings, "rw_storage_textures");
        variant.Desc.NumRWStorageBuffers = GetSettingInt(settings, "rw_storage_buffers");

        auto threads = settings.find("threads");
        if (threads != settings.end())
            sscanf(threads->second.c_str(), "%d,%d,%d", &variant.Desc.ThreadCountX, &variant.Desc.ThreadCountY, &variant.Desc.ThreadCountZ);

        auto hlsl = settings.find("hlsl");
        if (hlsl != settings.end())
            variant.HlslVersion = hlsl->second;
    }

    // Base variant, one per permutation, then one per non-empty subset of the options (bit mask).
    static std::vector<std::string> GetPermutations(const std::unordered_map<std::string, std::string>& settings)
    {
        auto permutations = std::vector<std::string>{ std::string() };

        auto declared = settings.find("permutations");
        if (declared != settings.end())
        {
            for (const auto& permutation : SplitList(declared->second))
                permutations.push_back(permutation);
        }

        auto declaredOptions = settings.find("options");
        auto options = (declaredOptions != settings.end()) ? SplitList(declaredOptions->second) : std::vector<std::string>{};
        for (int mask = 1; mask < (1 << (int)options.size()); mask++)
        {
            auto chosen = std::vector<std::string>{};
            for (int i = 0; i < (int)options.size(); i++)
            {
                if (mask & (1 << i))
                    chosen.push_back(options[i]);
            }

            permutations.push_back(JoinNames(chosen, '.'));
        }

        return permutations;
    }

    std::vector<ShaderVariant> ParseShaderVariants(const std::filesystem::path& sourceDirectory)
    {
        auto files = std::vector<std::filesystem::path>{};
        auto error = std::error_code();
        for (const auto& entry : std::filesystem::directory_iterator(sourceDirectory, error))
        {
            if (entry.is_regular_file() && entry.path().extension() == ".hlsl")
                files.push_back(entry.path());
        }

        std::sort(files.begin(), files.end());

        auto variants = std::vector<ShaderVariant>{};
        for (const auto& path : files)
        {
            auto file = std::ifstream(path);
            auto line = std::string();
            while (std::getline(file, line))
            {
                auto variant = ShaderVariant{};
                auto settings = std::unordered_map<std::string, std::string>{};
                if (!ParseShaderLine(line, variant, settings))
                    continue;

                variant.File = path.stem().string();
                ApplySettings(settings, variant);
                for (const auto& permutation : GetPermutations(settings))
                {
                    variant.Permutation = permutation;
                    variants.push_back(variant);
                }
            }
        }

        return variants;
    }

    // ================
    // Library loading
    // ================

    static std::filesystem::path FindLibrary(const char* name, const std::vector<std::filesystem::path>& directories)
    {
        auto error = std::error_code();
        for (const auto& directory : directories)
        {
            auto path = directory / name;
            if (std::filesystem::exists(path, error))
                return path;
        }

        return {};
    }

    // DXC loads dxil.dll by name when it signs DXIL; loading it first from the same folder makes that call find it.
    static void LoadDxc(const std::vector<std::filesystem::path>& directories)
    {
        Libraries.IsDxcSearched = true;

        auto path = FindLibrary(DXC_LIBRARY_NAME, directories);
        if (path.empty())
        {
            TENLog(fmt::format("Shader compiler: {} not found.", DXC_LIBRARY_NAME), LogLevel::Warning);
            return;
        }

        if (DXIL_LIBRARY_NAME[0] != '\0')
        {
            auto dxilPath = path.parent_path() / DXIL_LIBRARY_NAME;
            Libraries.IsDxilAvailable = (SDL_LoadObject(ToUtf8(dxilPath).c_str()) != nullptr);
        }

        auto* library = SDL_LoadObject(ToUtf8(path).c_str());
        if (library == nullptr)
        {
            TENLog(fmt::format("Shader compiler: {} could not be loaded: {}", ToUtf8(path), SDL_GetError()), LogLevel::Warning);
            return;
        }

        Libraries.DxcCreateInstance = (DxcCreateInstanceProc)SDL_LoadFunction(library, "DxcCreateInstance");
    }

    static void LoadD3DCompiler()
    {
        Libraries.IsD3DCompilerSearched = true;

#ifdef SDL_PLATFORM_WIN32
        auto* library = SDL_LoadObject("d3dcompiler_47.dll");
        if (library == nullptr)
        {
            TENLog("Shader compiler: d3dcompiler_47.dll could not be loaded.", LogLevel::Warning);
            return;
        }

        Libraries.D3DCompileFromFile = (D3DCompileFromFileFunction)SDL_LoadFunction(library, "D3DCompileFromFile");
#endif
    }

    bool LoadShaderCompiler(ShaderFormat format, const std::vector<std::filesystem::path>& libraryDirectories)
    {
        auto lock = std::lock_guard<std::mutex>(Libraries.Mutex);

        if (format == ShaderFormat::Dxbc)
        {
            if (!Libraries.IsD3DCompilerSearched)
                LoadD3DCompiler();

#ifdef SDL_PLATFORM_WIN32
            return (Libraries.D3DCompileFromFile != nullptr);
#else
            return false;
#endif
        }

        if (!Libraries.IsDxcSearched)
            LoadDxc(libraryDirectories);

        if (Libraries.DxcCreateInstance == nullptr)
            return false;

        return (format != ShaderFormat::Dxil || Libraries.IsDxilAvailable);
    }

    // The library size tells DXC versions apart without loading the library on runs that find every shader cached.
    std::string GetShaderCompilerIdentity(ShaderFormat format, const std::vector<std::filesystem::path>& libraryDirectories)
    {
        if (format == ShaderFormat::Dxbc)
            return "d3dcompiler_47";

        auto error = std::error_code();
        auto path = FindLibrary(DXC_LIBRARY_NAME, libraryDirectories);
        auto identity = path.empty() ? std::string("dxc-missing") : fmt::format("dxc-{}", std::filesystem::file_size(path, error));
        if (format == ShaderFormat::Glsl || format == ShaderFormat::Msl)
            identity += std::string("-spirv-cross-") + SPIRV_CROSS_VERSION;

        return identity;
    }

    const char* GetShaderFormatName(ShaderFormat format)
    {
        switch (format)
        {
        case ShaderFormat::Dxbc:
            return "dxbc";

        case ShaderFormat::Spirv:
            return "spirv";

        case ShaderFormat::Dxil:
            return "dxil";

        case ShaderFormat::Glsl:
            return "glsl";

        case ShaderFormat::Msl:
            return "msl";

        default:
            return "none";
        }
    }

    // ===========
    // Compilation
    // ===========

    static const char* GetShaderModel(ShaderStage stage, bool isDxc)
    {
        switch (stage)
        {
        case ShaderStage::Pixel:
            return isDxc ? "ps_6_0" : "ps_5_0";

        case ShaderStage::Compute:
            return isDxc ? "cs_6_0" : "cs_5_0";

        default:
            return isDxc ? "vs_6_0" : "vs_5_0";
        }
    }

    static std::filesystem::path GetSourcePath(const std::filesystem::path& sourceDirectory, const ShaderVariant& variant)
    {
        return sourceDirectory / (variant.File + ".hlsl");
    }

    static void CopyBlob(const void* data, size_t size, std::vector<unsigned char>& code)
    {
        code.resize((int)size);
        if (size != 0)
            memcpy(code.data(), data, size);
    }

    // -Zpr packs matrices row-major in every format. -fvk-use-dx-layout applies the Direct3D packing rules to SPIR-V
    // buffers, so one C++ layout fits every backend. TEN_DXIL selects the Direct3D 12 register spaces in ShaderInterop.hlsli.
    static std::vector<std::wstring> GetDxcArguments(const std::filesystem::path& sourcePath, const ShaderVariant& variant, bool isSpirv, bool isDebug)
    {
        auto arguments = std::vector<std::wstring>
        {
            sourcePath.wstring(),
            L"-T", ToWide(GetShaderModel(variant.Desc.Stage, true)),
            L"-E", ToWide(variant.EntryPoint),
            L"-I", sourcePath.parent_path().wstring(),
            L"-Zpr"
        };

        if (isSpirv)
        {
            arguments.insert(arguments.end(), { L"-spirv", L"-fvk-use-dx-layout", L"-fspv-target-env=vulkan1.0" });
        }
        else
        {
            arguments.insert(arguments.end(), { L"-D", L"TEN_DXIL=1" });
        }

        for (const auto& define : SplitDefines(variant.Permutation))
            arguments.insert(arguments.end(), { L"-D", ToWide(define + "=1") });

        if (!variant.HlslVersion.empty())
            arguments.insert(arguments.end(), { L"-HV", ToWide(variant.HlslVersion) });

        if (isDebug)
        {
            arguments.insert(arguments.end(), { L"-Zi", L"-Od" });
            if (!isSpirv)
                arguments.push_back(L"-Qembed_debug");
        }
        else
        {
            arguments.push_back(L"-O3");
        }

        return arguments;
    }

    static bool CompileWithDxc(const std::filesystem::path& sourcePath, const ShaderVariant& variant, bool isSpirv, bool isDebug,
                               std::vector<unsigned char>& code, std::string& messages)
    {
        auto utils = ComReference<IDxcUtils>{};
        auto compiler = ComReference<IDxcCompiler3>{};
        if (FAILED(Libraries.DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(utils.GetAddress()))) ||
            FAILED(Libraries.DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(compiler.GetAddress()))))
        {
            messages = "DXC instances could not be created.";
            return false;
        }

        auto source = ComReference<IDxcBlobEncoding>{};
        auto includeHandler = ComReference<IDxcIncludeHandler>{};
        if (FAILED(utils->LoadFile(sourcePath.wstring().c_str(), nullptr, source.GetAddress())) ||
            FAILED(utils->CreateDefaultIncludeHandler(includeHandler.GetAddress())))
        {
            messages = "Source not readable: " + ToUtf8(sourcePath);
            return false;
        }

        auto arguments = GetDxcArguments(sourcePath, variant, isSpirv, isDebug);
        auto argumentPointers = std::vector<LPCWSTR>{};
        for (const auto& argument : arguments)
            argumentPointers.push_back(argument.c_str());

        auto buffer = DxcBuffer{ source->GetBufferPointer(), source->GetBufferSize(), DXC_CP_ACP };
        auto result = ComReference<IDxcResult>{};
        if (FAILED(compiler->Compile(&buffer, argumentPointers.data(), (UINT32)argumentPointers.size(), includeHandler.Pointer,
                                     IID_PPV_ARGS(result.GetAddress()))))
        {
            messages = "DXC could not run.";
            return false;
        }

        auto errors = ComReference<IDxcBlobUtf8>{};
        result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(errors.GetAddress()), nullptr);
        if (errors.Pointer != nullptr && errors->GetStringLength() != 0)
            messages = errors->GetStringPointer();

        auto status = HRESULT(0);
        result->GetStatus(&status);
        if (FAILED(status))
            return false;

        auto object = ComReference<IDxcBlob>{};
        if (FAILED(result->GetOutput(DXC_OUT_OBJECT, IID_PPV_ARGS(object.GetAddress()), nullptr)) || object.Pointer == nullptr)
            return false;

        CopyBlob(object->GetBufferPointer(), object->GetBufferSize(), code);
        return true;
    }

#ifdef SDL_PLATFORM_WIN32
    static bool CompileWithD3DCompiler(const std::filesystem::path& sourcePath, const ShaderVariant& variant, bool isDebug,
                                       std::vector<unsigned char>& code, std::string& messages)
    {
        auto defines = SplitDefines(variant.Permutation);
        auto macros = std::vector<D3D_SHADER_MACRO>{};
        for (const auto& define : defines)
            macros.push_back({ define.c_str(), "1" });

        macros.push_back({ nullptr, nullptr });

        unsigned int flags = D3DCOMPILE_PACK_MATRIX_ROW_MAJOR;
        flags |= isDebug ? (D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION) : D3DCOMPILE_OPTIMIZATION_LEVEL3;

        auto blob = ComReference<ID3DBlob>{};
        auto errors = ComReference<ID3DBlob>{};
        auto result = Libraries.D3DCompileFromFile(sourcePath.wstring().c_str(), macros.data(), D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                                   variant.EntryPoint.c_str(), GetShaderModel(variant.Desc.Stage, false), flags, 0,
                                                   blob.GetAddress(), errors.GetAddress());
        if (errors.Pointer != nullptr)
            messages = std::string((const char*)errors->GetBufferPointer(), errors->GetBufferSize());

        if (FAILED(result) || blob.Pointer == nullptr)
            return false;

        CopyBlob(blob->GetBufferPointer(), blob->GetBufferSize(), code);
        return true;
    }
#endif

    // ======================
    // SPIR-V post-processing
    // ======================

    static std::vector<uint32_t> ToWords(const std::vector<unsigned char>& code)
    {
        auto words = std::vector<uint32_t>(code.size() / sizeof(uint32_t));
        memcpy(words.data(), code.data(), words.size() * sizeof(uint32_t));
        return words;
    }

    // DXC compiles the min, max and clamp of HLSL to the NaN-ignoring NMin, NMax and NClamp of GLSL.std.450, which
    // SPIRV-Cross writes as isnan tests around each call. Direct3D hardware ignores NaN operands anyway, so the copy
    // given to SPIRV-Cross uses FMin, FMax and FClamp instead.
    static void ReplaceNanMinMax(std::vector<uint32_t>& words)
    {
        constexpr unsigned int OP_EXT_INST_IMPORT = 11;
        constexpr unsigned int OP_EXT_INST        = 12;

        unsigned int glslSet = UINT_MAX;
        for (int index = 5; index < (int)words.size();)
        {
            unsigned int count = words[index] >> 16;
            unsigned int opcode = words[index] & 0xFFFF;
            if (count == 0)
                break;

            if (opcode == OP_EXT_INST_IMPORT && strcmp((const char*)&words[index + 2], "GLSL.std.450") == 0)
            {
                glslSet = words[index + 1];
            }
            else if (opcode == OP_EXT_INST && words[index + 3] == glslSet)
            {
                auto& instruction = words[index + 4];
                if (instruction == GLSLstd450NMin)
                    instruction = GLSLstd450FMin;
                else if (instruction == GLSLstd450NMax)
                    instruction = GLSLstd450FMax;
                else if (instruction == GLSLstd450NClamp)
                    instruction = GLSLstd450FClamp;
            }

            index += count;
        }
    }

    // Moves a binding of the copy given to SPIRV-Cross to the Metal index SDL GPU expects for it.
    static unsigned int GetMslBinding(const ShaderDesc& desc, unsigned int set, unsigned int binding)
    {
        int textureCount = desc.NumSamplers + desc.NumStorageTextures;
        bool isCompute = (desc.Stage == ShaderStage::Compute);
        bool isResourceSet = isCompute ? (set == 0) : (set == 0 || set == 2);

        if (isResourceSet && (int)binding >= textureCount)
            return desc.NumUniformBuffers + (binding - textureCount);

        if (isCompute && set == 1)
        {
            if ((int)binding < desc.NumRWStorageTextures)
                return textureCount + binding;

            return desc.NumUniformBuffers + desc.NumStorageBuffers + (binding - desc.NumRWStorageTextures);
        }

        return binding;
    }

    // SDL GPU on Metal expects [[texture]] and [[sampler]] indices of sampled textures followed by storage textures, and
    // [[buffer]] indices of uniform buffers followed by storage buffers (read-only, then read-write for compute). The copy
    // given to SPIRV-Cross gets these indices as binding decorations, which decoration binding then uses directly.
    // Graphics stages keep resources in one set and uniforms in another; compute uses set 0 for read-only resources,
    // set 1 for read-write resources and set 2 for uniforms (see ShaderInterop.hlsli).
    static void RemapMslBindings(std::vector<uint32_t>& words, const ShaderDesc& desc)
    {
        constexpr unsigned int OP_DECORATE          = 71;
        constexpr unsigned int DECORATION_BINDING   = 33;
        constexpr unsigned int DECORATION_DESC_SET  = 34;

        auto sets = std::unordered_map<unsigned int, unsigned int>{};
        auto bindingWords = std::unordered_map<unsigned int, int>{};
        for (int index = 5; index < (int)words.size();)
        {
            unsigned int count = words[index] >> 16;
            unsigned int opcode = words[index] & 0xFFFF;
            if (count == 0)
                break;

            if (opcode == OP_DECORATE && count >= 4)
            {
                if (words[index + 2] == DECORATION_DESC_SET)
                    sets[words[index + 1]] = words[index + 3];
                else if (words[index + 2] == DECORATION_BINDING)
                    bindingWords[words[index + 1]] = index + 3;
            }

            index += count;
        }

        for (const auto& [id, wordIndex] : bindingWords)
        {
            auto set = sets.find(id);
            words[wordIndex] = GetMslBinding(desc, (set != sets.end()) ? set->second : 0, words[wordIndex]);
        }
    }

    static void CopyText(const std::string& text, std::vector<unsigned char>& code)
    {
        code.assign(text.begin(), text.end());
    }

    // Separate shader objects keep the bindings of each stage apart; the OpenGL backend offsets them per stage. Combined
    // image samplers get the names the SPIRV-Cross command line gives them.
    static void ConvertToGlsl(std::vector<uint32_t> words, std::vector<unsigned char>& code)
    {
        ReplaceNanMinMax(words);

        auto compiler = spirv_cross::CompilerGLSL(std::move(words));
        auto options = compiler.get_common_options();
        options.version = 450;
        options.es = false;
        options.separate_shader_objects = true;
        compiler.set_common_options(options);

        auto sampler = compiler.build_dummy_sampler_for_combined_images();
        if (sampler != 0)
        {
            compiler.set_decoration(sampler, spv::DecorationDescriptorSet, 0);
            compiler.set_decoration(sampler, spv::DecorationBinding, 0);
        }

        compiler.build_combined_image_samplers();
        for (const auto& remap : compiler.get_combined_image_samplers())
        {
            compiler.set_name(remap.combined_id, "SPIRV_Cross_Combined" + compiler.get_name(remap.image_id) +
                                                 compiler.get_name(remap.sampler_id));
        }

        CopyText(compiler.compile(), code);
    }

    // MSL 2.1 is the version SDL GPU requires on macOS.
    static void ConvertToMsl(std::vector<uint32_t> words, const ShaderDesc& desc, std::vector<unsigned char>& code)
    {
        RemapMslBindings(words, desc);

        auto compiler = spirv_cross::CompilerMSL(std::move(words));
        auto options = compiler.get_msl_options();
        options.msl_version = spirv_cross::CompilerMSL::Options::make_msl_version(2, 1);
        options.enable_decoration_binding = true;
        options.ios_support_base_vertex_instance = true;
        compiler.set_msl_options(options);

        CopyText(compiler.compile(), code);
    }

    bool CompileShaderVariant(const std::filesystem::path& sourceDirectory, const ShaderVariant& variant, ShaderFormat format,
                              bool isDebug, std::vector<unsigned char>& code, std::string& messages)
    {
        auto sourcePath = GetSourcePath(sourceDirectory, variant);
        if (format == ShaderFormat::Dxbc)
        {
#ifdef SDL_PLATFORM_WIN32
            return CompileWithD3DCompiler(sourcePath, variant, isDebug, code, messages);
#else
            return false;
#endif
        }

        if (Libraries.DxcCreateInstance == nullptr)
        {
            messages = "DXC is not loaded.";
            return false;
        }

        if (format == ShaderFormat::Dxil)
            return CompileWithDxc(sourcePath, variant, false, isDebug, code, messages);

        if (!CompileWithDxc(sourcePath, variant, true, isDebug, code, messages))
            return false;

        if (format == ShaderFormat::Spirv)
            return true;

        try
        {
            if (format == ShaderFormat::Glsl)
                ConvertToGlsl(ToWords(code), code);
            else
                ConvertToMsl(ToWords(code), variant.Desc, code);
        }
        catch (const std::exception& exception)
        {
            messages = std::string("SPIRV-Cross: ") + exception.what();
            return false;
        }

        return true;
    }
}
