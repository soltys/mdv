# The editor pane

mdv opens as a viewer. Press Ctrl+Shift+S (or start mdv with `-e`) to bring
an editor in beside the preview: Neovim when it is installed, otherwise a
Notepad-style editor. This page explains both.

## Neovim

mdv needs Neovim 0.12 or newer, because its config installs plugins with the
built-in `vim.pack`. Neovim is only launched when you first ask for the
editor, so a plain view never runs it. Before attaching, mdv asks the fresh
`nvim --embed` for its version over RPC (`nvim_get_api_info`, answered before
any config is sourced, so no second process); an older Neovim is stopped
again and mdv tells you which version it found.

All tabs share one Neovim: each tab is a buffer, and switching tabs switches
the buffer. App shortcuts use Ctrl+Shift so they never clash with Neovim's
own keys; everything else goes to Neovim. Closing the window sends `:qa` to
Neovim, so unsaved changes are never dropped silently.

## Notepad-style editor

Without Neovim (not installed, too old, or it fails to start) mdv uses a
Notepad-style editor in the same place instead: the Windows rich edit
control in plain-text mode (what Windows 11's Notepad is built on) as a child
of mdv's window, in Roboto Mono and the preview's colours. It works like
Notepad (no wrapping, multi-level undo, Ctrl+S saves, keeping the file's
line ends and BOM), the preview follows as you type and scrolling stays in
sync. mdv's own shortcuts still work while it has focus. Each tab keeps its
unsaved text, and closing mdv asks whether to save it. Start mdv with
`--notepad` to use it even with Neovim installed. Where neither editor is
available, mdv stays a viewer and says why when you ask for the editor.

## Neovim config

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
