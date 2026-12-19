# Pre-build step of the Visual Studio project and of CMake: generates the object ID list, the FlatBuffers code and the
# documentation and copies the shader sources, native libraries (shader compilers included) and scripts into the build
# folder. The engine compiles the shaders itself into Shaders/Cache at startup.
# Runs with Windows PowerShell and with PowerShell 7 on Linux and macOS.

param(
    [Parameter(Mandatory = $true)][string]$Configuration,
    [string]$Platform = "x64",
    [string]$BuildDir = "",
    [string]$TargetDir = ""
)

$ErrorActionPreference = "Stop"

. (Join-Path $PSScriptRoot "BuildCommon.ps1")

$rootDir = Get-RootDirectory
$projectDir = Join-Path $rootDir "TombEngine"
if ($BuildDir -eq "")
{
    $BuildDir = Join-Path (Join-Path $rootDir "Build") $Configuration
}

if ($TargetDir -eq "")
{
    $TargetDir = Get-TargetDirectory $BuildDir $Platform
}

# Generated sources.
Invoke-Script $projectDir (Join-Path (Join-Path $rootDir "Documentation") "generate_objectlist.ps1")
Invoke-Script $projectDir (Join-Path (Join-Path (Join-Path (Join-Path $projectDir "Specific") "Serialization") "schema") "generate_code.ps1")

# The documentation is not needed to run the engine, so its errors do not stop the build.
try
{
    Invoke-Script (Join-Path $rootDir "Documentation") (Join-Path (Join-Path $rootDir "Documentation") "compile.ps1")
}
catch
{
    Write-Warning "Documentation not built: $_"
}

# Shaders: the sources the engine compiles at startup. The binaries of the former offline compilation are removed.
$shaderSourceDir = Join-Path $projectDir "Shaders"
$shaderDir = Join-Path $BuildDir "Shaders"
Copy-Newer $shaderSourceDir $shaderDir "*"

# Every .hlsl is compiled, so sources deleted from the project must not linger in the build folder.
$sourceRoot = (Resolve-Path $shaderSourceDir).Path
foreach ($file in Get-ChildItem -Path $shaderDir -File -Recurse | Where-Object { $_.FullName -notmatch '[\\/]Cache[\\/]' })
{
    $relativePath = $file.FullName.Substring((Resolve-Path $shaderDir).Path.Length).TrimStart('\', '/')
    if (-not (Test-Path (Join-Path $sourceRoot $relativePath)))
    {
        Remove-Item $file.FullName -Force
    }
}

foreach ($directory in Get-ChildItem -Path $shaderDir -Directory -Recurse | Sort-Object { $_.FullName.Length } -Descending)
{
    if (-not (Get-ChildItem -Path $directory.FullName -Force))
    {
        Remove-Item $directory.FullName -Force
    }
}

$offlineShaderDir = Join-Path $shaderDir "Bin"
if (Test-Path $offlineShaderDir)
{
    Remove-Item -Recurse -Force $offlineShaderDir
}

# Native libraries of this platform, with the plugins folder of libVLC, which loads its plugins from there.
$libraryDirs = Get-LibraryDirectoryNames $Platform
New-Item -ItemType Directory -Force -Path $TargetDir | Out-Null
foreach ($library in Get-ChildItem -Path (Join-Path $rootDir "Libs") -Directory)
{
    foreach ($libraryDir in $libraryDirs)
    {
        $platformDir = Join-Path $library.FullName $libraryDir
        if (-not (Test-Path $platformDir))
        {
            continue
        }

        foreach ($pattern in @("*.dll", "*.so", "*.so.*", "*.dylib"))
        {
            Copy-Newer $platformDir $TargetDir $pattern $false
        }

        Copy-Newer (Join-Path $platformDir "plugins") (Join-Path $TargetDir "plugins") "*"
    }
}

# Scripts: engine scripts and system strings are refreshed, level scripts are copied only once.
$scriptSourceDir = Join-Path $rootDir "Scripts"
$scriptDir = Join-Path $BuildDir "Scripts"
Copy-Newer (Join-Path $scriptSourceDir "Engine") (Join-Path $scriptDir "Engine") "*"
Copy-Newer $scriptSourceDir $scriptDir "SystemStrings.lua" $false
Copy-Newer $scriptSourceDir $scriptDir "WeatherPresets.lua" $false

foreach ($name in @("Gameflow.lua", "Settings.lua", "Strings.lua"))
{
    $destination = Join-Path $scriptDir $name
    if (-not (Test-Path $destination))
    {
        Copy-Item (Join-Path $scriptSourceDir $name) $destination
    }
}
