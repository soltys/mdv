![mdv](art/png/mdv-icon@8x.png)

# mdv

![PICO-8 palette](art/png/palette-strip@16x.png)

**A Markdown viewer/editor for Windows built for the fastest possible cold start.**

* C11, compiled with MSVC only, built with CMake
* SDL3 + SDL3_ttf (FreeType, HarfBuzz 14 with its raster library, plutosvg) + SDL3_image for rendering
* tree-sitter + tree-sitter-markdown for parsing
* Open Sans (Regular, Italic, SemiBold, Bold, Bold Italic, Light; UI and
  sans-serif text), Source Serif 4 (Regular, Italic, Semibold, Bold, Bold
  Italic; default body font), Roboto Mono
  Nerd Font (Regular, Italic, Bold, Bold Italic; editor and code), Noto Color
  Emoji and Noto Sans Math / Symbols 2 (arrows, math, check marks) embedded in
  the executable
* Ships as a single `mdv.exe`: every dependency and the C runtime are linked
  statically, fonts and grammar tables are zstd-compressed Win32 resources
  unpacked on worker threads when first needed

## ![](art/png/hammer@3x.png) Building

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

### Installing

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

### Windows installer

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
Copilot CLI on `PATH` or the VS Code extension), the [mdv skill](skills/mdv/SKILL.md)
in `~\.copilot\skills\mdv`, which tells Copilot to show Markdown in mdv.
Uninstall from Settings > Apps. Silent install: `mdv-<version>-setup.exe /S
[/D=<folder>]` (keeps the choices of the last install).

winget package `soltys.mdv` (once it is in winget-pkgs: `winget install
soltys.mdv`): manifests, submission and the automatic updates are in
[docs/winget.md](docs/winget.md).

The installer has mdv's own look (the dark or light theme Windows apps use,
Open Sans, mdv's icon); its script is `cmake/nsis/NSIS.template.in` and the UI
`cmake/nsis/mdv_ui.nsh`. Only mdv's install component goes in, so the fetched
pixelart tool does not.

### Version

The version is set in one place: `project(mdv VERSION x.y.z)` in
`CMakeLists.txt`. Everything else follows from it: `mdv --version`, the F1
help, the exe's file properties, the installer and its file name, the CI
release. Between releases mdv also reports the git build number (commits on
`HEAD`) and commit, e.g. `0.2.0+51.gc9c4d40` (`.dirty` with uncommitted
changes); the build number is the fourth part of the Windows file version.
`cmake/VersionInfo.cmake` writes that into `generated/version_info.h` on
every build, but only rewrites it after a commit, so nothing else rebuilds.
A commit tagged `v<version>`, or a build with `-DMDV_RELEASE=ON`, reports the
plain version.

### CI and releases

`.github/workflows/ci.yml` builds mdv.exe and the installer with MSVC on a
`windows-2025` runner (Visual Studio 2026) with a parallel build, checks `mdv --version`, and keeps
both as the run's artifacts. It runs only when started by hand: Actions > CI >
Run workflow. To release, bump the version in `project()`, push, and run the
workflow on `main` with *release* ticked: it publishes GitHub release
`v<version>` with the installer, its SHA-256 and the portable mdv.exe (skipped
when that tag already exists).

## ![](art/png/keyboard@3x.png) Usage

```
mdv.exe file.md          # viewer only
mdv.exe a.md b.md        # several files, one tab each (docs\*.md works too)
mdv.exe -e file.md       # editor open from the start (also --edit)
mdv.exe --dark file.md   # force the dark theme (--light, -d, -l, --theme=system)
mdv.exe --sans file.md   # text in Open Sans (default Source Serif 4; --font=serif|sans)
mdv.exe --png file.md    # save file.png, no window (-o out.png, --width, --scale)
mdv.exe --help           # every option and shortcut (also -h, /?)
mdv.exe --version        # version from CMakeLists.txt project(), build number, commit (also -V)
```

mdv.exe is a console program whose manifest asks Windows for no console window
(`consoleAllocationPolicy` detached), so cmd and PowerShell wait for `--png`,
`--help` and `--version` and print their output before the next prompt (or to
a file / pipe when redirected: `mdv --help | more`); without a console they
show a message box. Opening a file from a shell restarts mdv detached from the
console, so the prompt comes back right away while the window stays open. The
version is also in the exe's file properties.

mdv opens as a **viewer**: just the rendered Markdown. Press Ctrl+Shift+S (or
start mdv with `-e`) to start Neovim and bring it in beside the preview. Neovim is only launched when
you first ask for the editor, so a plain view never runs it. The preview
follows the buffer as you type, and scrolling stays in sync both ways: scroll
the editor and the preview follows, scroll the preview and the editor follows.

mdv needs Neovim 0.12 or newer, because its config installs plugins with the
built-in `vim.pack`. Before attaching, it asks the fresh `nvim --embed` for
its version over RPC (`nvim_get_api_info`, answered before any config is
sourced, so no second process); an older Neovim is stopped again and mdv
tells you which version it found.

Without Neovim (not installed, too old, or it fails to start) mdv uses a
**Notepad-style editor** in the same place instead: the Windows rich edit
control in plain-text mode (what Windows 11's Notepad is built on) as a child
of mdv's window, in Roboto Mono and the preview's colours. It works like
Notepad (no wrapping, multi-level undo, Ctrl+S saves, keeping the file's
line ends and BOM), the preview follows as you type and scrolling stays in
sync. mdv's own shortcuts still work while it has focus. Each tab keeps its
unsaved text, and closing mdv asks whether to save it. Start mdv with
`--notepad` to use it even with Neovim installed.
Select text in the preview with the mouse (or Ctrl+A) and press Ctrl+C to copy
it as rich text (Ctrl+Shift+C for plain text). Code blocks get a copy button in
their top-right corner when the mouse is over them, and the Aa button in the
title bar switches the text between Source Serif 4 (the default) and Open Sans
(same as F7); the sun / moon button next to it switches the theme (F8). mdv
remembers the theme, font, zoom, text size, split orientation, editor side
and window place between runs, in `%LOCALAPPDATA%\soltys\mdv\settings.ini`
(next to mdv.exe in a default install). When the file changes on disk (another editor, git, a script),
the preview reloads by itself and keeps its place. Without `nvim` 0.12+ on `PATH` (and where the Notepad-style editor is not
available), mdv stays a viewer and says why when you ask for the editor.

Several files open in **tabs**: give more than one on the command line, pick
several in the open dialog, drop several on the window, or Ctrl+click (middle
click) a link to another Markdown file. The tab strip appears under the title
bar once a second file is open, so a single file looks as before. Only the
first file is read before the window shows; the others are read in the
background afterwards. Each tab keeps its own scroll position and back /
forward history. With the editor, all tabs share one Neovim: each tab is a
buffer, and switching tabs switches the buffer.

See [docs/features.md](docs/features.md) for a tour of everything mdv renders;
open it in mdv to try it out.

| Key | Action |
| --- | --- |
| F1 | Show / hide a list of all shortcuts |
| F2 | Copy the full path of the open file |
| F5 | Reload the file from disk (through Neovim when it runs; unsaved edits are kept) |
| F7 | Switch the text between Source Serif 4 (the default) and Open Sans (also `--sans`, or the Aa button) |
| F8 | Switch between the light and dark theme (also `--light` / `--dark`, or the sun / moon button in the title bar) |
| F12 | Save the whole rendered document as a PNG image (same width whatever the window size; `mdv --png` does it without a window) |
| Ctrl+Shift+O | Switch split orientation (side by side / stacked) |
| Ctrl+Shift+S | Split on/off (off = preview only, the default) |
| Ctrl+Shift+X | Swap sides: editor left/right (top/bottom when stacked) |
| Ctrl+Shift+E | Editor only on/off |
| Ctrl+Shift+Tab | Move keyboard focus between editor and preview |
| Ctrl+Shift+T | Outline on/off: the headings in a panel left of the preview; click one to jump there |
| Ctrl+Shift+N | Open files in new tabs (also: drop files on the window) |
| Ctrl+O / Ctrl+Q | Open / quit, when the preview has focus |
| Ctrl+Tab / Ctrl+PgDn, Ctrl+PgUp | Next / previous tab (Ctrl+Shift+Tab is previous too while only one pane is shown) |
| Ctrl+1 ... Ctrl+8, Ctrl+9 | Tab 1 to 8, the last tab (preview focused) |
| Ctrl+Shift+PgUp / Ctrl+Shift+PgDn | Move the tab left / right (or drag it) |
| Ctrl+W, Ctrl+F4 | Close the tab (Ctrl+W when the preview has focus); also the tab's x button or a middle click on it |
| Ctrl+click or middle click a link | Open a Markdown link in a new tab behind the current one |
| Alt+Left / Alt+Right, mouse side buttons | Back / forward after following a link or opening a file |
| Ctrl+A | Select all, when the preview has focus |
| Ctrl+C / Ctrl+Shift+C | Copy the selection as rich text (pastes with headings, lists, links, code colours into Word, Outlook, browsers) / as plain text |
| Click a link | Open it; `#heading` links jump within the file, `other.md#heading` opens there (drag over a link to select its text instead) |
| Click the copy button of a code block | Copy the block's code as plain text (the button shows when the mouse is over the block) |
| PgUp / PgDn / Space / Home / End, wheel | Scroll the preview (the editor follows) |
| Ctrl+wheel, Ctrl+= / Ctrl+- / Ctrl+0 (numpad + / - / 0 too) | Zoom the preview in / out / back to 100% |
| Ctrl+Shift+= / Ctrl+Shift+- / Ctrl+Shift+0 | Preview text size, 10 to 32 px / back to 16 px (remembered) |
| Shift+wheel, horizontal wheel / touchpad | Scroll a code block with long lines sideways (mouse over it) |
| j / k, Ctrl+d / Ctrl+u, Ctrl+b, gg / G | Vim-style scrolling in the preview; counts work (5j, 42G = source line 42) |
| Ctrl+F, / or ?, then n / N or F3 / Shift+F3 | Search the preview forward / backward, then jump between matches (case-insensitive unless the text has a capital); shows "3 of 12" matches and tints them all (Esc clears) |

App shortcuts use Ctrl+Shift so they never clash with AltGr letters on Polish
and other keyboards (AltGr is Ctrl+Alt on Windows) or with Neovim's own keys.
Everything else goes to Neovim. Closing the window sends `:qa` to Neovim, so
unsaved changes are never dropped silently.

### ![](art/png/page@3x.png) Rendering

* Headings, paragraphs, hard/soft line breaks, block quotes (nested), GitHub
  alerts (`> [!NOTE]`, `[!TIP]`, `[!IMPORTANT]`, `[!WARNING]`, `[!CAUTION]`), lists
  (nested, ordered, task lists), horizontal rules
* Bold, italic, strikethrough, inline code, escapes, HTML entities
* Simple HTML: `<br>`, `<kbd>`, `<sub>`/`<sup>`, `<b>`/`<i>`/`<del>`/`<code>`, `<a href>`,
  `<a name>` / `id=` anchors, `<span style="color">` / `<font color>`, `<img width>`, `<details>`/`<summary>` (shown open), `<h1>`..`<h6>`, `align="center"`;
  comments hidden; `<table>`/`<pre>`/`<svg>` stay as source
* Links (inline, reference, autolinks, e-mail); click to open, `.md` links
  open in mdv
* Tables with column alignment and inline formatting in cells
* YAML front matter shown as a highlighted YAML block labelled `frontmatter`,
  its http(s) URLs clickable (see docs/features.md); TOML front matter hidden
* Images (PNG, JPG, GIF, BMP, SVG, QOI, ...) loaded in the background,
  relative to the document; http/https images are downloaded in the
  background (alt text shows until they arrive or if the download fails)
* Emoji including ZWJ sequences, skin tones, flags and keycaps
  (Noto Color Emoji)
* Fenced code with syntax highlighting (tree-sitter) for C, C++, C#, Python,
  JavaScript, JSON, Bash, Rust, Go, Lua, YAML, PowerShell, XML, Bicep,
  Razor, HTML, CSS, Markdown and Gherkin, in Catppuccin colours (Latte
  light, Mocha dark); every language in a document is highlighted, in
  parallel
* LaTeX math (`$x_1$`, `$$...$$`, ` ```math `) typeset like TeX: real
  fractions, roots, nested scripts, limits, stretchy brackets, accents,
  matrices, cases and aligned rows, using the OpenType MATH table of the
  embedded Noto Sans Math (no extra font, no extra library: HarfBuzz reads
  it); GitHub's rules for which `$` starts math
* Mermaid flowcharts, sequence and class diagrams and Gantt charts drawn
  natively (no browser, no network); a button switches a diagram to its
  source. Other diagram types stay code, with a button that opens them on
  mermaid.live or kroki.io
* `[[_TOC_]]` tables of contents
* Light/dark theme following Windows
* Text is drawn without hinting (the fonts' own shapes and spacing, smooth
  anti-aliasing); code and the editor use full hinting so columns line up.
  `MDV_FONT_HINTING=light|normal` makes text sharper
* Subpixel (ClearType-style) anti-aliasing when ClearType is on in Windows,
  in the panel's RGB or BGR order: mdv has its own SDL_ttf text engine
  (src/text.c) that draws FreeType's LCD glyphs in two blend passes.
  Grayscale with the software renderer, in F12 pictures, or with
  `MDV_FONT_AA=grayscale` (`subpixel` / `bgr` force it on)

## ![](art/png/pencil@3x.png) Neovim config

`nvim/init.lua` is the editor config for the embedded Neovim pane (Neovim
0.12+). It sets a few prose-friendly options (hybrid line numbers, soft
wrap, `scrolloff=10`, Space as leader, English spell checking in Markdown
buffers) and installs the
[catppuccin](https://github.com/catppuccin/nvim) colorscheme through the
built-in `vim.pack`, using the Mocha flavour with brighter line numbers.

A few editing plugins come along, none of them loaded at startup: each is set
up the first time one of its keys is used.

| Plugin | Keys |
| --- | --- |
| [mini.surround](https://github.com/nvim-mini/mini.nvim) | `gsa` add, `gsd` delete, `gsr` replace, `gsf`/`gsF` find, `gsh` highlight |
| mini.ai | better `a`/`i` text objects, plus `t` tag, `d` digits, `e` word part, `g` whole buffer |
| mini.pairs | closes brackets and quotes (from the first Insert mode) |
| mini.move | `Alt+h/j/k/l` moves the line or selection |
| [flash.nvim](https://github.com/folke/flash.nvim) | `s` jump to a label, `S` select a tree-sitter node |

Spell checking is switched on just after startup, so the spell file never
delays the first draw. `zg` adds words to the first writable `spell/` folder
on `runtimepath`, which is your own Neovim config's.
Yank, delete and put use the Windows clipboard (`clipboard=unnamedplus`)
through `win32yank.exe`, which comes with the Neovim Windows release. If
that is not on PATH, PowerShell is used instead (slower, UTF-8 safe).

The file is compiled into `mdv.exe`. On startup mdv writes it to
`%APPDATA%\mdv\init.lua` (only when it changed) and starts, in the background,

```
nvim --embed -u %APPDATA%\mdv\init.lua [file.md]
```

`nvim` (0.12 or newer) must be on `PATH`. To try the config on its own:

```bat
nvim -u nvim\init.lua README.md
```

## ![](art/png/palette@3x.png) Pixel art assets (PICO-8 palette)

mdv's pixel art is drawn as text in `art/*.txt` and turned into PNGs by
[pixelart](https://github.com/soltys/pixelart), a small Windows console tool
that lives in its own repository. Every pixel is one
character: `0`-`9`, `a`-`f` pick one of the 16
[PICO-8 colours](https://pico-8.fandom.com/wiki/Palette), `.` is transparent.

```
sprite ok x1 x2 x4
........
.......b
......bb
b....bb.
bb..bb..
.bbbb...
..bb....
........
```

`x1 x2 x4` are the sizes to write: `ok.png`, `ok@2x.png`, `ok@4x.png`, scaled
by repeating pixels so edges stay sharp. Adding `ico` to the header also
writes `<name>.ico` with every size up to 256x256. A blank line ends a sprite.

| Sheet | Sprites |
| --- | --- |
| `art/sprites.txt` | ![](art/png/mdv-icon@2x.png) app icon, ![](art/png/ok@2x.png) ![](art/png/warning@2x.png) ![](art/png/error@2x.png) status icons |
| `art/readme.txt` | ![](art/png/hammer@2x.png) ![](art/png/keyboard@2x.png) ![](art/png/page@2x.png) ![](art/png/pencil@2x.png) ![](art/png/palette@2x.png) ![](art/png/bolt@2x.png) ![](art/png/folder@2x.png) this README's section icons and the palette strip |

`mdv.exe`'s own icon (Explorer, taskbar, title bar) is `art/png/mdv-icon.ico`,
compiled into the executable as an `ICON` resource.

The generated files are committed in `art/png`; after editing a sheet,
regenerate them with

```bat
cmake --build --preset release --target art
```

which fetches pixelart (pinned to a commit in `CMakeLists.txt`), builds it
and runs it on every sheet. The built tool can also be run directly:
`pixelart.exe -o art\png art\sprites.txt`. Mistakes (unknown colour
characters, ragged rows, bad scales) are reported as `file:line: error: ...`
and the tool exits with status 1. `-DMDV_BUILD_TOOLS=OFF` skips fetching the
tool. pixelart can also use palettes other than PICO-8 (`-p palette.txt`);
see its README.

## ![](art/png/bolt@3x.png) How startup is kept fast

1. Before `SDL_Init`, worker threads start: one initialises FreeType/HarfBuzz
   and opens the body font, one reads and parses the file, one (`-e` only)
   writes the Neovim config and spawns `nvim --embed`.
2. The main thread creates the window hidden, then the renderer. When the
   fonts are ready by then (the usual case), the first frame drawn is the
   real page and the window is shown with it; otherwise it presents one frame
   in the background colour, shows the window, and fills it in after.
   Either way there is no flash.
3. The main thread waits for the fonts only when it is about to draw text.
4. The fonts are stored zstd-compressed in the executable (38 MB of TTF in
   about 14 MB; CMake compresses them once at configure time,
   `-DMDV_COMPRESS_FONTS=OFF` embeds them as they are). A smaller mdv.exe is
   quicker for Windows to map and for antivirus to scan, which on the first
   start of a new build is the slowest thing of all. Each font is unpacked
   once, on a worker thread where possible: the body and fallback fonts on
   the font thread, the other faces right after it. Only the Regular mono
   face keeps the ~10,000 Nerd Font icons: the build strips them from the
   Italic, Bold and Bold Italic faces (`tools/font_trim.c`, HarfBuzz's
   subsetter; 1.3 MB -> 60 KB each packed) and the Regular face is their
   fallback. `-DMDV_TRIM_MONO_ICONS=OFF` keeps them.
5. The tree-sitter grammars' data tables (parse tables, parse actions, lex
   modes, symbol maps; ~23 MB, mostly zeros) are stored zstd-compressed too
   (about 1 MB); only the lexer functions, which are code, stay as they are. The highlighting
   grammars are unpacked on the loader thread the first time a code block in
   that language is highlighted. The two Markdown grammars every document
   needs are unpacked on the first load: the block grammar on the loader
   thread, the inline grammar on its own thread while the block parse runs.
   A build-time helper (`tools/ts_pack.c`) packs them;
   `-DMDV_PACK_GRAMMARS=OFF` links the grammars as they are.
6. Noto Color Emoji is embedded in its COLRv1 form only (4.8 MB, 2.4 MB
   packed): the build drops its SVG copy of every emoji and mdv paints the
   COLRv1 glyphs itself with HarfBuzz's raster library (`src/colr.c`,
   through FreeType's SVG hooks), which also opens and draws faster than
   parsing SVG. `-DMDV_EMOJI_COLRV1=OFF` keeps the SVG copy instead
   (plutosvg). The font is unpacked only for documents that contain
   emoji (the loader starts it as soon as it has read the file) and opened
   only for the text sizes that actually show an emoji.
7. Only the visible part of the document is laid out before the first frame;
   the rest is laid out in small slices while the app is idle. Text objects
   are created the first time a line is drawn.
8. Images and syntax highlighting queries load lazily on worker threads.
9. DLLs that are not needed for the first frame (shell32, ole32, setupapi,
   ...) are delay-loaded, so Windows does not load them before `main()`.
10. The window is DPI-aware through the manifest, so it opens at the right size.
11. mdv's own title bar costs nothing extra: the window procedure is wrapped
    and the frame recomputed while the window is still hidden, and the bar is
    drawn in the same frame as the page (its background even before the fonts
    are in). `dwmapi.dll` is not imported; SDL has already loaded it.

Which renderer starts fastest depends on the GPU driver. mdv uses SDL's
default (Direct3D 11 on Windows); `--renderer=NAME` or the `MDV_RENDERER`
environment variable picks another one: `direct3d12`, `opengl`, or
`software`, which loads no GPU driver at all.

### Startup timing log

To see where the time goes, mdv can log every step from process creation to
the first full render of the page: time before `main()`, `SDL_Init`, window
and renderer creation, each font face and fallback opened, reading and
parsing the file (block parse, inline parse, each highlighted code block and
query compile), laying out the first screen, and each frame's draw and
present. Each frame is split into the page, the outline, the title bar and
the rest, plus one line for the text drawn in it: how many glyphs were
rasterised (grayscale and subpixel) and how long that took, how many glyph
uploads to the GPU atlas there were and their time, and any subpixel faces
or atlas textures created. A thread that has to wait for a font another
thread is still unpacking says so. Every line shows the running total since the process was created
and the step's own duration (time since the previous mark on the same
thread), so the main thread and the font/loader threads can be read side by
side.

- **Debug** builds always log.
- **Release** builds log only when configured with `-DMDV_TIMING_LOG=ON`
  (default `OFF`). With the option off the logging compiles out completely,
  so the normal Release build is not slowed down at all.

```bat
cmake --preset vs2026 -DMDV_TIMING_LOG=ON
cmake --build --preset release
build\vs2026\Release\mdv.exe README.md
```

Nothing is written while starting (marks are collected in memory); the
report is printed right after the first full render to `%TEMP%\mdv-timing.log`,
to the debugger output (Visual Studio, DebugView), and to the console mdv was
started from, or to stderr when it is redirected (`mdv README.md 2> t.txt`).
Below the table the report says how much CPU time mdv itself used before
`main()` and which DLLs Windows had loaded by then: when the CPU time is far
below the wall time, the wait happened outside mdv (typically antivirus
scanning the executable). Later one-off events (images decoded, fonts
unpacked or opened after the first frame, background layout of the rest of
the document finished, Neovim's first redraw) are appended as they happen.
A toast in the window also shows the time to the first full render and the
log file's path, so the result is visible even when mdv is started from
Explorer. `mdv --version` prints `startup timing log: on` or `off`, to check
which kind of build you are running (an installed `mdv.exe` on PATH may be
an older build). Turn the option off again (`-DMDV_TIMING_LOG=OFF`) before
installing.

## ![](art/png/folder@3x.png) Source layout

| File | Purpose |
| --- | --- |
| `src/main.c` | Startup, event loop, split layout, input routing, F1 help |
| `src/cli.c` | Command line options, `--help` / `--version` text, console handling |
| `src/chrome.c` | Custom title bar (window procedure wrapper, buttons, Snap Layouts) |
| `src/tabs.c`, `src/outline.c` | Tab strip; outline panel (Ctrl+Shift+T) |
| `src/settings.c` | settings.ini: theme, font, zoom, text size, split, window place |
| `src/watch.c` | Reload when the open file changes on disk |
| `src/links.c`, `src/slug.c` | Where local links and images point; GitHub-style heading anchors |
| `src/export.c` | Headless `--png` rendering |
| `src/clipboard.c` | Copy as rich text (Windows HTML Format) and plain text |
| `src/document.c` | tree-sitter block + inline parsing into blocks and styled spans |
| `src/view.c` | Rich-text layout engine and preview drawing |
| `src/texmath.c` | TeX math typesetting with the OpenType MATH table |
| `src/mermaid_*.c` | Native Mermaid diagrams: parse, layout, draw |
| `src/diagram.c` | Links that open other diagram code blocks on mermaid.live / kroki.io |
| `src/highlight.c`, `src/regex.c` | Code block highlighting with tree-sitter queries |
| `src/grammar_pack.c`, `tools/ts_pack.c` | Compressed grammar parse tables: unpacking at run time, packing at build time |
| `src/nvim.c`, `src/msgpack.c` | Neovim process and msgpack-RPC UI client |
| `src/editor.c` | Draws Neovim's grid |
| `src/notepad.c` | Notepad-style editor pane (rich edit control) when Neovim is missing or with `--notepad` |
| `src/fonts.c`, `src/assets.c` | Embedded fonts (zstd-compressed RCDATA, unpacked on first use) and font cache |
| `src/text.c` | Text engine for SDL_ttf: glyph atlas, subpixel (LCD) glyphs drawn in two blend passes |
| `src/emoji.c`, `src/images.c` | Emoji clustering, async image loading (local files and http/https) |
| `src/timing.c` | Startup timing log (`MDV_TIMING_LOG`) |
| `src/version.c`, `cmake/VersionInfo.cmake` | Version strings: number from `project()`, git build number and commit |
| `cmake/Packaging.cmake`, `cmake/nsis/` | Windows installer (CPack + NSIS) and its UI |
| `skills/mdv/` | GitHub Copilot skill installed by the installer: show Markdown in mdv |
| `.github/workflows/ci.yml` | Windows build, installer and releases |
| `art/` | PICO-8 sprite sheets and the PNGs generated from them by [pixelart](https://github.com/soltys/pixelart) |

## ![](art/png/ok@3x.png) Status

Version 0.7.3. All four planned steps are in (skeleton and fast start, full
viewer, embedded Neovim with split view, code highlighting / scroll sync /
startup polish), and since then tabs, outline, search, zoom and text size,
saved settings, a custom title bar, GitHub alerts, TeX math, native Mermaid
diagrams, headless `--png`, the Notepad-style fallback editor, the installer
and CI. Known gaps: HTML tables, `<pre>` and `<svg>` are shown as source.

![](art/png/palette-strip@16x.png)

## License

mdv is released under the [MIT License](LICENSE). The fonts, libraries and
grammars it embeds keep their own licenses.
