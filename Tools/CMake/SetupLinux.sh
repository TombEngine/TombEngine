#!/usr/bin/env bash
# Installs what the CMake build of TombEngine needs on Linux: GCC, CMake, Ninja, the development packages SDL3 is built
# with, the Mesa drivers with their check tools, and PowerShell 7 for the build events and the project generators.
# The distribution is recognized by its family in /etc/os-release: Debian (Ubuntu, Mint, Pop!_OS...), Fedora (RHEL,
# CentOS Stream, Rocky, AlmaLinux...), Arch (Manjaro, EndeavourOS...) and openSUSE. Run as root (sudo, or
# "wsl -u root" from Windows). The shader compiler (DXC) and SPIRV-Cross come with the repository.

set -euo pipefail

GCC_VERSION_MIN=13
POWERSHELL_VERSION="7.6.9"

if [ "$(id -u)" -ne 0 ]; then
    echo "Run as root, for example: sudo bash $0" >&2
    exit 1
fi

. /etc/os-release
DISTRO_FAMILIES=" ${ID:-} ${ID_LIKE:-} "
IS_WSL=0
if grep -qi microsoft /proc/version; then
    IS_WSL=1
fi

IsFamily()
{
    for family in "$@"; do
        if [[ "$DISTRO_FAMILIES" == *" $family "* ]]; then
            return 0
        fi
    done
    return 1
}

# Packages missing from some releases of a family are installed one by one, so that their absence only disables the
# matching SDL3 feature.
InstallOptional()
{
    for package in "$@"; do
        "${INSTALL_COMMAND[@]}" "$package" > /dev/null 2>&1 || echo "Optional package $package not available, skipped."
    done
}

SetupDebian()
{
    export DEBIAN_FRONTEND=noninteractive

    # Under WSL the GPU is reached through the dozen Vulkan driver of Mesa, which Ubuntu and Debian do not build. The
    # kisak-mesa PPA provides it for Ubuntu and the distributions based on it.
    if [ "$IS_WSL" -eq 1 ] && IsFamily ubuntu; then
        apt-get update -qq
        apt-get install -y -qq software-properties-common > /dev/null
        add-apt-repository -y ppa:kisak/kisak-mesa > /dev/null
    fi

    INSTALL_COMMAND=(apt-get install -y -qq)
    apt-get update -qq
    "${INSTALL_COMMAND[@]}" build-essential g++ cmake ninja-build git curl tar pkg-config libicu-dev \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
        libwayland-dev libegl-dev libgl-dev libdrm-dev libgbm-dev libvulkan-dev \
        libasound2-dev libpulse-dev libudev-dev libdbus-1-dev \
        mesa-vulkan-drivers libgl1-mesa-dri mesa-utils vulkan-tools > /dev/null
    InstallOptional libdecor-0-dev libpipewire-0.3-dev libibus-1.0-dev
}

SetupFedora()
{
    INSTALL_COMMAND=(dnf install -y -q)

    # RHEL and its rebuilds keep part of the development packages in EPEL and CRB, and an older GCC in the system,
    # with the newer ones in GCC toolsets.
    if [ "$ID" != "fedora" ]; then
        "${INSTALL_COMMAND[@]}" dnf-plugins-core > /dev/null
        dnf config-manager --set-enabled crb > /dev/null 2>&1 || true
        "${INSTALL_COMMAND[@]}" epel-release > /dev/null 2>&1 || echo "EPEL is not available: enable it by hand."
        InstallOptional gcc-toolset-14-gcc-c++ gcc-toolset-14-libstdc++-devel
    fi

    "${INSTALL_COMMAND[@]}" gcc-c++ libstdc++-static cmake ninja-build git curl tar pkgconf-pkg-config libicu \
        libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXScrnSaver-devel libXtst-devel \
        libxkbcommon-devel wayland-devel mesa-libEGL-devel mesa-libGL-devel libdrm-devel mesa-libgbm-devel \
        vulkan-loader-devel alsa-lib-devel pulseaudio-libs-devel systemd-devel dbus-devel \
        mesa-vulkan-drivers mesa-dri-drivers vulkan-tools glx-utils > /dev/null
    InstallOptional libdecor-devel pipewire-devel ibus-devel
}

SetupArch()
{
    # Arch supports only full upgrades, so the package database and the system are updated together.
    # Fresh installations and containers may have the keyring of the package signatures still empty.
    if ! pacman-key --list-keys > /dev/null 2>&1; then
        pacman-key --init > /dev/null
        pacman-key --populate > /dev/null
    fi

    INSTALL_COMMAND=(pacman -S --needed --noconfirm)
    pacman -Syu --noconfirm > /dev/null
    "${INSTALL_COMMAND[@]}" base-devel gcc cmake ninja git curl tar pkgconf icu \
        libx11 libxext libxrandr libxcursor libxi libxss libxtst libxkbcommon wayland libdecor \
        libglvnd mesa libdrm vulkan-icd-loader vulkan-headers alsa-lib libpulse pipewire systemd-libs dbus ibus \
        vulkan-tools mesa-utils > /dev/null
}

SetupSuse()
{
    INSTALL_COMMAND=(zypper --non-interactive --quiet install)
    zypper --non-interactive --quiet refresh > /dev/null
    "${INSTALL_COMMAND[@]}" gcc-c++ cmake ninja git curl tar gzip pkg-config libicu-devel \
        libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXss-devel libXtst-devel \
        libxkbcommon-devel wayland-devel Mesa-libEGL-devel Mesa-libGL-devel libdrm-devel libgbm-devel vulkan-devel \
        alsa-devel libpulse-devel libudev-devel dbus-1-devel Mesa-dri vulkan-tools Mesa-demo-x > /dev/null
    InstallOptional libdecor-devel pipewire-devel ibus-devel gcc14-c++
}

# The release archive of PowerShell works on every distribution, unlike its distribution packages.
InstallPowerShell()
{
    if command -v pwsh > /dev/null; then
        return
    fi

    local architecture="x64"
    if [ "$(uname -m)" = "aarch64" ]; then
        architecture="arm64"
    fi

    local directory="/opt/microsoft/powershell/7"
    local url="https://github.com/PowerShell/PowerShell/releases/download/v$POWERSHELL_VERSION/powershell-$POWERSHELL_VERSION-linux-$architecture.tar.gz"
    mkdir -p "$directory"
    curl -sSfL "$url" | tar -xz -C "$directory"
    chmod +x "$directory/pwsh"
    ln -sf "$directory/pwsh" /usr/local/bin/pwsh
}

# Prints the newest installed GCC of at least the minimum version.
FindNewerGcc()
{
    for compiler in /usr/bin/g++-[0-9]* /opt/rh/gcc-toolset-*/root/usr/bin/g++; do
        if [ -x "$compiler" ]; then
            echo "$("$compiler" -dumpversion | cut -d. -f1) $compiler"
        fi
    done | awk -v minimum="$GCC_VERSION_MIN" '$1 >= minimum' | sort -n | tail -1 | cut -d' ' -f2
}

if IsFamily debian ubuntu; then
    SetupDebian
elif IsFamily fedora rhel centos; then
    SetupFedora
elif IsFamily arch archlinux; then
    SetupArch
elif IsFamily suse opensuse; then
    SetupSuse
else
    echo "Distribution '${PRETTY_NAME:-$ID}' not recognized: install the packages listed in MULTIPLATFORM.md by hand." >&2
    exit 1
fi

InstallPowerShell

echo "Distribution: ${PRETTY_NAME:-$ID}"
echo "CMake: $(cmake --version | head -1)"
echo "PowerShell: $(pwsh --version)"

GCC_VERSION="$(g++ -dumpversion | cut -d. -f1)"
if [ "$GCC_VERSION" -ge "$GCC_VERSION_MIN" ]; then
    echo "GCC: $(g++ --version | head -1)"
else
    NEWER_GCC="$(FindNewerGcc)"
    if [ -n "$NEWER_GCC" ]; then
        echo "GCC: the default g++ is version $GCC_VERSION; before configuring CMake, select a newer one with"
        echo "    export CXX=$NEWER_GCC"
    else
        echo "GCC: the default g++ is version $GCC_VERSION, while GCC $GCC_VERSION_MIN or later is needed." >&2
    fi
fi

if [ "$IS_WSL" -eq 1 ] && ! IsFamily ubuntu; then
    echo "WSL: the GPU needs the dozen Vulkan driver of Mesa, which this distribution may not provide (see MULTIPLATFORM.md)."
fi
