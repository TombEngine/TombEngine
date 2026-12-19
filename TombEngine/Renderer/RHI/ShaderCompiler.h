#pragma once

#include "Renderer/RHI/RHITypes.h"

namespace TEN::Renderer::RHI
{
    // One variant of an entry point declared by a TEN_SHADER line of a shader source:
    //   // TEN_SHADER: <Vertex|Pixel|Compute> <Entry> samplers=N storage_textures=N storage_buffers=N uniform_buffers=N
    //      [rw_storage_textures=N rw_storage_buffers=N threads=X,Y,Z permutations=DEFINE,... options=DEFINE,... hlsl=YEAR]
    // Each permutation adds a variant compiled with DEFINE=1. Options add a variant for every combination of them,
    // named with the chosen defines joined by dots in the declared order. hlsl=YEAR sets the HLSL version of DXC.
    struct ShaderVariant
    {
        std::string File        = {}; // Source name without extension, such as Rooms.
        std::string EntryPoint  = {};
        std::string Permutation = {}; // Defines joined by dots; empty for the base variant.
        std::string HlslVersion = {}; // Empty for the default version of DXC.
        ShaderDesc  Desc        = {}; // Stage, resource counts and thread group size, without code.
    };

    std::vector<ShaderVariant> ParseShaderVariants(const std::filesystem::path& sourceDirectory);

    // Loads the compiler libraries of the format from the given directories, once. Returns false when they are missing.
    bool        LoadShaderCompiler(ShaderFormat format, const std::vector<std::filesystem::path>& libraryDirectories);
    std::string GetShaderCompilerIdentity(ShaderFormat format, const std::vector<std::filesystem::path>& libraryDirectories);
    const char* GetShaderFormatName(ShaderFormat format);

    // Compiles a variant to the code the device of the format expects: DXBC, SPIR-V or DXIL bytecode, or GLSL or MSL
    // text. Compiler errors are returned in messages. Thread safe after LoadShaderCompiler succeeded.
    bool CompileShaderVariant(const std::filesystem::path& sourceDirectory, const ShaderVariant& variant, ShaderFormat format,
                              bool isDebug, std::vector<unsigned char>& code, std::string& messages);
}
