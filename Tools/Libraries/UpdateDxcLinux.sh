#!/usr/bin/env bash
# Updates the bundled DirectX Shader Compiler of Linux x86_64 in Libs/dxc/linux/x86_64, and the DXC headers in Libs/dxc,
# from the Linux Vulkan SDK of LunarG. Its libdxcompiler.so is built on Ubuntu 22.04 (glibc 2.34), unlike the official
# DXC release (glibc 2.38). Only x86_64 is bundled for now.
#
# Usage: Tools/Libraries/UpdateDxcLinux.sh [sdk version]
# Requires curl and tar with xz support.

set -euo pipefail

VERSION="${1:-1.4.363.1}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
DXC_DIR="$ROOT_DIR/Libs/dxc"
WORK_DIR="${TMPDIR:-/tmp}/ten-dxc-linux"
ARCHIVE="$WORK_DIR/vulkansdk-linux-x86_64-$VERSION.tar.xz"

mkdir -p "$WORK_DIR"
[ -f "$ARCHIVE" ] || curl -sSfL -o "$ARCHIVE" "https://sdk.lunarg.com/sdk/download/$VERSION/linux/vulkansdk-linux-x86_64-$VERSION.tar.xz"

tar -xJf "$ARCHIVE" -C "$WORK_DIR" "$VERSION/x86_64/lib/libdxcompiler.so" "$VERSION/x86_64/include/dxc"
SDK_DIR="$WORK_DIR/$VERSION/x86_64"

mkdir -p "$DXC_DIR/linux/x86_64" "$DXC_DIR/Support"
cp -L "$SDK_DIR/lib/libdxcompiler.so" "$DXC_DIR/linux/x86_64/"
cp "$SDK_DIR/include/dxc/dxcapi.h" "$SDK_DIR/include/dxc/WinAdapter.h" "$SDK_DIR/include/dxc/dxcerrors.h" "$DXC_DIR/"
[ ! -f "$SDK_DIR/include/dxc/Support/ErrorCodes.h" ] || cp "$SDK_DIR/include/dxc/Support/ErrorCodes.h" "$DXC_DIR/Support/"

echo "DXC of the Vulkan SDK $VERSION copied to $DXC_DIR/linux/x86_64."
