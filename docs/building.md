# Building mdv from source

Requires **CMake 4.0 or newer** and **Visual Studio 2026** (workload
"Desktop development with C++"). All dependencies are downloaded by CMake
`FetchContent` during configure, so the first configure takes a while.

Everything is driven by `CMakePresets.json`. The quickest way is the default
workflow, which configures with the `Visual Studio 18 2026` generator (x64)
and builds Release:

```bat
cmake --workflow --preset default
build\vs2026\Release\mdv.exe README.md
```

Or step by step:

```bat
cmake --preset vs2026
cmake --build --preset release      :: or: --preset debug
```

The build presets compile in parallel: MSBuild builds projects side by side
(`CMAKE_BUILD_PARALLEL_LEVEL` = number of processors) and `/MP` compiles the
files of each project in parallel (`-DMDV_PARALLEL_COMPILE=OFF` turns `/MP`
off; Ninja is parallel anyway).

`build\vs2026\mdv.sln` can also be opened in Visual Studio, or open the folder
directly and pick a preset there.

For Ninja builds, run from a *Developer Command Prompt for VS 2026*:

```bat
cmake --preset ninja-release
cmake --build --preset ninja-release
build\ninja-release\mdv.exe README.md
```

| Configure preset | Generator | Output |
| --- | --- | --- |
| `vs2026` (default) | Visual Studio 18 2026, x64 | `build/vs2026/<Config>/mdv.exe` |
| `ninja-release` | Ninja, MSVC `cl` | `build/ninja-release/mdv.exe` |
| `ninja-debug` | Ninja, MSVC `cl` | `build/ninja-debug/mdv.exe` |

The output folder holds mdv.exe only. Everything else the build produces
(dependency libraries, PDBs, pixelart.exe) goes to `artifacts/` next to it,
e.g. `build/vs2026/artifacts/Release`.

## Linux

mdv also runs on Linux desktops (X11 and Wayland). The `linux-release`
preset builds the same single, self-contained program: fonts, the Neovim
config and the icon are embedded (with `.incbin`), and X11, Wayland,
libdecor, D-Bus and libcurl are loaded at run time, so the binary needs
nothing but glibc. Needs CMake 4, Ninja, GCC or Clang and the window system
headers. Debian / Ubuntu:

```sh
sudo apt install build-essential cmake ninja-build git libx11-dev libxext-dev \
    libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev \
    libxtst-dev libxkbcommon-dev libwayland-dev wayland-protocols \
    libdecor-0-dev libegl-dev libgl-dev libdbus-1-dev libibus-1.0-dev
```

Fedora:

```sh
sudo dnf install gcc gcc-c++ cmake ninja-build git libX11-devel libXext-devel \
    libXrandr-devel libXcursor-devel libXi-devel libXScrnSaver-devel \
    libXfixes-devel libXtst-devel libxkbcommon-devel wayland-devel \
    wayland-protocols-devel libdecor-devel mesa-libEGL-devel \
    mesa-libGL-devel dbus-devel ibus-devel
```

Then, on either:

```sh
cmake --version          # needs 4.0 or newer; else: pip install --user 'cmake>=4'
cmake --workflow --preset linux-release      # configure, build, test
build/linux-release/mdv README.md
```

Install it for your user (binary, desktop entry for menus and *Open with*
on Markdown files, icons):

```sh
cmake --preset linux-release -DCMAKE_INSTALL_PREFIX=$HOME/.local
cmake --build --preset linux-install
```

What is different from Windows:

* The window keeps the desktop's own title bar (no custom chrome, no path
  in the bar; F2 still copies it).
* Text is grayscale antialiased (no subpixel text).
* No Notepad editor: the editor pane needs Neovim 0.12+ on `PATH`.
* `file.cs#L45` links open Neovim in `$TERMINAL`, else the first terminal
  found (`x-terminal-emulator`, kitty, foot, alacritty, wezterm, ghostty,
  gnome-terminal, Ptyxis (Fedora's default), konsole, xterm, ...).
* Neovim: `sudo dnf install neovim` / `apt install neovim` if the
  distribution has 0.12 or newer, else the release tarball from
  [neovim.io](https://neovim.io).
* Remote images are downloaded with the system's libcurl
  (`libcurl.so.4`); without it they show their alt text.
* Settings are in `~/.config/mdv/settings.ini` (`$XDG_CONFIG_HOME`), the
  Neovim config in `~/.local/share/mdv/init.lua`.
* Started from a terminal, mdv gives the prompt back at once (it forks into
  its own session), like on Windows. `MDV_NO_DETACH=1`, or redirecting
  stderr, keeps it attached.
* `--path-add` / `--path-remove` are Windows-only.

## Tests

The tests run through CTest. On Windows:

```bat
cmake --workflow --preset test
```

builds Release with the `vs2026` preset and runs `ctest --preset default`
(unit, parse, render and fuzz-replay tests). On Linux the `linux` and
`linux-asan` presets are quick Debug builds without a window system (they
work in containers and WSL with no display) that also run the whole-app
test in SDL's offscreen driver; `linux-release` runs the same tests:

```sh
cmake --workflow --preset linux        # or linux-asan (ASan + UBSan)
```

`MDV_UPDATE_GOLDEN=1` rewrites the expected parse dumps and render pictures;
`-DMDV_BUILD_TESTS=OFF` leaves the tests out. Details in
[architecture.md](architecture.md#tests) and `CLAUDE.md`.

## Installing a build

mdv.exe is self-contained, so installing copies that one file. The default
location is a folder meant to be on `PATH`, the first of:

1. the `PATH_APPS` environment variable, if set;
2. `%USERPROFILE%\Documents\PathApps`, if that folder exists;
3. `%USERPROFILE%\PathApps`.

Put that folder on `PATH` once and every app installed there runs from
anywhere. The default is picked when configuring, so re-run
`cmake --preset vs2026` after changing `PATH_APPS`.

```bat
cmake --preset vs2026
cmake --build --preset install
:: or another location:
cmake --install build\vs2026 --config Release --prefix C:\Tools\mdv
```

Changing `CMAKE_INSTALL_PREFIX` when configuring also changes the default.

## Windows installer

`mdv-<version>-setup.exe` is made by CPack with NSIS 3 (`winget install
NSIS.NSIS`):

```bat
cmake --workflow --preset installer   :: configure, build Release, package
:: or, after a Release build:
cpack --preset nsis
```

The result lands in `build\vs2026`. It installs for the current user only
(no administrator rights) into `%LOCALAPPDATA%\soltys\mdv` by default, and
offers: mdv on `PATH`, Start menu and desktop shortcuts, mdv in *Open with* for
`.md` / `.markdown` files, and, when GitHub Copilot is found (`~\.copilot`,
Copilot CLI on `PATH` or the VS Code extension), the [mdv skill](../skills/mdv/SKILL.md)
in `~\.copilot\skills\mdv`, which tells Copilot to show Markdown in mdv.
Uninstall from Settings > Apps.

The PATH entry is written by mdv.exe itself (`mdv --path-add`, and
`--path-remove` on uninstall; `src/platform/userpath.c`), because NSIS strings stop at
1024 characters and longer PATHs used to be skipped. A portable copy can use
the same options. The installer also cleans up older installs: the pre-rename
`md` (in `%LOCALAPPDATA%\Programs\md`, via its own uninstaller) and an mdv in
another folder, such as the old default `%LOCALAPPDATA%\Programs\mdv`.

Silent install: `mdv-<version>-setup.exe /S
[/D=<folder>]` (keeps the choices of the last install).

winget package `soltys.mdv` (once it is in winget-pkgs: `winget install
soltys.mdv`): manifests, submission and the automatic updates are in
[winget.md](winget.md).

The installer has mdv's own look (the dark or light theme Windows apps use,
Open Sans, mdv's icon); its script is `cmake/nsis/NSIS.template.in` and the UI
`cmake/nsis/mdv_ui.nsh`. Only mdv's install component goes in, so the fetched
pixelart tool does not.

## Version

The version is set in one place: `project(mdv VERSION x.y.z)` in
`CMakeLists.txt`. Everything else follows from it: `mdv --version`, the F1
help, the exe's file properties, the installer and its file name, the CI
release. Between releases mdv also reports the git build number (commits on
`HEAD`) and commit, e.g. `0.7.4+3.gfae9e9b` (`.dirty` with uncommitted
changes); the build number is the fourth part of the Windows file version.
`cmake/VersionInfo.cmake` writes that into `generated/version_info.h` on
every build, but only rewrites it after a commit, so nothing else rebuilds.
A commit tagged `v<version>`, or a build with `-DMDV_RELEASE=ON`, reports the
plain version.

## CI and releases

`.github/workflows/ci.yml` builds mdv.exe and the installer with MSVC on a
`windows-2025` runner (Visual Studio 2026) with a parallel build, checks `mdv --version`, and keeps
both as the run's artifacts. It runs only when started by hand: Actions > CI >
Run workflow. To release, bump the version in `project()`, push, and run the
workflow on `main` with *github_release* ticked: it publishes GitHub release
`v<version>` with the installer, its SHA-256 and the portable mdv.exe (skipped
when that tag already exists). Tick *winget* (on its own or together with
*github_release*) to have [Komac](https://github.com/russellbanks/Komac) open
the pull request for that release in microsoft/winget-pkgs (needs the
`KOMAC_TOKEN` secret); see [winget.md](winget.md). *winget* alone needs
`v<version>` to be released already (the run fails early otherwise).
