# Updates the bundled DirectX Shader Compiler of Windows in Libs/dxc: dxcompiler.dll and dxil.dll (which signs DXIL
# for Direct3D 12) for x64 and x86, from an official release of microsoft/DirectXShaderCompiler on GitHub. The engine
# loads them at run time to compile the shaders; DXBC for Direct3D 11 uses the d3dcompiler_47.dll of Windows instead.
# v1.8.2502 is the DXC of the Windows SDK 10.0.26100. v1.10.2611 miscompiles row swizzles of matrices read with
# templated byte address loads (the DXIL raw buffers), so update only after checking skinned meshes on Direct3D 12.

param([string]$Version = "v1.8.2502")

$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"

$rootDir = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\.."))
$dxcDir = Join-Path $rootDir "Libs\dxc"
$workDir = Join-Path ([IO.Path]::GetTempPath()) "ten-dxc-windows"

New-Item -ItemType Directory -Force -Path $workDir | Out-Null

$release = Invoke-RestMethod -Uri "https://api.github.com/repos/microsoft/DirectXShaderCompiler/releases/tags/$Version"
$asset = $release.assets | Where-Object { $_.name -match '^dxc_.*\.zip$' } | Select-Object -First 1
if (-not $asset)
{
    throw "No Windows package found in release $Version."
}

$package = Join-Path $workDir $asset.name
if (-not (Test-Path $package))
{
    Write-Host "Downloading $($asset.browser_download_url)"
    Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $package
}

$extractDir = Join-Path $workDir "extract"
Remove-Item -Recurse -Force $extractDir -ErrorAction SilentlyContinue
Expand-Archive -Path $package -DestinationPath $extractDir

foreach ($platform in @("x64", "x86"))
{
    $outputDir = Join-Path $dxcDir $platform
    New-Item -ItemType Directory -Force -Path $outputDir | Out-Null
    foreach ($library in @("dxcompiler.dll", "dxil.dll"))
    {
        Copy-Item (Join-Path $extractDir "bin\$platform\$library") $outputDir -Force
    }
}

foreach ($license in Get-ChildItem -Path $extractDir -Filter "LICEN*.txt")
{
    Copy-Item $license.FullName $dxcDir -Force
}

Write-Host "DXC $Version copied to $dxcDir."
