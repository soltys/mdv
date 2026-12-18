# Windows details

Notes on how mdv behaves on Windows, for the curious. None of this is needed
to use mdv.

## Console and shells

mdv.exe is a console program whose manifest asks Windows for no console window
(`consoleAllocationPolicy` detached), so cmd and PowerShell wait for `--png`,
`--help` and `--version` and print their output before the next prompt (or to
a file / pipe when redirected: `mdv --help | more`); without a console they
show a message box. Opening a file from a shell restarts mdv detached from the
console, so the prompt comes back right away while the window stays open. The
version is also in the exe's file properties.

## Text rendering

* Text is drawn without hinting (the fonts' own shapes and spacing, smooth
  anti-aliasing); code and the editor use full hinting so columns line up.
  `MDV_FONT_HINTING=light|normal` makes text sharper.
* Subpixel (ClearType-style) anti-aliasing when ClearType is on in Windows,
  in the panel's RGB or BGR order: mdv has its own SDL_ttf text engine
  (src/render/text.c) that draws FreeType's LCD glyphs in two blend passes.
  Grayscale with the software renderer, in F12 pictures, or with
  `MDV_FONT_AA=grayscale` (`subpixel` / `bgr` force it on).

## Embedded fonts and libraries

* C11, compiled with MSVC only, built with CMake
* SDL3 + SDL3_ttf (FreeType, HarfBuzz 14 with its raster library, plutosvg) + SDL3_image for rendering
* tree-sitter + tree-sitter-markdown for parsing
* Open Sans (Regular, Italic, SemiBold, Bold, Bold Italic, Light; UI and
  sans-serif text), Source Serif 4 (Regular, Italic, Semibold, Bold, Bold
  Italic; default body font), Roboto Mono Nerd Font (Regular, Italic, Bold,
  Bold Italic; editor and code), Noto Color Emoji and Noto Sans Math /
  Symbols 2 (arrows, math, check marks) embedded in the executable
* Ships as a single `mdv.exe`: every dependency and the C runtime are linked
  statically, fonts and grammar tables are zstd-compressed Win32 resources
  unpacked on worker threads when first needed

Math is typeset with the OpenType MATH table of the embedded Noto Sans Math
(HarfBuzz reads it; no extra font or library). Mermaid diagrams are drawn
natively, without a browser or network.
