#!/usr/bin/env bash
# Updates the bundled DirectX Shader Compiler of macOS in Libs/dxc/macos from the macOS Vulkan SDK of LunarG, whose
# libdxcompiler.dylib is universal (arm64 and x86_64). The SDK installer is run unattended into a temporary folder.
#
# Usage: Tools/Libraries/UpdateDxcMacOS.sh [sdk version]
# Runs on macOS; requires curl and unzip.

set -euo pipefail

VERSION="${1:-1.4.363.1}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
DXC_DIR="$ROOT_DIR/Libs/dxc"
WORK_DIR="${TMPDIR:-/tmp}/ten-dxc-macos"
ARCHIVE="$WORK_DIR/vulkansdk-macos-$VERSION.zip"
INSTALL_DIR="$WORK_DIR/sdk"

mkdir -p "$WORK_DIR"
[ -f "$ARCHIVE" ] || curl -sSfL -o "$ARCHIVE" "https://sdk.lunarg.com/sdk/download/$VERSION/mac/vulkansdk-macos-$VERSION.zip"

EXTRACT_DIR="$WORK_DIR/extract"
rm -rf "$EXTRACT_DIR" "$INSTALL_DIR"
mkdir -p "$EXTRACT_DIR"
unzip -q "$ARCHIVE" -d "$EXTRACT_DIR"

INSTALLER="$(find "$EXTRACT_DIR" -type f -path "*.app/Contents/MacOS/*" -print -quit)"
[ -n "$INSTALLER" ] || { echo "Error: SDK installer not found in $ARCHIVE."; exit 1; }
"$INSTALLER" --root "$INSTALL_DIR" --accept-licenses --default-answer --confirm-command install > /dev/null

LIBRARY="$(find "$INSTALL_DIR" -name "libdxcompiler.dylib" -path "*/macOS/lib/*" -print -quit)"
[ -n "$LIBRARY" ] || { echo "Error: libdxcompiler.dylib not found in the SDK."; exit 1; }

mkdir -p "$DXC_DIR/macos"
cp -L "$LIBRARY" "$DXC_DIR/macos/libdxcompiler.dylib"
lipo -info "$DXC_DIR/macos/libdxcompiler.dylib"

echo "DXC of the Vulkan SDK $VERSION copied to $DXC_DIR/macos."
