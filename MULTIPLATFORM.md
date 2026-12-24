# Compiling *Tomb Engine* on Windows, Linux and macOS

*TEN* builds on three platforms from the same sources, with one compiler per platform:

| Platform | Compiler | Project | Graphics backends |
|---|---|---|---|
| Windows x64 | MSVC (Visual Studio 2022 or later) | `TombEngine.sln`, or CMake | Vulkan, Direct3D 12, DirectX 11, OpenGL |
| Linux x86_64 | GCC 13 or later (tested up to GCC 16) | CMake | Vulkan, OpenGL |
| Linux aarch64 | GCC 13 or later | CMake | Vulkan, OpenGL (all libraries bundled; the engine build is not tested yet) |
| macOS | Homebrew GCC for C++, Apple Clang for C and Objective-C | CMake | Metal |

CMake stops with an error when another compiler is selected. Pass `-DTEN_ALLOW_ANY_COMPILER=ON` to try one anyway.

Nothing has to be installed for the shaders: every platform compiles them at run time into a cache, with the DXC
libraries of `Libs/dxc` and the SPIRV-Cross built into the engine. The first start takes longer, while the cache is
filled; F9 recompiles the shaders that changed while the game runs.

## Native Vulkan backend

On Windows and Linux, the default Vulkan selection tries native Vulkan first, then SDL GPU. Other saved
graphics API choices remain in effect. macOS defaults to Metal. Use `backend vulkansdlgpu` to request
SDL GPU or `backend vulkan` to request native Vulkan. The alias `backend vulkan_native` is also accepted.
The display menu lists Vulkan and Vulkan SDL_GPU separately. To build native Vulkan, install an SDK containing
`volk/volk.h`, `volk/volk.c` and `vma/vk_mem_alloc.h` and set `VULKAN_SDK` before starting Visual Studio or
configuring CMake. The native backend uses Vulkan 1.3 dynamic rendering and the existing SPIR-V shaders.
SDL still creates the window and surface. The Vulkan loader and a compatible driver are required at runtime.

Run `TombEngine.exe rhitest vulkan` and `TombEngine.exe rhitest vulkansdlgpu` to compare offscreen images in
`Logs`. Check the device name in the log for `(vulkan_native)` because initialization can fall back to SDL GPU.
A build without the optional headers keeps the other backends available. The native path currently uses a
single graphics queue and conservative pass barriers. For performance comparisons use `nogputiming` on both
backends because native Vulkan does not yet expose per-pass timings.

The native backend uses sparse image binding on discrete GPUs supporting sparse 2D residency, memory priority
and a graphics queue with sparse binding. For RGBA8 texture arrays of at least 256 MiB with mipmaps it keeps
the full-resolution mip and the smaller mips in separate allocations. Both are fully backed. This lets the
driver prioritize smaller mips, geometry and render targets under memory pressure. Unsupported images use
the regular VMA allocation path. Set `TEN_VK_NO_SPARSE=1` before launch to compare the regular path.

Set `TEN_BENCHMARK_NO_CAPTURE=1` to skip automatic gameplay screenshots during timed benchmarks on any
backend. Unset it for image comparisons. Use the same setting for both backends.

## Two project files, one file list

`TombEngine/TombEngine.vcxproj` (Visual Studio) and `CMakeLists.txt` (CMake) list the same sources, headers and
shaders. Work with the one you prefer, then bring the other in line with the scripts of the repository root:

| Windows | Linux and macOS | Direction | What is copied |
|---|---|---|---|
| `GenerateCMakeLists.cmd` | `./GenerateCMakeLists.sh` | Visual Studio to CMake | Everything: files, definitions, include folders, compiler and linker settings |
| `GenerateVcxproj.cmd` | `./GenerateVcxproj.sh` | CMake to Visual Studio | The file lists and the per-file flags |

- **Visual Studio users** add or remove files in Visual Studio as usual, then run `GenerateCMakeLists`.
- **CMake users** edit only these lists in `CMakeLists.txt`, then run `GenerateVcxproj`:

  | List | Contents |
  |---|---|
  | `TEN_SOURCES` | `.cpp` files |
  | `TEN_HEADERS` | `.h` files |
  | `TEN_RESOURCES` | Windows resource files |
  | `TEN_SHADERS` | HLSL files under `TombEngine/Shaders` |
  | `TEN_NO_PCH_SOURCES` | Sources built without the precompiled header `framework.h` |
  | `TEN_NO_WARNING_SOURCES` | Sources built with warnings turned off (third-party code) |

The Visual Studio project stays the reference for the settings: anything else changed in `CMakeLists.txt` is
overwritten by the next `GenerateCMakeLists`. Settings of the Linux and macOS builds that have no Visual Studio
counterpart, such as the dependencies and the link options, are in `Tools/CMake/Dependencies.cmake`.

`GenerateVcxproj` adds new files in alphabetical order to the item group of their type, removes the files no longer
listed and changes nothing else, so running both scripts in a row leaves the project untouched. Commit both files
together.

The scripts need PowerShell: Windows PowerShell 5 or PowerShell 7 on Windows, PowerShell 7 (`pwsh`) on Linux and macOS.
The setup scripts below install it.

## Windows

Requirements: Visual Studio 2022 or later with the *Desktop development with C++* workload.

Open `TombEngine.sln`, select `Debug` or `Release` and build, as described in the [README](README.md).

With CMake instead (CMake 3.25 or later, included in Visual Studio):

```bat
cmake --preset windows
cmake --build --preset windows-release
```

The preset uses the newest Visual Studio installed and writes its solution to `Build/CMake/windows`, which can also be
opened in Visual Studio.

## Linux

Requirements:

```sh
sudo bash Tools/CMake/SetupLinux.sh
```

The script installs GCC, CMake, Ninja, Git, the development packages SDL3 is built with (X11, Wayland, Vulkan, audio,
input methods), the Mesa drivers with `vulkaninfo` and `glxinfo`, and PowerShell 7 for the build events and the
project scripts. It recognizes the distribution by its family, from the `ID` and `ID_LIKE` fields of
`/etc/os-release`, so the distributions based on a supported one work too:

| Family | Package manager | For example | Tested on |
|---|---|---|---|
| Debian | `apt` | Debian, Ubuntu, Linux Mint, Pop!_OS, elementary OS, Zorin OS | Ubuntu 24.04, Debian 13 |
| Fedora / Red Hat | `dnf` | Fedora, RHEL, CentOS Stream, Rocky Linux, AlmaLinux, Oracle Linux | Fedora 45, CentOS Stream 10, Rocky Linux 9 |
| Arch | `pacman` | Arch Linux, Manjaro, EndeavourOS, CachyOS | Arch Linux |
| openSUSE | `zypper` | openSUSE Tumbleweed, openSUSE Leap, SLES | openSUSE Tumbleweed |

On the distributions of the last column the script installs every package and a test program builds with the static
libstdc++. The whole engine was built on Ubuntu 24.04 (GCC 13) and Fedora 45 (GCC 16); the PowerShell build events
were checked on Ubuntu and Arch only.

Notes on the families:

- **Red Hat**: RHEL and its rebuilds keep part of the packages in the CRB and EPEL repositories, which the script
  enables (on RHEL itself, CRB is enabled with `subscription-manager`). RHEL 9 and its rebuilds ship GCC 11, too old
  for the engine: the script installs GCC 14 from the GCC toolsets and prints the `export CXX=...` line to run before
  configuring CMake.
- **Arch**: the script updates the whole system (`pacman -Syu`) before installing, because Arch does not support
  partial upgrades.
- **Older releases**, such as Debian 12 or openSUSE Leap 15, have a GCC older than 13. The script looks for a newer
  one among the installed compilers and prints the `export CXX=...` line; if there is none, the build needs a newer
  release of the distribution.
- **Other distributions**: install the equivalent packages by hand, using the lists of the script as a reference,
  and PowerShell 7 from its [release archive](https://github.com/PowerShell/PowerShell/releases).

Build:

```sh
cmake --preset linux-release
cmake --build --preset linux-release
```

Use `linux-debug` for a debug build. The presets use the `g++` of the `PATH`, or the compiler set in the `CXX`
variable. On the first configuration CMake downloads and builds SDL3, spdlog, lz4 and Lua. BASS, libVLC, discord-rpc
and DXC come as binaries from `Libs`, and the pre-build step copies them next to the executable, so players install
nothing.

The executable is written to `Build/<Config>/Bin/x64/TombEngine`, next to the Windows `TombEngine.exe`: their libraries
have different names, so the two builds share the same `Build` folder. libstdc++ and libgcc are linked statically and
the executable finds its libraries in its own folder, so the `Bin/x64` folder runs on any distribution whose glibc is
at least as new as that of the build machine.

## Linux under WSL (Windows 11)

WSL 2 runs the Linux build with a window, audio and the GPU (Vulkan through the Mesa *dozen* driver over
Direct3D 12). The default Ubuntu distribution of WSL is the one tested and the simplest for the GPU (see below). From a
Windows command prompt, with the repository in `D:\Repositories\TombEngine`:

```bat
wsl -u root --cd /mnt/d/Repositories/TombEngine -- bash Tools/CMake/SetupLinux.sh
wsl --cd /mnt/d/Repositories/TombEngine -- cmake --preset linux-release -B ~/ten-build/linux-release
wsl --cd /mnt/d/Repositories/TombEngine -- cmake --build ~/ten-build/linux-release
```

Keep the CMake folder in the Linux file system (`~/ten-build`), because building in `/mnt/d` is much slower; the
executable is still written to `Build/Release/Bin/x64` of the repository.

To run it with a game folder on drive E:

```bat
wsl --cd /mnt/d/Repositories/TombEngine/Build/Release/Bin/x64 -- ./TombEngine gamedir /mnt/e/MyGame
```

From Git Bash, prefix the `wsl` commands with `MSYS_NO_PATHCONV=1`, or the Linux paths are turned into Windows ones.

### GPU under WSL

WSL has no Linux GPU driver of its own: Mesa translates Vulkan (*dozen* driver) and OpenGL (*d3d12* driver) into
Direct3D 12 calls, which the Windows driver executes. What to install:

On Windows:

- WSL 2 with WSLg, up to date: run `wsl --update`, then check that `wsl --version` lists a WSLg version.
- The current driver of every GPU of the computer, from NVIDIA, AMD or Intel. WSL gets the GPU through it, with the
  libraries Windows places in `/usr/lib/wsl/lib`.

In WSL:

- The Mesa drivers: `mesa-vulkan-drivers` (Vulkan) and `libgl1-mesa-dri` (OpenGL), with `vulkan-tools` and
  `mesa-utils` for the checks below. `Tools/CMake/SetupLinux.sh` installs them.
- A Mesa build that includes *dozen*. Ubuntu and Debian build Mesa without it, so on Ubuntu, and the distributions
  based on it, `SetupLinux.sh` adds the [kisak-mesa PPA](https://launchpad.net/~kisak/+archive/ubuntu/kisak-mesa)
  under WSL; this setup was tested with its Mesa 26.2. By hand:

  ```sh
  sudo add-apt-repository ppa:kisak/kisak-mesa
  sudo apt update && sudo apt upgrade
  ```

  Without *dozen*, Vulkan finds only the CPU (`llvmpipe`), while OpenGL still runs on the GPU through *d3d12*: start
  the engine with `backend opengl`.

- Do not install the Linux drivers of NVIDIA or AMD inside WSL, nor CUDA packages that bring them: they replace the
  libraries WSL uses and disable the GPU.

Check that the GPU is used:

```sh
vulkaninfo --summary | grep -E "deviceName|driverName"
glxinfo -B | grep "renderer string"
```

Vulkan must list `Microsoft Direct3D12 (<GPU name>)` with the `Dozen` driver, and OpenGL `D3D12 (<GPU name>)`. When
only `llvmpipe` appears, the rendering runs on the CPU: update WSL and the Windows driver, then restart WSL with
`wsl --shutdown`.

On computers with two GPUs, Vulkan lists both and the engine picks the dedicated one (the `lowpower` argument picks the
integrated one). OpenGL uses the first adapter of Windows, often the integrated GPU; choose the other one by part of its
name:

```sh
MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA ./TombEngine backend opengl
```

The message `dzn is not a conformant Vulkan implementation, testing use only` is printed by Mesa at every start and is
expected. If Vulkan does not work on a computer, start with `backend opengl`.

## macOS

Requirements: the Xcode command line tools (`xcode-select --install`) and [Homebrew](https://brew.sh/). Then:

```sh
bash Tools/CMake/SetupMacOS.sh
cmake --preset macos-release
cmake --build --preset macos-release
```

The `g++` of Xcode is Clang, so the script installs GCC from Homebrew. CMake uses the newest `g++-NN` found in
`/opt/homebrew/bin` or `/usr/local/bin`; another compiler can be chosen with the `CXX` variable or
`-DCMAKE_CXX_COMPILER`. Apple Clang still builds the C and Objective-C code of SDL3, Lua and lz4.

The macOS build is not tested yet. All the libraries it needs are bundled, DXC included; only discord-rpc is
missing for Apple Silicon, which the engine tolerates (see [Dependencies](#dependencies)).

## Running

A game folder is the content of `Build/<Config>` plus the game data (levels, scripts, audio, videos), as on Windows.
The executable finds the game folder by looking for `Scripts/Gameflow.lua` up to two levels above itself, or takes it
from the command line:

| Argument | Effect |
|---|---|
| `gamedir <folder>` | Game folder |
| `level <file>` | Starts the given level file instead of the title |
| `debug` | Debug mode |
| `backend <vulkan\|d3d12\|dx11\|opengl\|metal>` | Graphics backend for this run, overriding the configuration |
| `compileshaders` | Compiles the shaders of every format into the cache and quits |

| Data | Windows | Linux | macOS |
|---|---|---|---|
| Configuration (`ten.conf`) | `%APPDATA%\TEN\TombEngine` | `~/.local/share/TEN/TombEngine` | `~/Library/Application Support/TombEngine` |
| Saves and logs | Game folder | Game folder | Game folder |
| Shader cache | `Shaders/Cache` of the game folder, or the user folder when that is read-only | Same | Same |

## Dependencies

Nothing has to be installed to build or run the engine besides the compiler and the tools of the setup scripts: every
library either comes as a binary in `Libs`, is compiled from source with the engine, or (on Linux and macOS only) is
downloaded and built by CMake. The pre-build step (`Tools/BuildEvents/PreBuild.ps1`) copies the binaries of the
current platform, and the libVLC `plugins` folder, next to the executable; players need nothing else.

### Prebuilt libraries

Binaries kept in the repository for every platform, under `Libs/<library>/<platform>`, where the platform folder is
`x64`, `x86`, `linux/x86_64`, `linux/aarch64` or `macos`:

| Library | Version | Purpose | Windows x64 / x86 | Linux x86_64 | Linux aarch64 | macOS | Updated with |
|---|---|---|---|---|---|---|---|
| BASS, BASSmix, BASS_FX | 2.4.18, 2.4.13, 2.4.12 | Audio | yes | yes | yes | universal | By hand from [un4seen](https://www.un4seen.com/) |
| libVLC and its plugins | 3.0.23 | Video playback | yes | yes | yes | universal | `UpdateVlcWindows.ps1`, `UpdateVlcLinux.sh`, `UpdateVlcMacOS.sh` |
| DXC (`dxcompiler`, `dxil` on Windows) | 1.8.2502 (Windows, Linux aarch64), Vulkan SDK 1.4.363.1 (Linux x86_64, macOS) | Run-time shader compiler (SPIR-V, DXIL) | yes | yes | yes | universal | `UpdateDxcWindows.ps1`, `UpdateDxcLinux.sh`, `BuildDxcLinux.sh`, `UpdateDxcMacOS.sh` |
| discord-rpc | 3.4.0 | Discord status, optional | yes | yes | yes | x86_64 only | By hand (Windows, macOS), `BuildDiscordRpcLinux.sh` |

The update scripts are in `Tools/Libraries`; each one documents its requirements at the top. Notes:

- **BASS**: keep the three headers in `Libs/bass` and the same release on every platform. The linker warns about
  `.dynsym local symbol` in `libbass_fx.so` on Linux; the warning comes from the library and is harmless.
- **libVLC**: every platform bundles the same plugins, listed in `Libs/vlc/plugins.txt` (MP4, MOV, AVI and MKV
  containers, the common video and audio codecs through FFmpeg, and the outputs the engine renders through). To
  support another format, add its plugin to the list and run the update scripts. Windows and macOS use the VideoLAN
  release packages; Linux uses the libVLC of Debian 12, the same release, with a decoder-only FFmpeg 5.1 built by
  `BuildFfmpegLinux.sh`, which keeps the Linux bundle small. `TestVlcLinux.sh` plays a video with the bundled libVLC.
  The engine points libVLC to the copied `plugins` folder through `VLC_PLUGIN_PATH`.
- **DXC** is loaded at run time, not linked. Stay on 1.8.2502: 1.10.2611 miscompiles the skinning shaders on
  Direct3D 12, so update only after checking skinned meshes there. The Linux x86_64 and macOS libraries come from
  the LunarG Vulkan SDK, which builds the Linux one for glibc 2.34, older than the official DXC release.
  `UpdateDxcMacOS.sh` also runs on Linux: it extracts the library from the SDK installer without a Mac. LunarG has
  no Linux aarch64 SDK, so `BuildDxcLinux.sh` builds that library from the DXC sources, cross-compiling on
  Ubuntu 22.04. The Linux libraries need glibc 2.34 and the libstdc++ of GCC 11 or later on the system.
- **discord-rpc** is loaded at run time from the executable folder, not linked: where the library is missing or
  cannot be loaded, the engine logs a warning and runs without the Discord status. The macOS library is x86_64
  only, so a native Apple Silicon build runs without it until an arm64 or universal build is added (it needs a Mac:
  build discord-rpc 3.4.0 with `CMAKE_OSX_ARCHITECTURES="arm64;x86_64"`). `BuildDiscordRpcLinux.sh` builds the
  Linux aarch64 library, cross-compiling on Ubuntu 22.04.
- **Direct3D 11** shaders are compiled with the `d3dcompiler_47.dll` that every Windows installation has; it is not
  bundled.

### Libraries prebuilt for Windows, built from source elsewhere

On Windows these come as binaries in `Libs`; on Linux and macOS CMake downloads the same release on the first
configuration and builds it (`Tools/CMake/Dependencies.cmake`), so no system package is used:

| Library | Version | Windows files | Linux and macOS |
|---|---|---|---|
| SDL3 | 3.4.18 | `Libs/sdl3/<platform>/SDL3.dll` and import library | Shared library, copied next to the executable |
| Lua | 5.3.5 | `Libs/lua/<platform>/lua53.dll` and import library | Static library |
| spdlog | 1.9.1 | `Libs/spdlog/<platform>/spdlog.lib`, `spdlogd.lib` (static) | Static library |
| lz4 | 1.10.0 | `Libs/lz4/<platform>/liblz4_static.lib`, `liblz4_static_d.lib` | Static library |

When one of them is updated on Windows, update the version in `Tools/CMake/Dependencies.cmake` too, so that every
platform uses the same release; the headers in `Libs` are shared.

### Libraries compiled with the engine

Sources or headers in `Libs`, built as part of the engine on every platform:

| Library | Version | Purpose |
|---|---|---|
| SPIRV-Cross | Vulkan SDK 1.4.363.0 | Translates SPIR-V shaders into GLSL (OpenGL) and MSL (Metal) |
| Dear ImGui | 1.91.8 | Debug interface |
| sol2 | 3.2.3, with one fix from 3.5 | Lua bindings |
| FlatBuffers | 2.0.0, with one fix from 24.3 | Save games and configuration |
| GLM | 1.0.1 | Math |
| stb_image | 2.30 | JPEG decoding |
| srtparser | | Subtitles |
| fixedpoint | | Fixed-point math |

The two fixes are described in [Third-party code](#third-party-code).

### Libraries of the system

Only what every desktop system provides is left to the system: the C library (glibc 2.39 or later for a build made on
Ubuntu 24.04), the graphics drivers (Vulkan, OpenGL, Direct3D, Metal), and the display and audio servers SDL3 talks
to. libstdc++ and libgcc are linked statically on Linux and macOS, so no GCC runtime has to be installed.

## Writing portable code

Every source file is built on every platform, so shared code must compile with both MSVC and GCC and must not depend
on Windows. The rules of [AGENTS.md](AGENTS.md) apply; this section collects what matters for portability.

### Where platform code goes

- Code that talks to the operating system lives in `TombEngine/Specific/Platform`, behind the `ISubsystem` interface
  (`ISubsystem.h`): `WindowsSubsystem`, `LinuxSubsystem` and `MacOSSubsystem` implement it, and the rest of the
  engine reaches it through `g_Platform` (`Specific/EngineMain.h`). To add a platform service, add a method to
  `ISubsystem` and implement it in all three subsystems, even if one of them only returns an empty result.
- The files of a single platform are kept in every project and compile to nothing elsewhere: the whole file is
  wrapped in `#ifdef SDL_PLATFORM_WIN32`, `SDL_PLATFORM_LINUX` or `SDL_PLATFORM_MACOS` (see `WindowsSubsystem.cpp` or
  `Renderer/RHI/Direct3D11/D3D11Device.cpp`). This keeps the file lists of the Visual Studio project and of CMake
  the same on every platform.
- Test the platform with the `SDL_PLATFORM_*` macros of SDL, which `framework.h` includes, rather than `_WIN32`,
  `__linux__` or `__APPLE__`. Test the compiler (`_MSC_VER`, `__GNUC__`) only to work around a compiler, never to
  tell platforms apart.
- Prefer SDL and the C++ standard library to operating system calls: SDL for windows, input, timers, message boxes,
  paths of the executable (`SDL_GetBasePath`) and of the user data (`SDL_GetPrefPath`), and dynamic libraries
  (`SDL_LoadObject`); `std::filesystem`, `std::thread` and `std::chrono` for files, threads and time.

### Types

- Do not use the Windows types (`DWORD`, `BYTE`, `WORD`, `BOOL`, `HRESULT`, `LPCSTR`...) or `byte` outside the
  Windows files; use `int`, `unsigned int`, `unsigned char`, `bool`.
- `long` and `unsigned long` are 32 bits on Windows and 64 bits on Linux and macOS: use `int` or `long long` when the
  size matters, for example in saved or loaded data.
- `wchar_t` is 2 bytes on Windows and 4 bytes elsewhere: keep text in UTF-8 `std::string`, and convert to
  `std::wstring` only right before a Windows call. `ToString` and `ToWString` of `Specific/trutils.h` convert
  between UTF-8 and `wchar_t` on every platform without depending on the C locale.
- `char` is unsigned on ARM (Apple Silicon, Linux on ARM): write `unsigned char` or `signed char` when the sign matters.

### Files and paths

- Linux file systems are case-sensitive: the case of a path must match the file exactly, in `#include` directives
  too (`"Game/Lara/lara.h"` does not find `Game/lara/Lara.h`).
- Write paths with `/`, or build them with `std::filesystem::path` and `operator/`; never with `\`.
- Build paths from UTF-8 with `std::filesystem::u8path`, and pass them to SDL and libraries as UTF-8 strings, so
  that folder names with accents work everywhere.
- Do not assume the game folder is writable or that it is the current folder: take it from `GameDirectory`, and the
  user folder from `SDL_GetPrefPath`.

### Functions, headers and extensions of MSVC

Visual Studio builds the project in its permissive mode and with the Windows SDK always at hand, so code that uses
them compiles on Windows and fails everywhere else. None of the following may appear outside the Windows files:

| Do not use | Use instead |
|---|---|
| `<windows.h>`, `<intrin.h>`, `<conio.h>`, `<io.h>`, `<direct.h>` and the other Windows or MSVC headers | The C++ standard library, SDL, or an `ISubsystem` method |
| `sprintf_s`, `strcpy_s`, `strcat_s`, `fopen_s` and the other `_s` functions | `fmt::format`, `std::string`, `std::ifstream` / `std::ofstream` |
| `_snprintf`, `_vsnprintf`, `_itoa`, `_atoi64`, `_strtoui64` | `fmt::format`, `std::to_string`, `std::stoi` / `std::stoll` / `std::stoull` |
| `_stricmp`, `_strnicmp`, `_strcmpi`, `_wcsicmp`, `_strlwr`, `_strupr` | `SDL_strcasecmp`, `SDL_strncasecmp`, `std::tolower` / `std::toupper` on each character |
| `localtime_s`, `gmtime_s`, `GetLocalTime`, `GetSystemTime` | `std::chrono`, or `SDL_GetCurrentTime` with `SDL_TimeToDateTime` |
| `GetTickCount`, `timeGetTime`, `QueryPerformanceCounter` | `std::chrono::steady_clock`, `SDL_GetTicksNS` |
| `Sleep` | `std::this_thread::sleep_for`, `SDL_Delay` |
| `CreateThread`, `_beginthread`, `CRITICAL_SECTION`, `Interlocked*` | `std::thread`, `std::mutex`, `std::atomic`, `g_Parallel` |
| `OutputDebugString`, `MessageBox` | `TENLog`, `g_Platform->ShowErrorMessage` |
| `LoadLibrary`, `GetProcAddress` | `SDL_LoadObject`, `SDL_LoadFunction` |
| `GetModuleFileName`, `SHGetFolderPath`, `%APPDATA%` | `SDL_GetBasePath`, `SDL_GetPrefPath` |
| `MAX_PATH`, `_MAX_PATH`, `_countof`, `ARRAYSIZE` | `std::filesystem::path`, `std::size` |
| `ZeroMemory`, `RtlZeroMemory`, `CopyMemory` | `= {}` initialization, `std::memset`, `std::memcpy` |
| `__int8`, `__int16`, `__int32`, `__int64`, `DWORD`, `BYTE`, `WORD`, `BOOL`, `UINT` | `char`, `short`, `int`, `long long`, `unsigned int`, `unsigned char`, `bool` |
| `TCHAR`, `_T("...")`, `LPCSTR`, `LPCWSTR`, `L"..."` text | UTF-8 `std::string` and `"..."` literals |
| `__forceinline`, `__declspec(noinline)`, `__declspec(dllexport)`, `__declspec(selectany)` | `inline`, or nothing |
| `__declspec(align(16))` | `alignas(16)` |
| `__super::Method()` | `BaseClass::Method()` |
| `__debugbreak()` | `SDL_TriggerBreakpoint()` |
| `__assume`, `__noop`, `__pragma` | Nothing; write the code without them |
| `__FUNCTION__`, `__FUNCSIG__` | `__func__` |
| `_byteswap_ushort`, `_byteswap_ulong`, `_byteswap_uint64` | `SDL_Swap16`, `SDL_Swap32`, `SDL_Swap64` |
| `_BitScanForward`, `_BitScanReverse`, `__popcnt`, `__lzcnt`, `_rotl` | `SDL_MostSignificantBitIndex32`, a plain loop, or `(x << n) \| (x >> (32 - n))` |
| `__cpuid`, `_xgetbv` | `SDL_HasSSE41`, `SDL_HasAVX2` and the other CPU checks of SDL |
| `_aligned_malloc`, `_aligned_free`, `_alloca` | `std::vector`, `new` of an `alignas` type, `SDL_aligned_alloc` |
| `#pragma comment(lib, ...)` | The link lists of the Visual Studio project and of `Tools/CMake/Dependencies.cmake` |
| `#pragma warning(...)` | Fix the warning; if it comes from a library, wrap the pragma in `#ifdef _MSC_VER` |
| `std::execution` policies | `g_Parallel` (`Specific/Parallel.h`); GCC needs TBB for the policies |
| `for each (... in ...)`, `gcnew`, `property`, `event` and other C++/CLI or C++/CX syntax | Standard C++ |

SSE and AVX intrinsics (`<immintrin.h>`, `_mm_*`) exist only on x86 processors, not on the ARM processors of Apple
Silicon Macs: keep them behind a check of the architecture (`SDL_PLATFORM_*` does not tell it; test
`defined(__x86_64__) || defined(_M_X64)`) with a plain C++ version for the other processors, or let the compiler
vectorize plain loops instead.

### Language rules MSVC does not enforce

MSVC accepts many constructs that the C++ standard forbids, and GCC rejects them. Each of these builds on Windows and
stops the Linux and macOS builds:

- **Extra qualification**: a member declared with its class name inside the class, such as `void Foo::Bar();` in the
  declaration of `Foo`, must be `void Bar();`.
- **Incomplete types**: `std::vector<T>`, `std::unique_ptr<T>` members with an inline destructor, `sizeof(T)` and
  similar uses need the full definition of `T`, not only `struct T;`. Include the header of `T`.
- **Enums declared before their definition**: an old-style `enum` needs its underlying type to be declared ahead
  (`enum RoomEnvFlags : int;`, then `enum RoomEnvFlags : int { ... };`); otherwise include the header.
- **Temporaries**: the address of a temporary (`&FromVector3(...)`) and a non-`const` reference bound to a temporary
  (`Vector3& v = GetVector();`, or a temporary passed to a `Vector3&` parameter) are errors. Store the value in a
  variable, or take a `const` reference.
- **String literals** are `const char[]`: `char* name = "text";` must be `const char* name = "text";`.
- **Functional casts of types made of several words**, such as `unsigned char(x)` or `long long(x)`, are errors; use
  the C-style cast `(unsigned char)x` that [AGENTS.md](AGENTS.md) asks for anyway.
- **Templates are checked twice**: GCC checks the body of a template when it is defined, not only when it is used.
  Code in a template must be valid for any type:
  - Names from a base class that depends on a template parameter need `this->` (`this->_items`) or
    `Base<T>::_items`.
  - Dependent types need `typename` (`typename T::ValueType`) and dependent template calls need `template`
    (`object.template Get<int>()`).
  - A template that can never compile, such as one calling a member that does not exist, is an error even if nothing
    uses it (GCC 14 and later).
- **Explicit specializations** of member templates (`template <> void Foo::Bar<int>()`) must be written at namespace
  scope, outside the class.
- **Pointers to member functions** must be written `&Class::Method`; `&Method` and `&this->Method` are errors.
- **Missing `return`**: a non-`void` function that can end without `return` is only a warning, but GCC assumes that
  end can never be reached and, with optimizations, the program crashes or does something else there. Treat the
  warning as an error.
- **Variadic macros**: MSVC removes the comma before an empty `__VA_ARGS__`, GCC does not. Write `##__VA_ARGS__`, or
  avoid macros in favor of functions.
- **Overloads on `long`**: `long` is the same size as `int` on Windows and as `long long` elsewhere, so overloads such
  as `Foo(int)` / `Foo(long)` or `Foo(long)` / `Foo(long long)` resolve differently. Use `int` and `long long` only.
- **Missing includes**: the MSVC standard headers include each other more than the GCC ones. Include what you use:
  `<cstring>` for `std::memcpy`, `<algorithm>` for `std::sort`, `<cmath>` for `std::floor`, `<numeric>` for
  `std::accumulate`, `<cstdint>` for the fixed-size types of external interfaces.
- **`#pragma once`** belongs in headers only; in a `.cpp` file GCC warns about it.

### Behavior that differs between platforms

Some code compiles everywhere but behaves differently, because the standard leaves the result to the implementation
or because the code relies on undefined behavior that happens to work with MSVC:

- **Sorting**: the comparator of `std::sort` must be a strict weak ordering (`a < b`, never `a <= b`, and the same
  answer every time for the same pair). With a wrong comparator, libstdc++ can read outside the array and crash.
- **Iteration order** of `std::unordered_map` and `std::unordered_set` differs between standard libraries; so does
  `pairs()` in Lua. Sort the keys when the order matters, for example for saved data or for anything that must be
  identical on every platform.
- **Random numbers**: `std::uniform_int_distribution`, `std::uniform_real_distribution` and `std::rand` give
  different sequences with each standard library. Use the functions of `Math/Random.h` when results must match.
- **Floating point**: GCC Release builds use `-ffast-math`, MSVC uses its own optimizations. Results may differ in the
  last bits: compare with a tolerance, never with `==`, and do not rely on NaN or infinity tests after fast math.
- **Type punning**: reading a `float` through an `int*` (or any other unrelated pointer type) breaks the aliasing
  rules that GCC optimizes on. Copy the bytes with `std::memcpy` instead.
- **Uninitialized variables and signed overflow** are undefined behavior; GCC optimizes around them more aggressively
  than MSVC. Initialize every variable, and use unsigned types for values that are meant to wrap around.
- **Evaluation order** of function arguments is unspecified: do not call two functions with side effects, such as two
  reads from the same file, in the arguments of the same call.
- **Text and paths**: `std::filesystem::path::string()` converts to the ANSI code page on Windows. Use
  `u8string()` / `u8path` to keep UTF-8 on every platform.
- **`sizeof`**: `long`, `long double`, `wchar_t` and `size_t` (on 32-bit Windows) differ between platforms. Do not
  write them to files or network data; use types of a fixed size there.

### Third-party code

Library code compiled into the engine (for example SPIRV-Cross) is listed in `TEN_NO_WARNING_SOURCES` and, when it
does not use `framework.h`, in `TEN_NO_PCH_SOURCES`, so its warnings and the precompiled header do not get in the
way. Do not change the sources of a library to make it build; fix its configuration with defines around its include
instead, as `TextureLoader.cpp` does for stb_image and `ShaderCompiler.cpp` for the DXC headers.

The only exception is a fix the library itself published in a later release, when updating the whole library is not
practical. Two are applied, both for GCC 14 and later, which reject template code that can never compile even when it
is not used:

- `Libs/sol/sol.hpp`: `sol::optional<T&>::emplace`, from sol2 3.5.
- `Libs/flatbuffers/stl_emulation.h`: `flatbuffers::span::operator=`, from flatbuffers 24.3.

When one of these libraries is updated, check that the new release contains the fix.

### Checking a change

Build the change on Windows and with GCC before committing. On Windows, the Linux build under WSL is the quickest way:

```bat
wsl --cd /mnt/d/Repositories/TombEngine -- cmake --build ~/ten-build/linux-release
```

If the change adds or removes files, update the other project file with `GenerateCMakeLists` or `GenerateVcxproj`
first, and commit both project files with the change.
