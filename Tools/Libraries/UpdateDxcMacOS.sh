#!/usr/bin/env bash
# Updates the bundled DirectX Shader Compiler of macOS in Libs/dxc/macos from the macOS Vulkan SDK of LunarG, whose
# libdxcompiler.dylib is universal (arm64 and x86_64). On macOS the SDK installer is run unattended into a temporary
# folder; elsewhere the library is extracted from the 7z archives the installer carries in its installer.dat, so no
# Mac is needed.
#
# Usage: Tools/Libraries/UpdateDxcMacOS.sh [sdk version]
# Requires curl and unzip on macOS; curl, python3 and 7z (7zip or p7zip) elsewhere.

set -euo pipefail

VERSION="${1:-1.4.363.1}"
ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
DXC_DIR="$ROOT_DIR/Libs/dxc"
WORK_DIR="${TMPDIR:-/tmp}/ten-dxc-macos"
ARCHIVE="$WORK_DIR/vulkansdk-macos-$VERSION.zip"
EXTRACT_DIR="$WORK_DIR/extract"
INSTALL_DIR="$WORK_DIR/sdk"
LIBRARY_PATH_IN_SDK="macOS/lib/libdxcompiler.dylib"

mkdir -p "$WORK_DIR"
[ -f "$ARCHIVE" ] || curl -sSfL -o "$ARCHIVE" "https://sdk.lunarg.com/sdk/download/$VERSION/mac/vulkansdk-macos-$VERSION.zip"

rm -rf "$EXTRACT_DIR" "$INSTALL_DIR"
mkdir -p "$EXTRACT_DIR" "$INSTALL_DIR"
python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$ARCHIVE" "$EXTRACT_DIR"

if [ "$(uname -s)" = "Darwin" ]; then
    INSTALLER="$(find "$EXTRACT_DIR" -type f -path "*.app/Contents/MacOS/*" -print -quit)"
    [ -n "$INSTALLER" ] || { echo "Error: SDK installer not found in $ARCHIVE."; exit 1; }
    chmod +x "$INSTALLER"
    "$INSTALLER" --root "$INSTALL_DIR" --accept-licenses --default-answer --confirm-command install > /dev/null
    LIBRARY="$(find "$INSTALL_DIR" -name "libdxcompiler.dylib" -path "*/macOS/lib/*" -print -quit)"
else
    # The installer data holds the SDK components as 7z archives; each one is cut out by its signature and the size
    # its start header gives, then searched for the library.
    DATA="$(find "$EXTRACT_DIR" -type f -name "installer.dat" -print -quit)"
    [ -n "$DATA" ] || { echo "Error: installer.dat not found in $ARCHIVE."; exit 1; }
    python3 - "$DATA" "$INSTALL_DIR" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
signature = b"7z\xbc\xaf\x27\x1c"
position = 0
count = 0
while True:
    start = data.find(signature, position)
    if start < 0:
        break
    offset, size = struct.unpack("<QQ", data[start + 12:start + 28])
    total = 32 + offset + size
    if 32 < total <= len(data) - start:
        open(f"{sys.argv[2]}/part{count:03d}.7z", "wb").write(data[start:start + total])
        count += 1
        position = start + total
    else:
        position = start + 1
PY
    LIBRARY=""
    for PART in "$INSTALL_DIR"/part*.7z; do
        LISTING="$(7z l -ba "$PART")"
        if [[ "$LISTING" == *"$LIBRARY_PATH_IN_SDK"* ]]; then
            7z e -y -o"$INSTALL_DIR" "$PART" "$LIBRARY_PATH_IN_SDK" > /dev/null
            LIBRARY="$INSTALL_DIR/libdxcompiler.dylib"
            break
        fi
    done
fi

[ -n "$LIBRARY" ] && [ -f "$LIBRARY" ] || { echo "Error: libdxcompiler.dylib not found in the SDK."; exit 1; }
mkdir -p "$DXC_DIR/macos"
cp -L "$LIBRARY" "$DXC_DIR/macos/libdxcompiler.dylib"
file "$DXC_DIR/macos/libdxcompiler.dylib"
echo "DXC of the Vulkan SDK $VERSION copied to $DXC_DIR/macos."
