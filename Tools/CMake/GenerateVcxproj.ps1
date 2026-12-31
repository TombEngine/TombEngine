# Carries the file lists of CMakeLists.txt back to TombEngine/TombEngine.vcxproj: the sources, headers, resources and
# shaders of TEN_SOURCES, TEN_HEADERS, TEN_RESOURCES and TEN_SHADERS, and the per-file settings of TEN_NO_PCH_SOURCES
# and TEN_NO_WARNING_SOURCES. Project settings stay in the Visual Studio project and are not touched, nor is its
# formatting. Run it through GenerateVcxproj.cmd (Windows) or GenerateVcxproj.sh (PowerShell 7 on Linux and macOS) in
# the repository root, then GenerateCMakeLists to check that both files agree.

param(
    [string]$CMakeFile = "",
    [string]$ProjectFile = ""
)

$ErrorActionPreference = "Stop"

$rootDir = [IO.Path]::GetFullPath([IO.Path]::Combine($PSScriptRoot, "..", ".."))
if ($CMakeFile -eq "")
{
    $CMakeFile = Join-Path $rootDir "CMakeLists.txt"
}
if ($ProjectFile -eq "")
{
    $ProjectFile = Join-Path (Join-Path $rootDir "TombEngine") "TombEngine.vcxproj"
}

$CMakeFile = (Resolve-Path $CMakeFile).Path
$ProjectFile = (Resolve-Path $ProjectFile).Path
$msbuildNamespace = "http://schemas.microsoft.com/developer/msbuild/2003"

# File lists of CMakeLists.txt.

function Read-CMakeList([string]$text, [string]$name)
{
    $match = [regex]::Match($text, "(?ms)^set\($name\s*\r?\n(.*?)^\)")
    if (-not $match.Success)
    {
        if ([regex]::IsMatch($text, "(?m)^set\($name\)"))
        {
            return @()
        }

        throw "List $name not found in $CMakeFile."
    }

    $result = @()
    foreach ($line in ($match.Groups[1].Value -split "`r?`n"))
    {
        $item = $line.Trim()
        if ($item -eq "")
        {
            continue
        }

        if ($item -notmatch '^"\$\{TEN_PROJECT_DIR\}/(.+)"$')
        {
            throw "Item '$item' of $name is not a quoted path starting with `${TEN_PROJECT_DIR}/."
        }

        $result += $Matches[1].Replace('/', '\')
    }

    return $result
}

$cmakeText = [IO.File]::ReadAllText($CMakeFile)
$lists = @{
    ClCompile       = @(Read-CMakeList $cmakeText "TEN_SOURCES")
    ClInclude       = @(Read-CMakeList $cmakeText "TEN_HEADERS")
    ResourceCompile = @(Read-CMakeList $cmakeText "TEN_RESOURCES")
    None            = @(Read-CMakeList $cmakeText "TEN_SHADERS")
}
$noPchSources = @(Read-CMakeList $cmakeText "TEN_NO_PCH_SOURCES")
$noWarningSources = @(Read-CMakeList $cmakeText "TEN_NO_WARNING_SOURCES")

foreach ($shader in $lists["None"])
{
    if ($shader -notmatch '^Shaders\\')
    {
        throw "Shader '$shader' of TEN_SHADERS is not in the Shaders folder."
    }
}

# The project is edited as a document with its whitespace, so untouched lines keep their exact formatting.

$document = New-Object Xml.XmlDocument
$document.PreserveWhitespace = $true
$document.Load($ProjectFile)
$projectNode = $document.DocumentElement

$added = 0
$removed = 0
$changed = 0

function Test-ListContains($list, [string]$path)
{
    foreach ($item in $list)
    {
        if ([string]::Equals($item, $path, [StringComparison]::OrdinalIgnoreCase))
        {
            return $true
        }
    }

    return $false
}

function Get-Indent($node)
{
    $previous = $node.PreviousSibling
    if ($null -ne $previous -and $previous.NodeType -eq [Xml.XmlNodeType]::Whitespace)
    {
        return $previous.Value
    }

    return "`n    "
}

function Remove-WithIndent($node)
{
    $parent = $node.ParentNode
    $previous = $node.PreviousSibling
    if ($null -ne $previous -and $previous.NodeType -eq [Xml.XmlNodeType]::Whitespace)
    {
        [void]$parent.RemoveChild($previous)
    }

    [void]$parent.RemoveChild($node)
}

# Items managed by the lists: every ClCompile, ClInclude and ResourceCompile, and the None items of the shaders.
function Get-ManagedItems([string]$type)
{
    $result = @()
    foreach ($group in $projectNode.ChildNodes)
    {
        if ($group.LocalName -ne "ItemGroup")
        {
            continue
        }

        foreach ($item in $group.ChildNodes)
        {
            if ($item.LocalName -ne $type)
            {
                continue
            }

            if ($type -eq "None" -and $item.GetAttribute("Include") -notmatch '^Shaders\\')
            {
                continue
            }

            $result += $item
        }
    }

    return $result
}

function New-ItemGroup
{
    $group = $document.CreateElement("ItemGroup", $msbuildNamespace)
    $anchor = $null
    foreach ($node in $projectNode.ChildNodes)
    {
        if ($node.LocalName -eq "Import" -and $node.GetAttribute("Project") -match 'Microsoft\.Cpp\.targets$')
        {
            $anchor = $node
            break
        }
    }

    if ($null -eq $anchor)
    {
        throw "Microsoft.Cpp.targets import not found in $ProjectFile."
    }

    [void]$projectNode.InsertBefore($group, $anchor)
    [void]$projectNode.InsertBefore($document.CreateWhitespace("`n  "), $anchor)
    [void]$group.AppendChild($document.CreateWhitespace("`n  "))
    return $group
}

# New items go in the group of their type, in alphabetical order, as Visual Studio sorts them.
function Add-Item([string]$type, [string]$path, $existing)
{
    $element = $document.CreateElement($type, $msbuildNamespace)
    $element.SetAttribute("Include", $path)
    $element.IsEmpty = $true

    $sameType = @($existing | Where-Object { $_.LocalName -eq $type })
    if ($sameType.Count -eq 0)
    {
        $group = New-ItemGroup
        [void]$group.InsertBefore($document.CreateWhitespace("`n    "), $group.LastChild)
        [void]$group.InsertBefore($element, $group.LastChild)
        return $element
    }

    $group = $sameType[0].ParentNode
    $next = $null
    foreach ($item in $group.ChildNodes)
    {
        if ($item.LocalName -eq $type -and [string]::Compare($item.GetAttribute("Include"), $path, [StringComparison]::OrdinalIgnoreCase) -gt 0)
        {
            $next = $item
            break
        }
    }

    if ($null -ne $next)
    {
        [void]$group.InsertBefore($element, $next)
        [void]$group.InsertBefore($document.CreateWhitespace((Get-Indent $next)), $next)
    }
    else
    {
        $last = @($group.ChildNodes | Where-Object { $_.LocalName -eq $type })[-1]
        [void]$group.InsertAfter($element, $last)
        [void]$group.InsertAfter($document.CreateWhitespace((Get-Indent $last)), $last)
    }

    return $element
}

# Per-file settings without a configuration condition, such as <PrecompiledHeader>NotUsing</PrecompiledHeader>.
function Get-Metadata($item, [string]$name, [string]$value)
{
    foreach ($child in $item.ChildNodes)
    {
        if ($child.LocalName -eq $name -and $child.InnerText -eq $value -and $child.GetAttribute("Condition") -eq "")
        {
            return $child
        }
    }

    return $null
}

function Set-Metadata($item, [string]$name, [string]$value, [bool]$enabled)
{
    $current = Get-Metadata $item $name $value
    if ($enabled -eq ($null -ne $current))
    {
        return $false
    }

    $itemIndent = Get-Indent $item
    if ($enabled)
    {
        $child = $document.CreateElement($name, $msbuildNamespace)
        $child.InnerText = $value
        if ($item.IsEmpty -or -not $item.HasChildNodes)
        {
            $item.IsEmpty = $false
            [void]$item.AppendChild($document.CreateWhitespace("$itemIndent  "))
            [void]$item.AppendChild($child)
            [void]$item.AppendChild($document.CreateWhitespace($itemIndent))
        }
        else
        {
            [void]$item.InsertBefore($document.CreateWhitespace("$itemIndent  "), $item.LastChild)
            [void]$item.InsertBefore($child, $item.LastChild)
        }

        return $true
    }

    Remove-WithIndent $current
    if (@($item.ChildNodes | Where-Object { $_.NodeType -eq [Xml.XmlNodeType]::Element }).Count -eq 0)
    {
        $item.RemoveAll()
        $item.SetAttribute("Include", $item.GetAttribute("Include"))
        $item.IsEmpty = $true
    }

    return $true
}

foreach ($type in @("ClCompile", "ClInclude", "ResourceCompile", "None"))
{
    $wanted = $lists[$type]
    $existing = @(Get-ManagedItems $type)

    foreach ($item in $existing)
    {
        if (-not (Test-ListContains $wanted $item.GetAttribute("Include")))
        {
            Write-Host "Removed $type $($item.GetAttribute("Include"))"
            Remove-WithIndent $item
            $removed++
        }
    }

    $existing = @(Get-ManagedItems $type)
    foreach ($path in $wanted)
    {
        $found = $false
        foreach ($item in $existing)
        {
            if ([string]::Equals($item.GetAttribute("Include"), $path, [StringComparison]::OrdinalIgnoreCase))
            {
                $found = $true
                break
            }
        }

        if (-not $found)
        {
            Write-Host "Added $type $path"
            [void](Add-Item $type $path $existing)
            $existing = @(Get-ManagedItems $type)
            $added++
        }
    }
}

foreach ($item in @(Get-ManagedItems "ClCompile"))
{
    $path = $item.GetAttribute("Include")
    $changedPch = Set-Metadata $item "PrecompiledHeader" "NotUsing" (Test-ListContains $noPchSources $path)
    $changedWarnings = Set-Metadata $item "WarningLevel" "TurnOffAllWarnings" (Test-ListContains $noWarningSources $path)
    if ($changedPch -or $changedWarnings)
    {
        Write-Host "Updated the settings of $path"
        $changed++
    }
}

# Same encoding and line endings as Visual Studio: UTF-8 without BOM and CRLF.
$writerSettings = New-Object Xml.XmlWriterSettings
$writerSettings.Encoding = New-Object Text.UTF8Encoding($false)
$writerSettings.NewLineChars = "`r`n"
$writerSettings.NewLineHandling = [Xml.NewLineHandling]::Replace

$stream = New-Object IO.MemoryStream
$writer = [Xml.XmlWriter]::Create($stream, $writerSettings)
$document.Save($writer)
$writer.Close()
$bytes = $stream.ToArray()

if (-not [Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes($ProjectFile), [byte[]]$bytes))
{
    [IO.File]::WriteAllBytes($ProjectFile, $bytes)
    Write-Host "Updated $ProjectFile from $CMakeFile ($added added, $removed removed, $changed with changed settings)."
}
else
{
    Write-Host "$ProjectFile already matches $CMakeFile."
}
