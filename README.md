![mdv](art/png/mdv-icon@8x.png)

# mdv

![PICO-8 palette](art/png/palette-strip@16x.png)

**A Markdown viewer and editor for Windows (and Linux) that opens instantly.**

Double-click a `.md` file and it is on screen, rendered, before you have let
go of the mouse. mdv is one small program with nothing else to install: no
browser engine, no runtime, no setup. When you want to change the text, an
editor slides in beside the preview and the preview follows as you type.

* **Fast.** Built from the ground up for the quickest possible cold start.
* **Rich rendering.** Everything GitHub shows: tables, task lists, alerts,
  images, emoji, syntax-highlighted code, TeX math and Mermaid diagrams.
* **Read and write.** View only by default; Ctrl+Shift+S adds Neovim (or a
  Notepad-style editor when Neovim is not installed) beside the preview,
  with scrolling kept in sync both ways.
* **Tabs, outline, search, zoom**, back / forward through links, and a
  light and dark theme that follows Windows.
* **Keyboard first.** Every action has a shortcut, including Vim-style
  scrolling in the preview.
* **One file.** `mdv.exe` carries its fonts and everything else inside it.

## ![](art/png/hammer@3x.png) Install

Pick one:

* **Installer:** download `mdv-<version>-setup.exe` from the
  [latest release](https://github.com/soltys/mdv/releases/latest). It needs
  no administrator rights and can put mdv on `PATH`, add Start menu and
  desktop shortcuts and add mdv to *Open with* for `.md` / `.markdown`
  files. When GitHub Copilot is found it can also install the
  [mdv skill](skills/mdv/SKILL.md), so Copilot shows the Markdown it writes
  in mdv. Uninstall from Settings > Apps.
* **Portable:** download `mdv.exe` from the same release and put it anywhere.
  `mdv --path-add` puts its folder on your user `PATH` (`--path-remove` takes
  it off again).
* **winget** (once the package is published): `winget install soltys.mdv`.
* **Linux** (X11 or Wayland): build it with `cmake --workflow --preset
  linux-release`; the result is one self-contained `mdv` binary, and
  `cmake --build --preset linux-install` adds it to your menus. See
  [Building on Linux](docs/building.md#linux) for the packages it needs and
  what differs from Windows.

To use the editor, install [Neovim](https://neovim.io) 0.12 or newer and
make sure `nvim` is on `PATH`. Without it mdv uses its built-in
Notepad-style editor (Windows only).

## ![](art/png/keyboard@3x.png) Usage

Open a file by double-clicking it (with mdv set as the app for `.md` files),
by dropping it on the window, with Ctrl+O, or from a terminal:

```
mdv file.md          # view a file
mdv a.md b.md        # several files, one tab each (docs\*.md works too)
fd -e md | fzf | mdv # open the file picked in fzf (names on stdin, one a line)
mdv -e file.md       # with the editor open from the start (also --edit)
mdv --dark file.md   # dark theme (--light, --theme=system)
mdv --sans file.md   # text in Open Sans instead of Source Serif 4
mdv --png file.md    # save the rendered page as file.png, no window
mdv --help           # every option and shortcut
```

mdv opens as a **viewer**: just the rendered Markdown. Press Ctrl+Shift+S to
bring the editor in beside it; Ctrl+Shift+O stacks the two instead of
showing them side by side, and Ctrl+Shift+E shows the editor alone. When the
file changes on disk (another editor, git, a script) the preview reloads by
itself and keeps its place.

Select text in the preview with the mouse and press Ctrl+C to copy it as
rich text that pastes with its formatting into Word, Outlook or a browser.
Code blocks get a copy button when the mouse is over them. The **Aa** button
in the title bar switches the text font and the sun / moon button the theme.

Several files open in **tabs**: give more than one on the command line, pick
several in the open dialog, drop several on the window, or Ctrl+click a link
to another Markdown file. The tab strip appears once a second file is open.

mdv remembers the theme, font, zoom, text size, split and window position
between runs.

Open [docs/features.md](docs/features.md) in mdv for a guided tour of
everything it can show.

### Keyboard shortcuts

Press **F1** in mdv to see them all.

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
| Middle click in the preview (not on a link) | Autoscroll like a browser: move the mouse above / below the mark, faster the farther away; click or press a key to stop |
| Shift+wheel, horizontal wheel / touchpad | Scroll a code block with long lines sideways (mouse over it) |
| j / k, Ctrl+d / Ctrl+u, Ctrl+b, gg / G | Vim-style scrolling in the preview; counts work (5j, 42G = source line 42) |
| Ctrl+F, / or ?, then n / N or F3 / Shift+F3 | Search the preview forward / backward, then jump between matches (case-insensitive unless the text has a capital); shows "3 of 12" matches and tints them all (Esc clears) |

App shortcuts use Ctrl+Shift, so they never clash with AltGr letters on
Polish and other keyboards or with Neovim's own keys.

## ![](art/png/page@3x.png) What mdv shows

* Headings, paragraphs, block quotes, lists (nested, numbered, task lists),
  horizontal rules, bold, italic, strikethrough and inline code
* GitHub alerts: `> [!NOTE]`, `[!TIP]`, `[!IMPORTANT]`, `[!WARNING]`,
  `[!CAUTION]`
* Tables with column alignment and formatting in cells
* Links of every kind, all clickable: `#heading` links jump within the page
  and links to other `.md` files open in mdv
* Images (PNG, JPG, GIF, BMP, SVG, ...), local or from the web, loaded in the
  background
* Emoji, including skin tones, flags and combined emoji
* Code with syntax highlighting for C, C++, C#, Python, JavaScript, JSON,
  Bash, Rust, Go, Lua, YAML, PowerShell, XML, Bicep, Razor, HTML, CSS,
  Markdown and Gherkin
* LaTeX math (`$x_1$`, `$$...$$`, ` ```math `) typeset like TeX: fractions,
  roots, matrices, aligned equations
* Mermaid flowcharts, sequence and class diagrams and Gantt charts, drawn
  right in the page with no browser or network; other diagram types get a
  button that opens them on mermaid.live or kroki.io
* YAML front matter as a highlighted block, `[[_TOC_]]` tables of contents
* The simple HTML that READMEs use: `<br>`, `<kbd>`, `<sub>` / `<sup>`,
  `<details>`, centred logos, coloured text, image sizes
* Crisp, ClearType-style text on Windows

Not yet: HTML tables, `<pre>` and `<svg>` are shown as source.

## More documentation

| Page | About |
| --- | --- |
| [docs/features.md](docs/features.md) | A tour of everything mdv renders (best read in mdv) |
| [docs/editor.md](docs/editor.md) | The editor pane: Neovim, its config and plugins, the Notepad-style editor |
| [docs/building.md](docs/building.md) | Building from source (Windows and Linux), the installer, versions, CI and releases |
| [docs/winget.md](docs/winget.md) | The winget package |
| [docs/startup.md](docs/startup.md) | How startup is kept fast, and the startup timing log |
| [docs/internals.md](docs/internals.md) | Windows details: console behaviour, text rendering, what is embedded |
| [docs/source-layout.md](docs/source-layout.md) | Which source file does what |
| [docs/pixel-art.md](docs/pixel-art.md) | The PICO-8 pixel art for the icon and this README |

![](art/png/palette-strip@16x.png)

## License

mdv is released under the [MIT License](LICENSE). The fonts, libraries and
grammars it embeds keep their own licenses.
