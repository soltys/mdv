# Source layout

Files are grouped by layer in `src/` (see [architecture.md](architecture.md#layers)):
`app/` startup, loop and app logic; `view/` preview and window widgets;
`editor/` the editor pane; `document/` Markdown parsing; `diagrams/` Mermaid;
`render/` fonts, text, images, math; `platform/` operating system code.

| File | Purpose |
| --- | --- |
| `src/app/main.c` | `main()`: calls `app_main()` |
| `src/app/app.c` | The global `App`: startup, event loop, pane layout, frame drawing, settings |
| `src/app/input.c`, `src/app/keymap.c`, `src/app/actions.c` | Event routing; the one key binding table (also F1 help and `--help`); what each action does |
| `src/app/tabs.c`, `src/app/loader.c` | Open files (one tab each, history); worker threads that read and parse them |
| `src/app/editpane.c`, `src/app/navigate.c` | Editor pane (Neovim / Notepad, scroll sync); links, anchors, back / forward |
| `src/app/search.c`, `src/app/help.c`, `src/app/overlays.c` | Preview search; F1 overlay; toast, link status, tooltips |
| `src/app/autoscroll.c`, `src/app/paths.c` | Middle-click scrolling; path helpers |
| `src/platform/platform.h`, `src/platform/platform_win32.c`, `src/platform/platform_posix.c` | OS calls: console, stdin, process hardening and relaunch (Linux: fork), pipes, new console (Linux: a terminal emulator), HTTP (WinHTTP; libcurl through dlopen on Linux) |
| `src/app/cli.c` | Command line options, `--help` / `--version` text |
| `src/view/chrome.c` | Custom title bar (window procedure wrapper, buttons, Snap Layouts) |
| `src/view/tabbar.c`, `src/view/outline.c` | Tab strip; outline panel (Ctrl+Shift+T) |
| `src/app/settings.c` | settings.ini: theme, font, zoom, text size, split, window place, renderer |
| `src/platform/watch.c` | Reload when the open file changes on disk |
| `src/document/links.c`, `src/document/slug.c` | Where local links and images point; GitHub-style heading anchors |
| `src/app/export.c` | Headless `--png` rendering |
| `src/platform/clipboard.c` | Copy as rich text (Windows HTML Format) and plain text |
| `src/document/document.c` | tree-sitter block + inline parsing into blocks and styled spans |
| `src/document/html.c`, `src/document/autolink.c` | HTML tag, entity and colour helpers; GFM bare autolinks and front matter links |
| `src/view/view.c` | Rich-text layout engine and scrolling |
| `src/view/view_draw.c`, `src/view/view_select.c`, `src/view/view_copy.c` | Preview drawing; selection, search highlights; rich copy (HTML) |
| `src/render/texmath.c` | TeX math typesetting with the OpenType MATH table |
| `src/diagrams/mermaid_*.c` | Native Mermaid diagrams: parse, layout, draw |
| `src/diagrams/diagram.c` | Links that open other diagram code blocks on mermaid.live / kroki.io |
| `src/document/highlight.c`, `src/document/regex.c` | Code block highlighting with tree-sitter queries (languages in parallel) |
| `src/render/grammar_pack.c`, `tools/ts_pack.c` | Compressed grammar parse tables: unpacking at run time, packing at build time |
| `src/editor/nvim.c`, `src/editor/msgpack.c` | Neovim process and msgpack-RPC UI client |
| `src/editor/editor.c` | Draws Neovim's grid |
| `src/editor/notepad.c` | Notepad-style editor pane (rich edit control) when Neovim is missing or with `--notepad` |
| `src/render/fonts.c`, `src/render/assets.c` | Embedded fonts (zstd-compressed RCDATA on Windows, `.incbin` blobs on Linux, unpacked on first use) and font cache |
| `src/render/text.c` | Text engine for SDL_ttf: glyph atlas, subpixel (LCD) glyphs drawn in two blend passes |
| `src/render/emoji.c`, `src/render/images.c` | Emoji clustering, async image loading (local files and http/https) |
| `src/render/colr.c` | COLRv1 emoji painter (HarfBuzz raster library, through FreeType's SVG hooks) |
| `src/platform/userpath.c` | `--path-add` / `--path-remove`: edits the user PATH (used by the installer) |
| `src/platform/timing.c` | Startup timing log (`MDV_TIMING_LOG`) |
| `src/platform/version.c`, `cmake/VersionInfo.cmake` | Version strings: number from `project()`, git build number and commit |
| `cmake/Dependencies.cmake`, `cmake/Fonts.cmake`, `cmake/Grammars.cmake` | Fetched libraries, fonts (compression, trimming) and tree-sitter grammars |
| `tools/font_trim.c` | Build-time font trimming (Nerd Font icons out of the non-Regular mono faces, one copy of the emoji) |
| `tools/bench-renderers.ps1` | Startup benchmark: every renderer on every file, timing logs gathered into CSV / JSON (see [startup.md](startup.md#comparing-renderers)) |
| `nvim/init.lua` | Config of the embedded Neovim (see [editor.md](editor.md)) |
| `cmake/Packaging.cmake`, `cmake/nsis/` | Windows installer (CPack + NSIS) and its UI |
| `cmake/linux/mdv.desktop.in` | Linux desktop entry, installed with the icons by `cmake/Install.cmake` |
| `skills/mdv/` | GitHub Copilot skill installed by the installer: show Markdown in mdv |
| `.github/workflows/ci.yml` | Windows build, installer, releases and winget branch (manual runs only) |
| `tests/` | CTest suites: unit, parse, render, fuzz, app (see [building.md](building.md#tests)) |
| `CLAUDE.md`, [architecture.md](architecture.md) | How to work on the code; threads, data flow, decisions |
| `art/` | PICO-8 sprite sheets and the PNGs generated from them by [pixelart](https://github.com/soltys/pixelart) |
