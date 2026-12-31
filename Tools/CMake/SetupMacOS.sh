#!/usr/bin/env bash
# Installs what the CMake build of TombEngine needs on macOS with Homebrew: GCC for the engine (C++), CMake, Ninja and
# PowerShell 7 for the build events and the project generators. Apple Clang of the Xcode command line tools builds the
# C and Objective-C of SDL3, Lua and lz4. The shader compiler and SPIRV-Cross come with the repository.

set -euo pipefail

if ! xcode-select -p > /dev/null 2>&1; then
    echo "Install the Xcode command line tools first: xcode-select --install" >&2
    exit 1
fi

if ! command -v brew > /dev/null; then
    echo "Install Homebrew first: https://brew.sh" >&2
    exit 1
fi

brew install gcc cmake ninja
brew install --cask powershell

GXX="$(ls "$(brew --prefix)"/bin/g++-[0-9]* | sort -V | tail -1)"
echo "GCC: $("$GXX" --version | head -1)"
echo "CMake: $(cmake --version | head -1)"
echo "PowerShell: $(pwsh --version)"
