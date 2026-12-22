# Helpers shared by the build scripts. Works with Windows PowerShell and with PowerShell 7 on Linux and macOS.

# Windows PowerShell 5 has no $IsWindows, $IsLinux and $IsMacOS; there it is always Windows.
$script:IsWindowsHost = ($IsWindows -ne $false)

function Get-RootDirectory
{
    return [IO.Path]::GetFullPath([IO.Path]::Combine($PSScriptRoot, "..", ".."))
}

# Executable folder inside Build/<Config>, as written by the Visual Studio project and CMake.
function Get-TargetDirectory([string]$buildDir, [string]$platform)
{
    $platformName = if ($platform -eq "Win32") { "x86" } else { $platform }
    return Join-Path (Join-Path $buildDir "Bin") $platformName
}

# Folders of the prebuilt native libraries inside each Libs/<Library> folder. Linux libraries are either shared by
# every architecture in linux or built for one in linux/<architecture>.
function Get-LibraryDirectoryNames([string]$platform)
{
    if ($IsLinux)
    {
        $architecture = [Runtime.InteropServices.RuntimeInformation]::OSArchitecture
        $architectureName = if ($architecture -eq [Runtime.InteropServices.Architecture]::Arm64) { "aarch64" } else { "x86_64" }
        return @("linux", "linux/$architectureName")
    }

    if ($IsMacOS)
    {
        return @("macos")
    }

    if ($platform -eq "Win32")
    {
        return @("x86")
    }

    return @($platform)
}

# Copies the files matching the filter that are missing or older in the destination, like xcopy /D, or with exact
# every file that differs in time or size.
function Copy-Newer([string]$source, [string]$destination, [string]$filter, [bool]$recurse = $true, [bool]$exact = $false)
{
    if (-not (Test-Path $source))
    {
        return
    }

    $sourceRoot = (Resolve-Path $source).Path
    foreach ($file in Get-ChildItem -Path $sourceRoot -Filter $filter -File -Recurse:$recurse)
    {
        $relativePath = $file.FullName.Substring($sourceRoot.Length).TrimStart('\', '/')
        $target = Join-Path $destination $relativePath
        if (Test-Path $target)
        {
            # Exact copies replace any differing file, also a newer one, such as a library of another version.
            $targetFile = Get-Item $target
            if ($exact -and $targetFile.LastWriteTimeUtc -eq $file.LastWriteTimeUtc -and $targetFile.Length -eq $file.Length)
            {
                continue
            }

            if (-not $exact -and $targetFile.LastWriteTimeUtc -ge $file.LastWriteTimeUtc)
            {
                continue
            }
        }

        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
        Copy-Item $file.FullName $target -Force
    }
}

# Removes the files of the destination that the source does not have, except those whose path matches the excluded
# pattern, and the folders left empty.
function Remove-Stale([string]$source, [string]$destination, [string]$excluded = "")
{
    if (-not (Test-Path $destination))
    {
        return
    }

    $sourceRoot = if (Test-Path $source) { (Resolve-Path $source).Path } else { "" }
    $destinationRoot = (Resolve-Path $destination).Path
    foreach ($file in Get-ChildItem -Path $destinationRoot -File -Recurse)
    {
        if ($excluded -ne "" -and $file.FullName -match $excluded)
        {
            continue
        }

        $relativePath = $file.FullName.Substring($destinationRoot.Length).TrimStart('\', '/')
        if ($sourceRoot -eq "" -or -not (Test-Path (Join-Path $sourceRoot $relativePath)))
        {
            Remove-Item $file.FullName -Force
        }
    }

    foreach ($directory in Get-ChildItem -Path $destinationRoot -Directory -Recurse | Sort-Object { $_.FullName.Length } -Descending)
    {
        if (-not (Get-ChildItem -Path $directory.FullName -Force))
        {
            Remove-Item $directory.FullName -Force
        }
    }
}

# Runs a script from its working folder, which relative paths in it expect, and stops the build when it fails.
function Invoke-Script([string]$directory, [string]$path, [hashtable]$arguments = @{})
{
    $previousDirectory = [Environment]::CurrentDirectory
    Push-Location $directory
    [Environment]::CurrentDirectory = (Get-Location).ProviderPath

    try
    {
        $global:LASTEXITCODE = 0
        & $path @arguments
        if ($LASTEXITCODE -ne 0)
        {
            throw "$path failed with exit code $LASTEXITCODE."
        }
    }
    finally
    {
        Pop-Location
        [Environment]::CurrentDirectory = $previousDirectory
    }
}
