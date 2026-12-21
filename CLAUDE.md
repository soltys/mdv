# mdv: notes for working on the code

mdv is a fast native Markdown viewer for Windows with an embedded Neovim
editor pane, written in C11 on SDL3. Start with
[docs/architecture.md](docs/architecture.md) (threads, data flow, why things
are the way they are) and [docs/source-layout.md](docs/source-layout.md)
(which file does what).

## Rules

- Commit straight to `main`. No pull requests.
- Dependencies come through CMake FetchContent, SHA256-pinned release
  tarballs where one exists (`cmake/Dependencies.cmake`, `cmake/Fonts.cmake`,
  `cmake/Grammars.cmake`). Never git submodules.
- Windows is the main target, built with MSVC (preset `vs2026`). Linux
  desktops are supported too (preset `linux-release`, GCC/Clang, X11 and
  Wayland); `linux` / `linux-asan` are display-less builds for checks and
  tests. Do not add features that work only on Linux.
- Do not measure or benchmark startup time; the maintainer does that on
  Windows. Write code that is obviously cheap and push slow work to worker
  threads so the window appears first.
- Tests run through CTest only. Do not add shell or PowerShell scripts that
  run tests; add a CTest test in `tests/CMakeLists.txt` instead.

## Build and test

Windows (Visual Studio 2026):

```
cmake --workflow --preset test        # configure, build Release, run ctest
```

Linux, in a container or WSL (needs CMake >= 4, Ninja, a C compiler):

```
cmake --preset linux && cmake --build build/linux && ctest --preset linux
cmake --workflow --preset linux-asan  # the same with ASan + UBSan
cmake --workflow --preset linux-release  # the desktop app (X11/Wayland headers, docs/building.md#linux)
```

Test labels (`ctest --preset linux -L unit`):

| Label | What | Where |
| --- | --- | --- |
| `unit` | Pure functions: slugs, regex, links, msgpack, text, html, Mermaid parse, CLI, keymap | `tests/unit/test_*.c` (add the name to `MDV_UNIT_TESTS`) |
| `parse` | Document dump of each `tests/parse/cases/*.md` compared with its `.txt` | `tests/parse/` |
| `render` | `mdv --png` of `tests/render/cases/*.md` compared with `tests/render/golden/*.png` | `tests/render/` |
| `fuzz` | Replays parse cases and `tests/fuzz/corpus/*` through the fuzz targets | `tests/fuzz/` (libFuzzer with `-DMDV_FUZZ=ON` and Clang) |
| `app` | Whole app in the SDL offscreen driver: tabs, help, search, zoom, theme, history, close | `tests/app/app_test.c` (not on Windows) |

When a parse or render change is intended, regenerate the goldens with
`MDV_UPDATE_GOLDEN=1 ctest --preset linux -L "parse|render"`, then look at
the diff (`git diff`, and open the PNGs) before committing. A failing render
test writes `*.diff.png` next to the actual picture in the build folder.
Render goldens come from the Linux software renderer; Windows may differ
slightly.

`mdv --png FILE -o out.png` is the quickest way to see how something
renders, in any build.

Windows-only code (`platform_win32.c`, `chrome.c`, `userpath.c`, `#ifdef
_WIN32` parts) cannot run on Linux. The Linux desktop app can be run in a
container under Xvfb (`Xvfb :99 &`, `DISPLAY=:99 MDV_NO_DETACH=1
build/linux-release/mdv FILE`, screenshots with ImageMagick `import`). At least syntax-check it with
mingw-w64 (`apt install gcc-mingw-w64-x86-64`), for example:

```
D=build/linux/_deps
x86_64-w64-mingw32-gcc -std=c11 -fsyntax-only -DMDV_VERSION='"0"' $(printf -- '-I%s ' src/*/) \
  -Ibuild/linux/generated -I$D/sdl3-src/include -I$D/sdl3_ttf-src/include \
  -I$D/sdl3_image-src/include -I$D/tree_sitter-src/include \
  -I$D/sdl3_ttf-src/external/harfbuzz/src \
  -I$D/sdl3_ttf-src/external/freetype/include -I$D/zstd-src/lib \
  src/platform/platform_win32.c src/view/chrome.c
```

and say plainly what was not run on Windows.

## Where things go

Source is grouped by layer: `src/app`, `src/view`, `src/editor`,
`src/document`, `src/diagrams`, `src/render`, `src/platform` (see
[docs/architecture.md](docs/architecture.md#layers)). A new file goes in its
layer's folder (CMake picks up every .c / .h there); headers are included by
name only. `CMakeLists.txt` is the overview (options, targets); the details
live in `cmake/*.cmake`, listed at its top.

- Key bindings: one table in `src/app/keymap.c`. A binding there feeds the
  key handler, the F1 help and `mdv --help`; `tests/unit/test_keymap.c`
  checks that every bound action is documented and that no two bindings
  clash. New actions go in the `Action` enum (`keymap.h`) and
  `action_run()` (`actions.c`).
- Operating system calls go behind `src/platform/platform.h` (Win32 side in
  `platform_win32.c`, development stubs in `platform_posix.c`), not as
  `#ifdef _WIN32` in feature code.
- Parsing: `document.c` builds blocks and spans; `html.c` holds pure HTML
  helpers, `autolink.c` the GFM autolinks, `highlight.c` code colouring.
- Preview: `view.c` lays out and scrolls, `view_draw.c` draws,
  `view_select.c` selects and searches, `view_copy.c` builds rich copy.
- The app: `app.c` owns the global `App app` and the main loop; input,
  actions, tabs, loader, navigation, editor pane, search, help and overlays
  each have their own file (see the comment at the top of `app.h`).

When a user-visible feature or shortcut changes, update together:
`src/app/keymap.c` (if it is a key), `src/app/cli.c` (`HELP_HEAD` / `HELP_TAIL` for
options), `README.md`, `docs/features.md` and `skills/mdv/SKILL.md`.
