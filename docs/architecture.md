# Architecture

How mdv fits together, and why some things are the way they are. For a
file-by-file list see [source-layout.md](source-layout.md); for startup in
detail see [startup.md](startup.md).

## Layers

Each layer is a folder under `src/`:

```
src/app/        main.c app.c input.c actions.c keymap.c tabs.c loader.c
                editpane.c navigate.c search.c help.c overlays.c autoscroll.c
                cli.c settings.c export.c paths.c
                (share the global `App app`, see app.h)
src/view/       view*.c tabbar.c outline.c chrome.c theme.h   (widgets)
src/editor/     editor.c nvim.c msgpack.c notepad.c          (editor pane)
src/document/   document.c html.c autolink.c highlight.c regex.c slug.c links.c
src/diagrams/   mermaid_*.c diagram.c
src/render/     fonts.c text.c colr.c emoji.c texmath.c images.c assets.c
                grammar_pack.c                               (fonts, glyphs, images)
src/platform/   platform.h (platform_win32.c / platform_posix.c) watch.c
                clipboard.c userpath.c timing.c version.c
```

Headers are included by name (`#include "view.h"`): every folder is on the
include path and CMake collects the files of each folder, so moving a file
between folders needs no other change.

Only `src/app/` knows about `app`. Everything below gets what it needs
as arguments, which is what lets the tests link `mdv_core` (every file but
`main.c`) and drive the parser, the layout and the renderer without a
window.

## From file to pixels

1. **Read and parse** (loader thread, `loader.c`): the file is read and
   `document_parse()` turns it into a `Document`: a flat array of `Block`s
   (paragraph, heading, code, rule, table, HTML), each with its display text
   and a range of `Span`s (styled byte ranges) in shared arrays. All strings
   live in one buffer, `Document.strings`, addressed by offset. tree-sitter
   parses blocks; each block's inline text is parsed separately with the
   inline grammar. Code blocks are highlighted here too (`highlight.c`, one
   worker per language). A `Document` is immutable once built, with one
   exception: a page read for a tab that is not on screen yet
   (`document_load_plain`) is handed over before its code is highlighted.
   The loader then highlights a copy of the code (`HighlightBatch`, which
   owns its text, so the main thread may free the document meanwhile) and
   the main loop gives the code blocks their colours
   (`loader_apply_colours`, `document_take_colours`) and lays the page out
   again. Reloads of the page on screen and the editor's live preview stay
   fully highlighted before hand-over, so their code never flashes plain.
2. **Hand-over** (main thread): finished documents go on a lock-free list;
   the main loop takes them (`loader_take_documents`) and gives each to the
   tab it was read for.
3. **Layout** (main thread, `view.c`): the `View` turns blocks into items
   and fragments (`Frag`, a run of text in one font at one position). Only
   the visible part is laid out before a frame; the rest is laid out in
   slices while the app is idle, so long documents open at once.
4. **Draw** (main thread, `view_draw.c`): fragments become `TTF_Text`
   objects the first time they are drawn, through mdv's own text engine
   (`text.c`, subpixel glyphs in two blend passes). Images, emoji, math and
   Mermaid diagrams are drawn by their own modules.

Editing in the Neovim pane sends the buffer text back (msgpack-RPC on a
reader thread, `nvim.c`); the loader re-parses it on its parse thread and
the view swaps documents, keeping the scroll position.

## Threads

| Thread | Started by | Does |
| --- | --- | --- |
| main | SDL | events, layout, drawing; the only thread that touches `app`, SDL video and `TTF_Text` |
| `mdv-fonts` | `loader_start_fonts` | TTF_Init, FreeType/HarfBuzz, the first fonts |
| `mdv-unpack` | `asset_prefetch` | unpacks zstd-compressed fonts |
| loader / `mdv-preload` / parse | `loader.c` | read + parse documents |
| `mdv-grammar` | `document.c` | unpacks the inline grammar while the block parse runs |
| `mdv-highlight` | `highlight_batch_run` | highlighting, a few workers taking languages from a list |
| `mdv-image` | `images.c` | decodes (and on Windows downloads) images |
| `mdv-nvim`, `mdv-nvim-rpc` | `nvim.c` | starts Neovim; reads its msgpack-RPC output |
| `mdv-watch` | `watch.c` | waits for changes to open files |

Workers never call SDL video functions. They wake the main loop with an SDL
user event (`app.wake_event`; codes in `app.h`, `watch.h`, `notepad.h`).

## Input

`input.c` routes every SDL event. A key goes through `keymap_find()`
(`keymap.c`): one table says which key does which `Action` in which
situation (viewer focused, both panes shown, ...), and the same table
produces the F1 help and the shortcut part of `mdv --help`. `actions.c`
carries the actions out; title bar buttons call the same functions.

## Tests

All tests run under CTest (`tests/`, labels `unit`, `parse`, `render`,
`fuzz`, `app`). The parse tests compare a text dump of the `Document`; the
render tests compare `mdv --png` output with golden PNGs; the app test runs
the whole app with SDL's offscreen video driver and drives it through the
`app.wait_event` hook. See [CLAUDE.md](../CLAUDE.md) for the commands.

## Decisions

Choices that look odd without their reason. Newest last.

| Decision | Why |
| --- | --- |
| C11 + SDL3, one static `mdv.exe` built with MSVC | Fast start, nothing to install. Windows is the main target; Linux desktops get the same single binary from GCC/Clang (`linux-release`) |
| Dependencies via FetchContent, pinned tarballs, no submodules | Reproducible, one `cmake` command, hashes checked |
| Neovim embedded (`nvim --embed`, ext_linegrid), started on first use | Real Vim editing without slowing the viewer's start; Notepad pane as fallback when nvim is missing |
| App shortcuts on Ctrl+Shift, not Ctrl+Alt | AltGr is Ctrl+Alt on Polish keyboards (ó, ś) |
| Fonts and grammar tables zstd-packed in the exe, unpacked on workers | Smaller exe maps and scans faster (antivirus cost grows with size) |
| Direct3D 11 renderer by default | Measured on the maintainer's machine; `--renderer` picks another, `renderer=software` in settings.ini forces software |
| No hinting for text, full hinting for mono; own subpixel text engine | Unhinted fonts looked boxy with the autohinter; mono needs integer advances for the editor grid |
| Emoji as COLRv1 painted with HarfBuzz raster | Smaller than the SVG copy and draws faster |
| Math typeset with Noto Sans Math's MATH table | No TeX engine, no network |
| Mermaid flowcharts and sequence diagrams drawn natively | Works offline, no browser |
| Console subsystem exe that detaches its viewer | Shells wait for `--png` / `--help` output, yet the prompt returns when a window opens |
| Settings in `%LOCALAPPDATA%\soltys\mdv\settings.ini` | Installer's folder; read without loading shell32 |
| Everything but `main.c` in the `mdv_core` library | Tests link the same code the app runs |
| One keymap table | Keys, F1 help and `--help` cannot drift apart |
| OS calls behind `platform.h` | Feature code stays free of `#ifdef _WIN32`; `platform_posix.c` is the Linux side |
| Tests run only through CTest | One way to run them, on Windows and Linux alike |
| Linux: assets with `.incbin`, libcurl / X11 / Wayland via `dlopen` | Still one file with no package dependencies beyond glibc; a missing library only turns its feature off |
