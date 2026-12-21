# How startup is kept fast

1. Before `SDL_Init`, worker threads start: one initialises FreeType/HarfBuzz
   and opens the body font, one reads and parses the file, one (`-e` only)
   writes the Neovim config and spawns `nvim --embed`.
2. The main thread creates the window hidden, then the renderer. When the
   fonts are ready by then (the usual case), the first frame drawn is the
   real page and the window is shown with it; otherwise it presents one frame
   in the background colour, shows the window, and fills it in after.
   Either way there is no flash.
3. The main thread waits for the fonts only when it is about to draw text.
4. The fonts are stored zstd-compressed in the executable (about a third of
   their TTF size; CMake compresses them once at configure time,
   `-DMDV_COMPRESS_FONTS=OFF` embeds them as they are). A smaller mdv.exe is
   quicker for Windows to map and for antivirus to scan, which on the first
   start of a new build is the slowest thing of all. Each font is unpacked
   once, on a worker thread where possible: the body and fallback fonts on
   the font thread, the other faces right after it. Only the Regular mono
   face keeps the ~10,000 Nerd Font icons: the build strips them from the
   Italic, Bold and Bold Italic faces (`tools/font_trim.c`, HarfBuzz's
   subsetter; about 1.2 MB less each, packed) and the Regular face is their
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
   COLRv1 glyphs itself with HarfBuzz's raster library (`src/render/colr.c`,
   through FreeType's SVG hooks), which also opens and draws faster than
   parsing SVG. The font is unpacked only for documents that contain
   emoji (the loader starts it as soon as it has read the file) and opened
   only for the text sizes that actually show an emoji.
7. Only the visible part of the document is laid out before the first frame;
   the rest is laid out in small slices while the app is idle. Text objects
   are created the first time a line is drawn.
8. Images and syntax highlighting queries load lazily on worker threads.
   The first page does not wait for syntax highlighting: the loader hands
   the parsed page over with its code in the plain code colour, then
   highlights the code and the colours appear a moment later. With a GPU
   renderer they are usually ready before the first frame anyway (creating
   the renderer takes longer); with the software renderer this saves up to
   the slowest language's query compile (C# about 100 ms).
9. No frame waits for vsync until the first full page is up: a frame
   presented while the page is still loading would otherwise wait a whole
   refresh for nothing. Vsync is turned on right after.
10. With SDL's software renderer the glyph atlas is a streaming texture:
    SDL RLE-encodes static textures there, and each new glyph would make it
    re-encode the whole 1024 x 1024 atlas on the next draw.
11. DLLs that are not needed for the first frame (shell32, ole32, setupapi,
   ...) are delay-loaded, so Windows does not load them before `main()`.
12. The window is DPI-aware through the manifest, so it opens at the right size.
13. mdv's own title bar costs nothing extra: the window procedure is wrapped
    and the frame recomputed while the window is still hidden, and the bar is
    drawn in the same frame as the page (its background even before the fonts
    are in). `dwmapi.dll` is not imported; SDL has already loaded it.

Which renderer starts fastest depends on the GPU driver. mdv uses SDL's
default (Direct3D 11 on Windows); `--renderer=NAME` picks another one for
one run: `direct3d12`, `opengl`, or `software`, which loads no GPU driver at
all. To use the software renderer on every start, put `renderer=software` in
`%LOCALAPPDATA%\soltys\mdv\settings.ini` (`renderer=default` goes back to
Direct3D 11); `--renderer` wins over it.

## Startup timing log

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
scanning the executable). Later one-off events (code colours applied, images decoded, fonts
unpacked or opened after the first frame, background layout of the rest of
the document finished, Neovim's first redraw) are appended as they happen.
A toast in the window also shows the time to the first full render and the
log file's path, so the result is visible even when mdv is started from
Explorer; no toast and no log file means the build has no timing log (an
installed `mdv.exe` on PATH may be an older build). `mdv --version` prints
`startup timing log: on` in a build that has it. Turn the option off again (`-DMDV_TIMING_LOG=OFF`) before
installing.

## Comparing renderers

`tools/bench-renderers.ps1` (PowerShell 7) starts a timing-log build many
times, once per renderer and file per round, and gathers every report in one
folder:

```powershell
cmake --preset vs2026 -DMDV_TIMING_LOG=ON
cmake --build --preset release
pwsh tools/bench-renderers.ps1                 # docs\*.md x direct3d11, direct3d12, opengl, software; 1 warm-up + 5 rounds
pwsh tools/bench-renderers.ps1 -Renderers direct3d11,software -Files README.md,docs\features.md -Runs 10
```

It first checks `mdv --version` for `startup timing log: on` and stops
with the build commands if the build has no timing log. Each run is
`mdv --renderer=NAME FILE` with stderr redirected to a file, so
mdv stays attached and writes its report there; once the report is out the
process is killed (so settings.ini is not rewritten between runs). Rounds go
through every file and renderer before the next round starts, so a slow
moment of the machine does not land on one renderer only. A renderer SDL
cannot create (mdv then falls back to the default) is reported and skipped.
`-Exe` picks another build, `-Warmup` the rounds left out of the summary,
`-Settle 2` keeps each window 2 s longer for the later events (background
layout, images), `-MdvArgs --dark` passes more options. Windows open and close
one after another, so leave the machine alone while it runs.

The results go to `build\bench\<date-time>\`. `report.md` sums the session
up in a few KB (small enough to read at once or hand to an LLM): setup
(mdv version, machine, CPU, GPU), first render per renderer and per file,
the main-thread phases, the 40 slowest steps of every thread (numbers in step
names folded to `#` so they line up across files) and when each worker
thread finished. Next to it: `logs\<renderer>\*.log` (each
raw report), `runs.csv` (one row per run: first full render, time and CPU
before `main()`, SDL_Init, window, renderer, font wait, show window),
`marks.csv` (every line of every report), `summary.csv` (median, mean, min,
max and standard deviation per renderer and file) and `results.json` (all of
it with the machine, CPU, GPU and mdv version). `runs.csv` rows are also
appended to `build\bench\all-runs.csv`, so sessions (builds, machines) can be
compared later. The script ends with a table of median first-render times,
file by renderer.
