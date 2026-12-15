# Source layout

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
| `src/colr.c` | COLRv1 emoji painter (HarfBuzz raster library, through FreeType's SVG hooks) |
| `src/userpath.c` | `--path-add` / `--path-remove`: edits the user PATH (used by the installer) |
| `src/timing.c` | Startup timing log (`MDV_TIMING_LOG`) |
| `src/version.c`, `cmake/VersionInfo.cmake` | Version strings: number from `project()`, git build number and commit |
| `cmake/Dependencies.cmake`, `cmake/Fonts.cmake`, `cmake/Grammars.cmake` | Fetched libraries, fonts (compression, trimming) and tree-sitter grammars |
| `tools/font_trim.c` | Build-time font trimming (Nerd Font icons out of the non-Regular mono faces, one copy of the emoji) |
| `nvim/init.lua` | Config of the embedded Neovim (see [editor.md](editor.md)) |
| `cmake/Packaging.cmake`, `cmake/nsis/` | Windows installer (CPack + NSIS) and its UI |
| `skills/mdv/` | GitHub Copilot skill installed by the installer: show Markdown in mdv |
| `.github/workflows/ci.yml` | Windows build, installer, releases and winget manifests |
| `tools/winget-manifests.ps1` | winget manifests for a release (see [winget.md](winget.md)) |
| `art/` | PICO-8 sprite sheets and the PNGs generated from them by [pixelart](https://github.com/soltys/pixelart) |
