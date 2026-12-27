# NFSIISE

![Screenshot](https://raw.githubusercontent.com/zaps166/GitHubCommonContents/master/Screenshots/NFSIISE.png)

Cross-platform wrapper for Need For Speed™ II SE with OpenGL 2.0 / OpenGL ES 2.0 rendering and TCP multiplayer.

The wrapper is written in C++20 and uses SDL3; its source is located in
`src/`. The original 32-bit game code is ported to portable C++ for 32/64-bit
little-endian CPUs and regenerated from `src/asm/NFS2SE.asm` by
`src/tools/nfs_asm_to_cpp.py` during the build.

## Requirements

- CMake 3.16 or newer and Ninja (the examples below use the Ninja generator)
- A C++20 compiler (Clang/GCC on Linux; Apple Clang on macOS; MinGW-w64 on Windows)
- SDL3 3.4 development package with CMake config files
- Python 3 (used at build time to generate `src/game/NFS2SE.cpp`)
- Git submodules: `src/asm` and `src/third_party/toml++`

Initialize submodules after cloning:

```sh
git submodule update --init src/asm src/third_party/toml++
```

## Build

Build a release binary on Linux from the repository root:

```sh
cmake -S src -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
```

The resulting Linux binary is `build/release/nfs2se`. On macOS, build natively
with Apple Clang and an SDL3 3.4 CMake package using the same commands.

For Windows, cross-compile with the MinGW-w64 toolchain:

```sh
cmake -S src -B build/windows-release -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$PWD/src/cmake/toolchains/mingw64.cmake"
cmake --build build/windows-release
```

The resulting Windows binary is `build/windows-release/nfs2se.exe`. Use
`src/cmake/toolchains/mingw32.cmake` instead of `mingw64.cmake` for a 32-bit
Windows build (in a separate build directory if needed).

For Android (API 25 / Android 7.1 or newer), install Android SDK platform 36,
build-tools 35.0.0, NDK 27.3.13750724 and SDK CMake 3.31.6. Copy the SDL3 3.4
`.aar` from the SDL3 3.4 Android archive into `src/Android/app/libs/`, set
`ANDROID_HOME` and `JAVA_HOME` (JDK 17+), then build with Gradle:

```sh
cd src/Android
./gradlew assembleRelease
```

The installable APK is
`src/Android/app/build/outputs/apk/release/app-release.apk` (arm64-v8a and
armeabi-v7a).

## Run

Copy the `fedata` and `gamedata` directories from the Need For Speed™ II SE
CD-ROM (the game data is not included in this repository) into the
`Need For Speed II SE/` directory. This directory already contains the
required text files (`text.eng`, `text.fre`, `text.ger`, `text.ita`,
`text.spa`, `text.swe`). Run `nfs2se` (or `nfs2se.exe` on Windows) with the
current directory containing:

- `fedata/pc/`
- `gamedata/`
- `text.eng`, `text.fre`, `text.ger`, `text.ita`, `text.spa`, `text.swe`

Use the bundled `text.*` files from this repository, not the original ones
from the CD-ROM, because the bundled files have been modified for this port.

The wrapper resolves existing path components case-insensitively; if multiple
case variants match, it shows an error and exits. `open_config.bat` in
`Need For Speed II SE/` opens the Windows configuration file in Notepad.

On Android, long-press the app icon and use the **Import game data** shortcut
to select a ZIP file containing `fedata/` and `gamedata/`; the required `text.*`
files are bundled in the APK.

The Android back button acts as `Escape`. Configuration and saves are stored in
the app's private storage.

## Configuration

Configuration is stored in TOML v1 and is created with defaults on first run:

- Linux/macOS: `~/.nfs2se/nfs2se.toml`
- Windows: `%APPDATA%\nfs2se\nfs2se.toml`
- Android: app private storage

The available options are described in comments in the generated TOML file.
There are no command-line or environment-variable configuration overrides.

## Features and status

- Native C++ port for 32/64-bit little-endian CPUs, with the Win32/Glide
  wrapper replaced by C++20 and SDL3.
- Shader-based Glide renderer over OpenGL 2.0 or OpenGL ES 2.0, with native
  non-power-of-two texture dimensions (no downscaling/resampling) and palette
  support.
- Cockpit view.
- Night-mode cheat (hold `N` while loading a race).
- In-game "level of detail" option in Graphics Options switches between
  maximum detail and the original distance/load-based dynamic LOD mode.
  On slower hardware set it to `original` for better performance.
- Keyboard, mouse, game controller with force feedback, touch input and TCP network
  play. Serial/modem and IPX legacy paths were removed.
- Language selection for the six original game languages.
- In-game "display mode" option in Graphics Options switches between integer
  scaling (640x480), bilinear scaling (640x480), 4:3 aspect fit and the default
  any-aspect mode (3D fills the window with preserved proportions, menus stay
  4:3 with the pause menu as a centered overlay, cockpit/HUD keep proportions
  and HUD panel backgrounds stretch to the window edges).

## Function keys in-game

- `F1` — toggle rain
- `F4` — toggle horizon
- `F5` — toggle HUD (player 1)
- `F6` — toggle HUD (player 2)
- `F7` — toggle mirror
- `F8` — toggle music
- `F9` — toggle sound effects
- `F10` — brightness
- `F11` — reset car (player 1)
- `F12` — reset car (player 2)

## License

The wrapper source code is covered by the repository `LICENSE` (MIT).
Generated game code and third-party components remain subject to their own
respective rights and licenses; Need For Speed™ II SE is a trademark of
Electronic Arts.
