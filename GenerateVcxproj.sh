#!/usr/bin/env sh
# Runs Tools/CMake/GenerateVcxproj.ps1 with PowerShell 7 (pwsh), which Tools/CMake/SetupUbuntu.sh and SetupMacOS.sh install.
set -e
exec pwsh -NoProfile -File "$(dirname "$0")/Tools/CMake/GenerateVcxproj.ps1" "$@"
