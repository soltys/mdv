# Pixel art assets (PICO-8 palette)

![PICO-8 palette](../art/png/palette-strip@16x.png)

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
| `art/sprites.txt` | ![](../art/png/mdv-icon@2x.png) app icon, ![](../art/png/ok@2x.png) ![](../art/png/warning@2x.png) ![](../art/png/error@2x.png) status icons |
| `art/readme.txt` | ![](../art/png/hammer@2x.png) ![](../art/png/keyboard@2x.png) ![](../art/png/page@2x.png) ![](../art/png/pencil@2x.png) ![](../art/png/palette@2x.png) ![](../art/png/bolt@2x.png) ![](../art/png/folder@2x.png) the README's section icons and the palette strip |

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
