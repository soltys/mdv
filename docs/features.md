---
title: mdv feature tour
description: >
  Everything mdv can render, in one file.
date: 2026-11-10
draft: false
tags: [markdown, viewer, neovim]
author:
  name: Paweł Sołtysiak
  links:
    repo: https://github.com/soltys/mdv
aliases:
  - features
  - tour
---

# mdv feature tour 🚀

This file shows everything **mdv** can render. Open it with `mdv.exe docs\features.md`
to view it, then press `Ctrl+Shift+S` (or start with `mdv.exe -e`) to edit it beside the preview, which
follows as you type. Without Neovim 0.12 or newer, mdv edits in a built-in
Notepad-style editor in the same place (and says which version it found).

## Keyboard shortcuts

| Shortcut | What it does |
| :--- | :--- |
| `F1` | Show / hide a list of all shortcuts, grouped by topic (scroll it with the wheel, arrows, PgUp / PgDn, Home / End when the window is small; it follows the preview zoom, and `Ctrl+=` / `Ctrl+-` / `Ctrl+0` or `Ctrl+wheel` resize it while open; any other key closes it) |
| `F2` | Copy the full path of the open file |
| `F5` | Reload the file from disk (through Neovim when it runs; unsaved edits are kept). mdv also reloads by itself when the file changes on disk |
| `F7` | Switch the text between Source Serif 4 (the default) and Open Sans (also `--sans`, or the **Aa** button in the title bar, left of minimize) |
| `F8` | Switch between the light and dark theme (also `--light` / `--dark`, or the sun / moon button in the title bar). mdv keeps the choice; switching back to the theme Windows uses makes mdv follow Windows again |
| `F12` | Save the whole rendered document as a PNG image (also without a window: `mdv --png FILE`, see [Saving as PNG](#saving-as-png)) |
| `Ctrl+Shift+O` | Switch the split between side by side and stacked |
| `Ctrl+Shift+S` | Split on/off (off shows only the preview, the default) |
| `Ctrl+Shift+X` | Swap which side the editor is on |
| `Ctrl+Shift+E` | Editor only on/off |
| `Ctrl+Shift+T` | Outline on/off: every heading in a panel left of the preview; click one to jump, the section on screen is marked |
| `Ctrl+Shift+Tab` | Move keyboard focus between editor and preview |
| `Ctrl+Shift+N` | Open files, each in a new tab (several can be picked) |
| `Ctrl+O` | Open files (when the preview has focus) |
| `Ctrl+Tab` / `Ctrl+PgDn`, `Ctrl+PgUp` | Next / previous tab (`Ctrl+Shift+Tab` is previous too while only one pane is shown) |
| `Ctrl+1` ... `Ctrl+8`, `Ctrl+9` | Tab 1 to 8, the last tab (when the preview has focus) |
| `Ctrl+Shift+PgUp` / `Ctrl+Shift+PgDn` | Move the tab left / right (dragging a tab works too) |
| `Ctrl+W`, `Ctrl+F4` | Close the tab (`Ctrl+W` when the preview has focus); also the tab's × button or a middle click |
| `Ctrl+click`, middle click on a link | Open a linked Markdown file in a new tab behind this one |
| `Ctrl+Q` | Quit (when the preview has focus) |
| `Alt+Left` / `Alt+Right`, mouse side buttons | Back / forward after following a link, jumping to a heading or opening a file |
| `Ctrl+A` | Select all text in the preview |
| `Ctrl+C` | Copy the selection as rich text: pasting into Word, Outlook or a browser keeps headings, lists, links, tables and code colours |
| `Ctrl+Shift+C` | Copy the selection as plain text |
| Diagram / code button on a drawn Mermaid block | Switches that block between the diagram and its source code (per block; kept while the file is edited or reloaded) |
| Open-diagram button on a diagram code block | Shown while the mouse is on the block. Opens a `mermaid` block in the mermaid.live editor and `plantuml`, `dot`/`graphviz`, `d2`, `ditaa`, `vega-lite`, `wavedrom`, ... blocks as an SVG on kroki.io, in the browser |
| Copy button on a code block | Hover a code block and click the button in its top-right corner to copy its code as plain text (no fences, no language name); a check mark and a toast confirm it |
| Mouse drag | Select text in the preview; Shift+click extends it |
| `PgUp` / `PgDn` / `Space` / `Home` / `End` | Scroll the preview (when it has focus); the editor follows |
| `Ctrl+wheel`, `Ctrl+=` / `Ctrl+-` / `Ctrl+0` | Zoom the preview in / out / back to 100% (50% to 300%) |
| `Ctrl+Shift+=` / `Ctrl+Shift+-` / `Ctrl+Shift+0` | Preview text size, 10 to 32 px / back to 16 px; zoom multiplies it, remembered between runs |
| `j` / `k`, `Ctrl+d` / `Ctrl+u`, `Ctrl+b`, `gg` / `G` | Vim-style scrolling in the preview; counts work (`5j`, `42G` jumps to source line 42) |
| Middle click (not on a link) | Autoscroll, like a browser: a round mark stays where you clicked and the preview scrolls up or down while the mouse is above or below it, faster the farther away. Click, press a key or turn the wheel to stop; hold the middle button and drag to scroll only until you let go |
| `Shift`+wheel, horizontal wheel / touchpad | Scroll the code block under the mouse sideways when its lines are wider than the box (a thin bar at its bottom shows where you are) |
| `Ctrl+F`, `/` or `?`, then `n` / `N` or `F3` / `Shift+F3` | Search the preview forward / backward (Enter keeps the match, Esc cancels), then jump between matches. The search bar shows which match is selected and how many there are ("3 of 12"); `n` / `N` show it in a toast. Every match is tinted yellow, the selected one blue; `Esc` in the preview stops the tint |

Everything else typed in the editor goes to Neovim. Closing the window asks
Neovim to quit, so unsaved changes are never lost silently.

## Window

On Windows mdv draws its own title bar in the theme's colours (it follows `F8`):
mdv's icon, the full path of the open file (shortened from the left when the
window is narrow, so the file name stays visible) with a copy button after it
that copies the full path like `F2`, a sun / moon button that switches between
the light and dark theme like `F8` (it shows the theme a click switches to), an
**Aa** button that switches the font like `F7`, while only one file is open a
**+** button left of the sun / moon that opens files in new
tabs like `Ctrl+O` (with more files the tab strip has its own **+**), and minimize / maximize / close buttons in the
Windows 11 style (the close button turns red on hover). It is still a normal
Windows window underneath, so everything native keeps working: drag the bar to
move, double-click it to maximize, drag to a screen edge to snap, hover the
maximize button for **Snap Layouts**, right-click the bar (or click the icon) for
the system menu, resize from any edge, rounded corners and the shadow. The
title fades when the window is not focused. Resting the mouse on a button shows a tooltip
(minimize, close, the copy, theme and **Aa** buttons, and code blocks' copy buttons).

mdv remembers between runs the theme (light, dark, or following Windows), the
font, the preview zoom and text size, the split's orientation and editor side, and the
window's place and size (and whether it was maximized). They are saved in
`%LOCALAPPDATA%\soltys\mdv\settings.ini` (next to mdv.exe in a default install) when mdv closes. A theme or font given on the
command line (`--dark`, `--sans`, ...) is for that run only.
settings.ini also has a line mdv never changes by itself: `renderer=default`
draws with Direct3D 11, and `renderer=software` (edit it by hand, with mdv
closed) forces SDL's software renderer, which needs no GPU driver but draws
text in grayscale instead of ClearType. mdv still opens
as a viewer: Neovim starts only when the editor is asked for.

The preview has a thin scroll bar on its right edge, in the theme's colours. It
widens when the mouse comes near it: drag the thumb to scroll, or click above or
below it to move a page. While a long document is still being laid out in the
background, the thumb size is an estimate and settles once layout finishes.

## Tabs

Every open file has a tab. Open several at once with `mdv.exe a.md b.md` (or
`mdv.exe docs\*.md`: mdv expands `*` and `?` itself), by picking several files in
the open dialog, by dropping several on the window, or by `Ctrl+click`ing a
link to another Markdown file, like [the README](../README.md). The tab strip
sits under the title bar and only appears once a second file is open. The tab
on screen has the page's background and an accent line on top; hover a tab for
its full path, click its × (or middle-click it) to close it, drag it to move it,
and use the + after the last tab to open more. With many tabs they shrink, and
then the wheel scrolls the strip.

Each tab remembers where it was scrolled and has its own back / forward history.
Only the first file is read before the window appears; the rest are read in the
background right after, so switching is instant. A tab in the background is read
again when it is shown if its file changed meanwhile. With the editor running, every
tab is a buffer in the same Neovim, so switching tabs switches buffers (unsaved
edits stay in their buffer), and `:bnext` or `gf` in Neovim shows that file's tab.


### Picking a file with fzf

With no file on the command line and stdin coming from a pipe, mdv reads the
file names from stdin, one a line, so any picker can choose what it opens:

```
fd -e md | fzf | mdv          # the file you pick in fzf
fd -e md | fzf -m | mdv       # several (Tab in fzf), one tab each
mdv < list.txt                # every file named in list.txt
fd -e md | fzf | mdv a.md -  # - adds the picked file to the ones named
```

Press Esc in fzf and mdv opens no window. The shell gets its prompt back as
soon as the window is up, the same as `mdv file.md`.

## Saving as PNG

`F12` saves the whole document, not just the part on screen, as one PNG image.
Its width is always the text column with its margins (984 pixels at 100%, times
the display scale and zoom), whether the window is maximized, small or split.
The same picture can be made without opening a window at all, from a script or
a build:

```powershell
mdv --png README.md                       # README.png beside it
mdv --png --dark --scale 2 -o shot.png README.md
mdv --png -o pictures\ docs\*.md          # one PNG per file into pictures
```

`--png` waits until everything is ready before it saves: code is highlighted,
Mermaid diagrams are drawn, and images are loaded, downloads included. Text is
anti-aliased in grayscale, and the picture has no scroll bar, buttons or
selection. By default it is as wide as the preview's text column with its
margins (984 pixels); `--width` sets another width and `--scale` the pixel
density (2 for a sharp picture on a 200% screen). `--light`, `--dark`, `--sans`
and `--serif` work as usual; without a theme option mdv follows Windows. Each
saved file is printed as `input -> output (width x height)`; problems go to
stderr and make the exit code 1. cmd and PowerShell wait for it like for any
command line tool, while `mdv file.md` still gives the prompt back at once.

## Front matter

The YAML block between the `---` lines at the very top of this file is
front matter. mdv shows it at the top of the preview as a YAML code block
labelled `frontmatter`, without the `---` lines, highlighted like any other code, so nested data
keeps its indentation (scroll up to see it). This is the source:

```yaml
---
title: mdv feature tour
description: >
  Everything mdv can render, in one file.
date: 2026-11-10
draft: false
tags: [markdown, viewer, neovim]
author:
  name: Paweł Sołtysiak
  links:
    repo: https://github.com/soltys/mdv
aliases:
  - features
  - tour
---
```

- Keys, strings, numbers, booleans, dates, lists and comments are coloured
  by tree-sitter-yaml, in the same Catppuccin palette as other code blocks.
- `http://` and `https://` URLs in front matter are links: underlined in
  their YAML colour, with a hand cursor on hover; click opens them in the
  browser (the `repo:` link above, at the top of the preview).
- Fenced ` ```yaml ` / ` ```yml ` blocks are highlighted the same way.
- TOML front matter (`+++`) is hidden.

## Table of contents

A paragraph that is only `[[_TOC_]]` (the Azure DevOps wiki marker) becomes
a nested list of links to every heading of the file, indented by heading
level. Each entry jumps to its heading, like the outline panel
(`Ctrl+Shift+T`):

```markdown
[[_TOC_]]

# Overview
## Install
```

## Headings

# Heading 1
## Heading 2
### Heading 3
#### Heading 4
##### Heading 5
###### Heading 6

Setext heading
--------------

## Inline formatting

Plain text, *italic*, _also italic_, **bold**, __also bold__, ***bold italic***,
~~strikethrough~~, `inline code`, and **bold with `code` inside**.

Escapes: \*not italic\*, \`not code\`, \# not a heading.

Entities: &copy; &amp; &lt;tag&gt; &mdash; &hellip; &#8364; &#x1F600;
&check; &cross; &larr; &rarr; &le; &ge; &plusmn; &Omega; &frac12; &laquo;&nbsp;&raquo;,
and spaces: a&ensp;b&emsp;c&thinsp;d. mdv knows the HTML 4 names and the
common HTML5 ones; an unknown `&name;` stays as written.

Text that only looks like HTML stays text: <HIGH / LOW>, <value, to be added>,
{{placeholder}}.

A line ending with a backslash\
breaks here, and so does one ending with two spaces  
like this one.

Polish text: Zażółć gęślą jaźń. ZAŻÓŁĆ GĘŚLĄ JAŹŃ.

## Links

- Inline link: [Neovim](https://neovim.io)
- Link with a title: [SDL](https://libsdl.org "Simple DirectMedia Layer")
- Reference link: [tree-sitter][ts] and a collapsed one: [Open Sans][]
- Autolink: <https://github.com/soltys/mdv>
- E-mail: <someone@example.com>
- Bare URLs, like on GitHub: https://libsdl.org, www.neovim.io and someone@example.com
- Linked image (a badge): [![bolt](../art/png/bolt@2x.png)](https://github.com/soltys/mdv)
- Inline HTML: <a href="https://www.harfbuzz.org">HarfBuzz</a>
- Relative link to another Markdown file: [README](../README.md)

[ts]: https://tree-sitter.github.io/tree-sitter/
[open sans]: https://fonts.google.com/specimen/Open+Sans

- In-page anchor: [jump to the tables](#tables), or [back to the top](#mdv-feature-tour-)
- Anchor in another file: [README's usage section](../README.md#-usage)
- HTML anchor: [jump to the HTML section's target](#html-target), an `<a name="...">`
  or any tag's `id="..."` further down
- From the repository root: [README](/README.md) (the folder that holds `.git`,
  as on GitHub and Azure DevOps)
- A source file at a line: [app.c, line 42](../src/app/app.c#L42)
- A folder: [the art folder](../art/)

Click a link in the preview to open it: web and `mailto:` links open in
their default app, `www.` links in the browser; other `scheme:` links ask
first, since they start whatever app registered the scheme. Links to `.md` files open in mdv, and
`#anchors` jump to the heading with that GitHub-style anchor (lower case,
punctuation dropped, spaces as hyphens, `-1`, `-2` for repeated titles) or
to an HTML `<a name>` / `id`. `Alt+Left` comes back.

- A link that starts with `/` is read from the repository root: the nearest
  folder above the file that holds `.git` (without one, from the drive root).
  Images work the same way.
- `file.cs#L45` (also `#L45-L50`) opens the file in Neovim at that line, in
  a console window of its own; without Neovim 0.12 or newer on `PATH` the
  file opens in its default app.
- A link to a folder opens its `README.md` in mdv, or the folder in
  Explorer when it has none.
- Other files (`.cs`, `.json`, `.pdf`, ...) open in their default app.
  Files Windows would run rather than show (`.exe`, `.bat`, `.ps1`, `.lnk`,
  `.js`, `.msi`, ...) and files on another computer's share
  (`\\server\share\...`) ask first: the document may come from anyone.
  Images on another computer's share are not loaded.

Resting the mouse on a link shows where it goes in the preview's bottom-left
corner, like a browser's status bubble (bottom right while the mouse is near
that corner).

## Emoji

Emoji use Noto Color Emoji, in the preview and in the editor:

- Single: 😀 🎉 ❤️ ✅ ⭐ 🔥
- Status and markers: ✅ ❌ ⚠️ ⛔ ❓ ➕ 🔴 👀 🔍
- Documents and reports: 📄 📋 📊 ⏭️
- Without variation selector: ⚠ ⏭
- Skin tones: 👍🏻 👍🏽 👍🏿
- Sequences: 👨‍👩‍👧 🧑‍💻 🏳️‍🌈
- Flags: 🇵🇱 🇺🇦 🇪🇺
- Keycaps: 1️⃣ #️⃣

## Math

LaTeX math between dollar signs, as on GitHub: inline $x_1$, $\Delta_{y}$,
$a \le b$, $e^{i\pi} + 1 = 0$, $\sqrt{x^2 + y^2}$ and $\alpha \in \mathbb{R}$,
and display math on its own lines, centred:

$$
\frac{y_2 - y_1}{x_2 - x_1} \ge 1
$$

```math
\sum_{i=1}^{n} i = \frac{n(n+1)}{2}
```

Formulas are typeset the way TeX does it, with the sizes and gaps of the
OpenType MATH table of Noto Sans Math. Inline: the quadratic formula
$x = \frac{-b \pm \sqrt{b^2 - 4ac}}{2a}$ and $\sum_{k=1}^{n} k = \frac{n(n+1)}{2}$.

**Gaussian integral and Basel problem**

$$\int_{-\infty}^{\infty} e^{-x^2}\,dx = \sqrt{\pi} \qquad \sum_{n=1}^{\infty} \frac{1}{n^2} = \frac{\pi^2}{6}$$

**Limits, binomials, nested roots**

$$\lim_{n \to \infty} \left(1 + \frac{1}{n}\right)^{n} = e \qquad \binom{n}{k} = \frac{n!}{k!\,(n-k)!} \qquad \sqrt[3]{1 + \sqrt{2 + \sqrt{3}}}$$

**Normal distribution**

$$f(x) = \frac{1}{\sigma\sqrt{2\pi}} \exp\left( -\frac{1}{2} \left( \frac{x - \mu}{\sigma} \right)^{2} \right)$$

**Matrices and cases**

$$\begin{pmatrix} a & b \\ c & d \end{pmatrix}^{-1} = \frac{1}{ad - bc} \begin{bmatrix} d & -b \\ -c & a \end{bmatrix} \qquad |x| = \begin{cases} x & \text{if } x \ge 0 \\ -x & \text{otherwise} \end{cases}$$

**Aligned derivation**

```math
\begin{aligned}
\nabla \cdot \vec{E} &= \frac{\rho}{\varepsilon_0} \\
\nabla \times \vec{B} &= \mu_0 \vec{J} + \mu_0 \varepsilon_0 \frac{\partial \vec{E}}{\partial t}
\end{aligned}
```

**Braces, accents and alphabets**

$$\underbrace{1 + 2 + \cdots + n}_{n \text{ terms}} \quad \overbrace{a + b}^{\text{pair}} \quad \hat{x},\ \vec{v},\ \widetilde{abc},\ \overline{z} \quad \mathbb{R},\ \mathcal{L},\ \mathfrak{g},\ \mathbf{F}$$

| Name | Formula |
|---|---|
| Euler | $e^{i\theta} = \cos\theta + i\sin\theta$ |
| Fourier | $\hat{f}(\xi) = \int f(x)\, e^{-2\pi i x \xi}\,dx$ |
| Set builder | $\left\{ x \in \mathbb{R} \mid x^2 < 2 \right\}$ |

Also there: `\binom`, `\sqrt[n]`, `\left( \middle| \right)`, `\big` to
`\Bigg`, accents (`\hat`, `\vec`, `\widehat`, `\overline`), `\overbrace` /
`\underbrace` with labels, `\overset` / `\underset`, primes, `\not`,
`\boxed`, `\text{..}`, `\operatorname`, `\mathbb`, `\mathcal`, `\mathfrak`,
`\mathbf`, `\mathsf`, `\mathtt`, spaces (`\,` `\quad` `\hspace`), `\displaystyle`
and friends. Commands mdv does not know are shown as written. Selecting and
copying a formula copies its LaTeX.

GitHub's rule decides what is math: no space right after the opening `$` or
before the closing one, and no digit right after the closing `$`. So
PowerShell's $env:PATH and $x stay text, and so do prices like $5 and $10.

## Lists

- Unordered item
- Another item with a long line that wraps when the preview is narrow, so you can
  see how continuation lines line up
  - Nested item
    - Deeper item
* A different bullet character

1. Ordered item
2. Second
   1. Nested ordered
3. Third

### Task list

- [x] Fast cold start
- [x] Neovim editor
- [ ] Your next feature

## Block quotes

> A quote with **formatting** and a [link](https://example.com).
>
> > A nested quote.

### Alerts

GitHub's alerts: a block quote whose first line is `[!NOTE]`, `[!TIP]`,
`[!IMPORTANT]`, `[!WARNING]` or `[!CAUTION]` gets a coloured bar and a title
with GitHub's icon.

> [!NOTE]
> Useful information that users should know, even when skimming content.

> [!TIP]
> Helpful advice for doing things better or more easily.

> [!IMPORTANT]
> Key information users need to know to achieve their goal.

> [!WARNING]
> Urgent info that needs immediate user attention to avoid problems.

> [!CAUTION]
> Advises about risks or negative outcomes of certain actions.

## Code

Inline `code` and fenced blocks with syntax highlighting. Move the mouse over
a block and click the button in its top-right corner to copy its code. The
language after the opening fence picks the grammar, and every language in
the document is highlighted, however many there are:

| Language   | Fence names |
|------------|-------------|
| C          | `c` `h` |
| C++        | `cpp` `c++` `cc` `cxx` `hpp` `hh` `h++` |
| C#         | `csharp` `cs` `c#` `c-sharp` |
| Python     | `python` `py` `python3` `py3` `gyp` |
| JavaScript | `javascript` `js` `jsx` `mjs` `cjs` `node` |
| JSON       | `json` `jsonc` `json5` `geojson` |
| Bash       | `bash` `sh` `shell` `zsh` `console` `shellscript` |
| Rust       | `rust` `rs` |
| Go         | `go` `golang` |
| Lua        | `lua` `luau` |
| YAML       | `yaml` `yml` `frontmatter` |
| PowerShell | `powershell` `ps1` `psm1` `psd1` `pwsh` `posh` |
| XML        | `xml` `xsd` `xsl` `xslt` `xhtml` `svg` `rss` `atom` `xaml` `axaml` `csproj` `vbproj` `fsproj` `vcxproj` `props` `targets` `nuspec` `resx` `plist` `wsdl` `manifest` |
| Bicep      | `bicep` `bicepparam` |
| Razor      | `razor` `cshtml` `blazor` (HTML parts stay mostly plain) |
| Markdown   | `markdown` `md` `mkd` `mdown` (fenced blocks inside are highlighted in their own language) |
| HTML       | `html` `htm` (`<style>` as CSS, `<script>` as JavaScript) |
| CSS        | `css` |
| Gherkin    | `gherkin` `feature` `cucumber` |
| Math       | `math`: drawn as a formula, see [Math](#math) |

```c
#include <stdio.h>

/* Comments, keywords, strings, numbers */
int main(void) {
    const char *msg = "hello";
    for (int i = 0; i < 3; ++i) printf("%s %d\n", msg, i);
    return 0;
}
```

```python
def greet(name: str) -> str:
    # f-strings and keywords
    return f"Hello, {name}!" if name else None
```

```javascript
const add = (a, b) => a + b;
console.log(`sum: ${add(2, 3)}`);
```

```json
{ "name": "mdv", "fast": true, "version": 1 }
```

```bash
cmake --workflow --preset default && echo "done"
```

```rust
fn main() {
    let v: Vec<u32> = (1..=3).collect();
    println!("{:?}", v);
}
```

```lua
local function hello(name)
  return "hi " .. name -- comment
end
```

```cs
public class Hello { static void Main() => System.Console.WriteLine("hi"); }
```

```cpp
template <typename T> T twice(T x) { return x * 2; }
```

```yaml
name: mdv
fast: true   # comment
langs: [c, go, xml]
```

```powershell
Get-ChildItem *.md | ForEach-Object { mdv --png $_.FullName -o out\ }
```

```go
func main() {
	for i := 0; i < 3; i++ {
		fmt.Println("hi", i) // comment
	}
}
```

```xml
<?xml version="1.0" encoding="utf-8"?>
<Project Sdk="Microsoft.NET.Sdk">
  <!-- comment -->
  <PropertyGroup Condition="'$(Configuration)' == 'Release'">
    <TargetFramework>net8.0</TargetFramework>
  </PropertyGroup>
</Project>
```

```bicep
@description('Storage account name')
param name string = 'st${uniqueString(resourceGroup().id)}'

resource sa 'Microsoft.Storage/storageAccounts@2023-01-01' = {
  name: name
  location: resourceGroup().location
  sku: { name: 'Standard_LRS' }
}
```

```razor
@page "/counter"
<p>Current count: @currentCount</p>
@if (currentCount > 3)
{
    <p>Big!</p>
}
@code {
    private int currentCount = 0; // C# comment
}
```

````markdown
# A heading with `code`

- A list item with **bold**, *italic* and a [link](https://example.com)
> A quote

```csharp
var x = 1;
```
````

```html
<!DOCTYPE html>
<div class="note"><span>Hello</span></div>
<style>p { color: blue; }</style>
<script>const answer = 42;</script>
```

```css
.note { color: red; font-size: 90%; }
@media screen { #id > a:hover { margin: 0 auto; } }
```

```gherkin
@smoke
Feature: Open a file
  # Steps are coloured by kind
  Scenario Outline: Open <name>
    Given a file "<name>" exists
    When the user opens it 3 times
    Then it is shown
    Examples:
      | name    |
      | README  |
```

    Indented code block
    (four spaces)

## Diagrams

mdv draws Mermaid **flowcharts** (`graph` / `flowchart`), **sequence
diagrams** (`sequenceDiagram`), **class diagrams** (`classDiagram`) and
**Gantt charts** (`gantt`) itself, in the code block colours of the theme.
Nothing goes to the network for them. A diagram wider than the page is drawn
smaller (down to 11 px text) and then scrolls sideways like a long code line.

Flowcharts: directions `TD`/`TB`/`BT`/`LR`/`RL`, every node shape
(`[ ]` `( )` `([ ])` `[[ ]]` `[( )]` `(( ))` `((( )))` `> ]` `{ }` `{{ }}`
`[/ /]` `[\ \]` `[/ \]` `[\ /]`, and `id@{ shape: ... }`), solid, dotted
(`-.->`), thick (`==>`) and invisible (`~~~`) links with arrow, circle (`--o`)
and cross (`--x`) ends, both-way arrows, longer links (`--->`), link text
(`-->|text|` and `-- text -->`), chains and `&`, subgraphs, `style`,
`classDef`/`class`/`:::`, `linkStyle`, `<br>` in labels and a front-matter
`title`. The layout is layered like Mermaid's own (dagre): cycles broken,
ranks, crossings reduced; subgraphs side by side never overlap. Subgraph
`direction` is ignored.

Labels in every diagram may use `<b>`/`<strong>`, `<i>`/`<em>` and `<small>`
(other inline tags like `<span>` or `<u>` are dropped), `<br>`, a written `\n`
for a line break, and entities (`#quot;`, `&lt;`, `#9829;`).

Sequence diagrams: `participant`/`actor` with `as` aliases, all arrow types
(`->`, `-->`, `->>`, `-->>`, `-x`, `--x`, `-)`, `--)`, `<<->>`), activations
(`+`/`-` and `activate`/`deactivate`), notes (left of, right of, over one or two),
`loop`, `alt`/`else`, `opt`, `par`/`and`, `critical`/`option`, `break`, `rect`,
`autonumber` and `title`.

Class diagrams: `class` with a `{ }` body or `Name : member` lines, labels
(`class A["..."]`), generics (`List~int~` drawn as `List<int>`),
`<<interface>>`-style annotations, attributes and methods in their own
compartments (methods get ` : type` before the return type, abstract `*` ones
are italic), every relation (`<|--` inheritance, `*--` composition, `o--`
aggregation, `-->` association, `..>` dependency, `..|>` realization, `--`,
`..`, either way round) with `: label` and `"1" --> "*"` cardinalities,
`note for` / `note`, `namespace`, `direction`, `style`, `classDef`,
`cssClass` and `:::`. Laid out like flowcharts.

Gantt charts: `title`, `dateFormat` (`YYYY-MM-DD` and other `YYYY MM DD HH mm ss`
patterns, or `X`/`x` for plain numbers), `axisFormat` (`%Y %m %d %e %b %B %a
%H %M %S %s ...`), `section`s, tasks with `done`/`active`/`crit`/`milestone`,
ids, start dates or `after id`, end dates, `until id` or durations
(`3d`, `12h`, `2w`). The axis ticks fall on round days, weeks, months or
numbers.

Other Mermaid diagram types (state, ER, pie, ...) stay as code.
A drawn diagram has a button in its top-right corner (`</>` over the diagram,
a tree icon over the code) that switches the block between the diagram and its
source code; the switch is per block and survives live reloads.
Every diagram code block, drawn or not, has a button with an arrow (↗) in its
top-right corner that opens it in the browser: `mermaid` blocks in the
[mermaid.live](https://mermaid.live) editor,
everything else that [Kroki](https://kroki.io) knows (`plantuml`/`puml`,
`c4plantuml`, `dot`/`graphviz`, `d2`, `dbml`, `ditaa`, `erd`, `excalidraw`,
`nomnoml`, `pikchr`, `structurizr`, `svgbob`, `tikz`, `vega`, `vega-lite`,
`wavedrom`, `wireviz`, `bpmn`, `blockdiag`, `seqdiag`, ...) as an SVG on
kroki.io. Like the copy button, these buttons show while the mouse is on the
block. The diagram source is packed into the link itself (zlib + base64), so
those sites receive it when the link opens. The copy button copies the source.

```mermaid
graph LR
  A[Markdown] --> B{mdv}
  B --> C[Preview]
  B --> D[Neovim]
```

```mermaid
sequenceDiagram
  actor You
  You->>+mdv: open notes.md
  mdv->>mdv: parse, lay out
  mdv-->>-You: first frame
  Note over You,mdv: diagrams are laid out with the block
```

```mermaid
classDiagram
  class Shape {
    <<abstract>>
    +string name
    +Area() double*
  }
  class Circle {
    +double radius
    +Area() double
  }
  class Canvas["<b>Canvas</b><br><small><i>owns the shapes</i></small>"]
  Shape <|-- Circle
  Canvas "1" *-- "0..*" Shape : draws
  note for Circle "radius in pixels"
```

```mermaid
gantt
  title Release plan
  dateFormat YYYY-MM-DD
  section Build
  Parser          :done, p1, 2026-01-05, 10d
  Layout          :active, l1, after p1, 2w
  section Ship
  Release         :milestone, after l1, 0d
```

```dot
digraph { mdv -> SDL3; mdv -> "tree-sitter"; mdv -> Neovim }
```

## Tables

| Left | Center | Right |
| :--- | :----: | ----: |
| `code` | **bold** | 1 |
| a longer cell that wraps when space runs out | *italic* | 22 |
| 😀 emoji | [link](https://example.com) | 333 |
| `a \| b` (escaped pipe in code) | a\|b | `x` |

A `\|` in a cell is a pipe that does not end the cell, also inside code, as
on GitHub.

## Images

Local images (PNG, JPG, GIF, BMP, SVG, QOI, ...) are loaded in the background,
relative to the Markdown file:

![mdv logo](mdv-logo.svg)

Remote `http://` and `https://` images are downloaded in the background
(WinHTTP, using the system proxy settings). The alt text shows until the
image arrives, and stays if the download fails or the server does not answer
with an image:

Remote image:

![mdv folder sprite](https://picsum.photos/200/300)

Image which does not exists:

![remote image that does not exist](https://example.com/image.png)

## Horizontal rule

---

## HTML

Simple HTML, as GitHub READMEs use it: <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd>,
H<sub>2</sub>O, E = mc<sup>2</sup>, <b>bold</b>, <i>italic</i>, <del>deleted</del>,
<code>code</code>,<br>a line break, and `<img src width height>`. Comments are hidden.<!-- like this one -->

<p align="center">A centred paragraph (<code>&lt;p align="center"&gt;</code>), for logos and badges.</p>

<details>
<summary>Details are shown open, the summary in bold</summary>

Markdown inside `<details>` works as usual.

</details>

<div align="center">

*A Markdown caption inside `<div align="center">` … `</div>`: centred too.*

</div>

Colours from report templates: <span style="color: #d33; font-size: 90%">a red span</span>
and <font color="green">a green font tag</font> (colours too close to the
background use the normal text colour).

<a name="html-target"></a>
The [HTML anchor link](#html-target) above jumps here: `<a name="...">` and
`id="..."` on any tag are jump targets.

HTML that mdv cannot draw, such as `<table>`, `<pre>` and `<svg>`, is shown as source.

That's everything. 🎉
