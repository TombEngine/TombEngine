#!/usr/bin/env bash
# Builds the DirectX Shader Compiler library of Linux for an architecture the LunarG Vulkan SDK does not provide
# (aarch64), from the same release as the Windows libraries, and copies it to Libs/dxc/linux/<arch>. Cross-compiling
# needs the tablegen tools of the build machine, so they are built first. Run it on Ubuntu 22.04 (or in a chroot of
# it), whose glibc 2.35 the library then requires, like the bundled libVLC.
#
# Usage: Tools/Libraries/BuildDxcLinux.sh [aarch64|x86_64] [version]
# Requires git, cmake, ninja, python3, g++ and, for aarch64 on another architecture, g++-aarch64-linux-gnu.

set -euo pipefail

ARCH="${1:-aarch64}"
VERSION="${2:-v1.8.2502}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
WORK_DIR="${TMPDIR:-/tmp}/ten-dxc-build"
SOURCE_DIR="$WORK_DIR/source-$VERSION"
HOST_DIR="$WORK_DIR/host"
TARGET_DIR="$WORK_DIR/$ARCH"
OUTPUT_DIR="$ROOT_DIR/Libs/dxc/linux/$ARCH"

mkdir -p "$WORK_DIR"
if [ ! -d "$SOURCE_DIR" ]; then
    git clone --quiet --depth 1 --branch "$VERSION" --recurse-submodules --shallow-submodules \
        https://github.com/microsoft/DirectXShaderCompiler.git "$SOURCE_DIR"
fi

CACHE="$SOURCE_DIR/cmake/caches/PredefinedParams.cmake"
COMMON_OPTIONS=(-G Ninja -C "$CACHE" -DCMAKE_BUILD_TYPE=Release -DLLVM_ENABLE_ASSERTIONS=OFF -DSPIRV_BUILD_TESTS=OFF
    -DHLSL_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF)

CROSS_OPTIONS=()
if [ "$ARCH" != "$(uname -m)" ]; then
    cmake -S "$SOURCE_DIR" -B "$HOST_DIR" "${COMMON_OPTIONS[@]}" > /dev/null
    cmake --build "$HOST_DIR" --target llvm-tblgen clang-tblgen
    CROSS_OPTIONS=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR="$ARCH"
        -DCMAKE_C_COMPILER="$ARCH-linux-gnu-gcc" -DCMAKE_CXX_COMPILER="$ARCH-linux-gnu-g++"
        -DLLVM_TABLEGEN="$HOST_DIR/bin/llvm-tblgen" -DCLANG_TABLEGEN="$HOST_DIR/bin/clang-tblgen"
        -DLLVM_DEFAULT_TARGET_TRIPLE="$ARCH-linux-gnu")
fi

cmake -S "$SOURCE_DIR" -B "$TARGET_DIR" "${COMMON_OPTIONS[@]}" "${CROSS_OPTIONS[@]}" > /dev/null
cmake --build "$TARGET_DIR" --target dxcompiler

STRIP="strip"
if [ "$ARCH" != "$(uname -m)" ]; then
    STRIP="$ARCH-linux-gnu-strip"
fi

mkdir -p "$OUTPUT_DIR"
cp -L "$TARGET_DIR/lib/libdxcompiler.so" "$OUTPUT_DIR/libdxcompiler.so"
"$STRIP" --strip-unneeded "$OUTPUT_DIR/libdxcompiler.so"
echo "DXC $VERSION for $ARCH copied to $OUTPUT_DIR."
