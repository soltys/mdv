---
name: mdv
description: Show Markdown to the user rendered in mdv, the fast native Markdown viewer installed on this Windows PC. Use when the user asks to view, preview, open or show a Markdown (.md) file, or after you write or update a Markdown document they should read (a plan, README, report, notes, docs).
---

# Showing Markdown with mdv

`mdv` is a Windows Markdown viewer with a Neovim editor. It renders
GitHub-flavoured Markdown: headings, tables, task lists, code with syntax
highlighting, images (local and http/https), links, emoji, YAML front
matter, GitHub alerts (`> [!NOTE]`, `[!TIP]`, `[!IMPORTANT]`, `[!WARNING]`,
`[!CAUTION]`, drawn as coloured callouts), LaTeX math (`$x_1$`, `$$...$$`,
` ```math `, typeset like TeX, with GitHub's `$` rules), `[[_TOC_]]` (a list of
links to the headings) and the simple HTML that READMEs use (`<br>`,
`<kbd>`, `<sub>`/`<sup>`, `<b>`/`<i>`/`<code>`, `<a href>`, `<a name>`,
`<img width>`, `<details>`/`<summary>`, `<h1>`..`<h6>`, `align="center"`,
`<span style="color:..">`).

## Open a file

```powershell
mdv path\to\file.md
```

- mdv is a GUI program: the command returns at once and the window stays
  open. Do not wait for it to exit and do not read its output.
- Each call opens a new window. To show several files, pass them in one call
  and each gets a tab: `mdv README.md docs\plan.md`. Wildcards work in any
  shell: `mdv docs\*.md`.
- File names can also come on stdin, one a line: `fd -e md | fzf | mdv`
  opens what the user picks in fzf, `git diff --name-only -- *.md | mdv`
  opens every changed Markdown file in tabs. mdv reads stdin only when it
  gets no FILE (or FILE is `-`), so always pass a FILE when you are not
  piping names in. Empty stdin (fzf cancelled) opens no window and exits 1.
- Relative paths are resolved from the current directory; links and images
  inside the file are resolved relative to the file, and `/path` links from
  the repository root (the folder with `.git`). `file.cs#L45` links open
  Neovim at that line.
- mdv reloads the file by itself whenever it changes on disk. After you edit
  a file that is already open, do not open it again: the window updates.
- Open a file once, when the user should look at it, not after every edit.

## Options

- `-e`, `--edit`: open with the Neovim editor beside the preview.
- `--dark` / `--light`: force a theme for this run.
- `--sans` / `--serif`: body font for this run.
- Without these, mdv uses what the user chose last time: it remembers the
  theme (light, dark or following Windows), font, zoom, text size, split
  orientation and window place in `%LOCALAPPDATA%\soltys\mdv\settings.ini`. Do not
  pass `--dark` / `--light` / `--sans` unless the user asks; do not edit
  settings.ini.
- `mdv --png FILE.md [-o OUT.png|FOLDER] [--width PX] [--scale N]`: render
  to a PNG without opening a window (FILE.png beside it by default) and
  exit; this one waits and prints the output path. Useful to check how a
  document renders, or to give the user a picture. Uses the theme and font
  options given, not the saved settings.
- `mdv --help` prints every option and shortcut; `mdv --version` the version.

## Notes

- mdv draws Mermaid flowcharts, sequence and class diagrams and Gantt charts itself (a button on
  the block switches to the source code). Other Mermaid types, PlantUML and
  other diagrams stay as code with a button that opens them on mermaid.live
  or kroki.io.
- HTML that mdv cannot draw (`<table>`, `<pre>`, `<svg>`) is shown as source;
  comments, `<script>` and `<style>` are hidden. `<details>` is always shown open.
- Prefer GitHub alerts over bold "Note:" paragraphs when writing Markdown
  the user will read in mdv.
- If `mdv` is not on PATH, it is in mdv's install folder, by default
  `%LOCALAPPDATA%\soltys\mdv\mdv.exe`.
- In the window: F1 lists shortcuts, Ctrl+Shift+T shows an outline,
  Ctrl+F searches, Ctrl+= / Ctrl+- zoom, Ctrl+Shift+= / Ctrl+Shift+-
  change the text size, F7 or the Aa button switches the font, F8 or the sun /
  moon button in the title bar switches light / dark, F12 saves the whole
  page as a PNG.
