#!/usr/bin/env bash
# Builds the discord-rpc library of Linux, which Discord publishes only for x86_64, and copies it to
# Libs/discordrpc/linux/<arch>. Run it on Ubuntu 22.04 (or in a chroot of it), whose glibc 2.35 the library then
# requires, like the bundled libVLC. The engine loads the library at run time and runs without it.
#
# Usage: Tools/Libraries/BuildDiscordRpcLinux.sh [aarch64|x86_64] [version]
# Requires git, cmake, ninja, g++ and, for aarch64 on another architecture, g++-aarch64-linux-gnu.

set -euo pipefail

ARCH="${1:-aarch64}"
VERSION="${2:-v3.4.0}"
RAPIDJSON_VERSION="v1.1.0"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
WORK_DIR="${TMPDIR:-/tmp}/ten-discord-rpc-build"
SOURCE_DIR="$WORK_DIR/source-$VERSION"
BUILD_DIR="$WORK_DIR/$ARCH"
OUTPUT_DIR="$ROOT_DIR/Libs/discordrpc/linux/$ARCH"

mkdir -p "$WORK_DIR"
if [ ! -d "$SOURCE_DIR" ]; then
    git clone --quiet --depth 1 --branch "$VERSION" https://github.com/discord/discord-rpc.git "$SOURCE_DIR"
    git clone --quiet --depth 1 --branch "$RAPIDJSON_VERSION" https://github.com/Tencent/rapidjson.git \
        "$SOURCE_DIR/thirdparty/rapidjson-1.1.0"
fi

CROSS_OPTIONS=()
if [ "$ARCH" != "$(uname -m)" ]; then
    CROSS_OPTIONS=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR="$ARCH"
        -DCMAKE_C_COMPILER="$ARCH-linux-gnu-gcc" -DCMAKE_CXX_COMPILER="$ARCH-linux-gnu-g++")
fi

# rapidjson 1.1.0 trips newer GCC warnings that discord-rpc turns into errors.
cmake -S "$SOURCE_DIR" -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON \
    -DBUILD_EXAMPLES=OFF -DCMAKE_CXX_FLAGS="-Wno-error" "${CROSS_OPTIONS[@]}" > /dev/null
cmake --build "$BUILD_DIR" --target discord-rpc

STRIP="strip"
if [ "$ARCH" != "$(uname -m)" ]; then
    STRIP="$ARCH-linux-gnu-strip"
fi

mkdir -p "$OUTPUT_DIR"
cp -L "$BUILD_DIR/src/libdiscord-rpc.so" "$OUTPUT_DIR/libdiscord-rpc.so"
"$STRIP" --strip-unneeded "$OUTPUT_DIR/libdiscord-rpc.so"
echo "discord-rpc $VERSION for $ARCH copied to $OUTPUT_DIR."
