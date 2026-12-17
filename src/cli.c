/* Command line: mdv [options] [file.md ...], --help and --version.
 *
 * mdv.exe is a console program that gets no console of its own (manifest:
 * consoleAllocationPolicy detached). Text goes to stdout / stderr when
 * redirected (mdv --help > help.txt, | more), otherwise to the console of
 * the shell mdv was started from, which waits for it; with no console at
 * all (Explorer, a shortcut) into a message box. */
#include "cli.h"
#include "timing.h"
#include "version.h"

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <stdio.h>
#endif

#ifndef MDV_VERSION
#define MDV_VERSION "0.0.0-dev"
#endif

static const char HELP[] =
"mdv " MDV_VERSION " - a fast Markdown viewer with a Neovim editor\n"
"\n"
"USAGE\n"
"    mdv [OPTIONS] [FILE...]\n"
"\n"
"    mdv opens FILE as rendered Markdown. With several files each one gets a\n"
"    tab of its own. Without FILE it shows an empty window: open files with\n"
"    Ctrl+O, Ctrl+Shift+N, or by dropping them on the window.\n"
"\n"
"ARGUMENTS\n"
"    FILE                Markdown file to open (.md, .markdown, .mdown, .mkd,\n"
"                        .mkdn, or any text file). Relative paths are relative to\n"
"                        the current directory; links and images inside the file\n"
"                        are resolved relative to the file itself. Give\n"
"                        several to open them in tabs: the first is shown,\n"
"                        the others are read in the background once it is\n"
"                        on screen. A file given twice gets one tab. * and ?\n"
"                        in the file name are expanded by mdv (cmd and\n"
"                        PowerShell leave them as they are): docs\\*.md opens\n"
"                        every .md file in docs, in name order.\n"
"    -                   Read the file names from stdin, one a line. Without\n"
"                        any FILE mdv does that by itself when stdin is a pipe\n"
"                        or a file, so a picker can choose what to open:\n"
"                            fd -e md | fzf | mdv\n"
"                            fd -e md | fzf -m | mdv     (several, in tabs)\n"
"                            mdv < list.txt\n"
"                        Relative names are relative to the current\n"
"                        directory. When stdin holds no name (fzf cancelled\n"
"                        with Esc) mdv opens no window and exits with 1.\n"
"\n"
"OPTIONS\n"
"    -e, --edit          Start with the editor (Neovim) open beside the preview\n"
"                        and keyboard focus in the editor. Neovim is launched\n"
"                        while the window is being created, so this costs no\n"
"                        extra time. Without -e mdv starts as a viewer and only\n"
"                        launches Neovim when the editor is first asked for.\n"
"    --notepad           Edit in the built-in Notepad-style editor instead of\n"
"                        Neovim, even when Neovim is installed. It sits in\n"
"                        mdv's window like Neovim does (Ctrl+S saves) and the\n"
"                        preview follows as you type. Without this option it\n"
"                        is used only when Neovim cannot be started. Windows\n"
"                        only.\n"
"    -l, --light         Use the light theme, whatever the Windows setting.\n"
"    -d, --dark          Use the dark theme, whatever the Windows setting.\n"
"    --theme=THEME       light, dark or system (or auto; the default: follow\n"
"                        Windows' light / dark app mode, also when it changes\n"
"                        while mdv runs). '--theme dark' works too. The last\n"
"                        theme option wins. Theme and font options are for\n"
"                        that run; without them mdv uses what it remembers\n"
"                        from last time (theme, font, zoom, text size, split\n"
"                        orientation, editor side, window place), kept in\n"
"                        %LOCALAPPDATA%\\soltys\\mdv\\settings.ini.\n"
"    --serif             Show the text in Source Serif 4 (the default). F7 or\n"
"                        the Aa button switches while mdv runs.\n"
"    --sans              Show the text in Open Sans instead.\n"
"    --font=FONT         sans or serif, the same as --sans / --serif. The last\n"
"                        font option wins.\n"
"    --png               Render each FILE to a PNG image and exit, without\n"
"                        opening a window: the same picture as F12 (the whole\n"
"                        document, grayscale anti-aliasing, no scroll bar).\n"
"                        notes.md is saved as notes.png beside it. mdv waits\n"
"                        for highlighting, Mermaid diagrams and images\n"
"                        (downloads too, up to 90 s) before saving. Every\n"
"                        saved file is printed; errors go to stderr. Theme\n"
"                        and font options apply. Shells wait for it like for\n"
"                        any command line tool ($LASTEXITCODE, %ERRORLEVEL%).\n"
"    -o, --output=PATH   With --png (and implies it): save to PATH instead.\n"
"                        PATH is a .png file for one FILE, or a folder (one\n"
"                        that exists, or ending in \\) for one PNG per FILE.\n"
"    --width=PX          With --png: picture width in pixels at scale 1\n"
"                        (default 984: the text column with its margins; the\n"
"                        column never gets wider than 920, so more only adds\n"
"                        margin).\n"
"    --scale=N           With --png: pixel density, 0.5 to 4 (default 1).\n"
"                        --scale 2 makes a sharp picture twice as large, like\n"
"                        a 200% screen.\n"
"    --renderer=NAME     Draw with this SDL renderer: direct3d11 (the default\n"
"                        on Windows), direct3d12, opengl or software. The\n"
"                        MDV_RENDERER environment variable sets the same thing\n"
"                        for every start; this option wins over it. Which one\n"
"                        starts fastest depends on the GPU driver: 'software'\n"
"                        loads no GPU driver at all. If NAME fails, mdv uses the\n"
"                        default. '--renderer opengl' works too.\n"
"    --path-add[=DIR]    Add DIR (default: the folder mdv.exe is in) to your\n"
"                        user PATH and exit; --path-remove[=DIR] takes it\n"
"                        away. The installer uses these. Windows only.\n"
"    -h, --help, /?      Show this help and exit (/h and /help work too).\n"
"    -V, --version       Show the version of mdv and the build it came from,\n"
"                        then exit.\n"
"    --                  Treat everything after this as a file name, even if it\n"
"                        starts with '-'.\n"
"\n"
"    Options and FILE can come in any order: mdv -e notes.md, mdv notes.md -e.\n"
"\n"
"WINDOW LAYOUT\n"
"    mdv starts as a viewer: only the rendered Markdown. With the editor shown,\n"
"    the window is split between Neovim and the preview.\n"
"\n"
"    Ctrl+Shift+S        Editor beside the preview on / off (off = viewer only)\n"
"    Ctrl+Shift+E        Editor only on / off\n"
"    Ctrl+Shift+O        Split side by side / stacked (top and bottom)\n"
"    Ctrl+Shift+X        Swap which side (or half) the editor is on\n"
"    Ctrl+Shift+Tab      Move keyboard focus between editor and preview\n"
"    Ctrl+Shift+T        Outline on / off: the document's headings in a panel\n"
"                        left of the preview. Click one to jump to it; the\n"
"                        section on screen is marked as you scroll\n"
"    F1                  Show / hide the list of shortcuts in the window\n"
"\n"
"    Shortcuts use Ctrl+Shift so they never clash with AltGr letters (AltGr is\n"
"    Ctrl+Alt on Windows) or with Neovim's own Ctrl mappings. Clicking a pane\n"
"    also gives it focus.\n"
"\n"
"FILES\n"
"    Ctrl+Shift+N        Open files (file dialog, several can be picked), each\n"
"                        in a new tab; works in both panes\n"
"    Ctrl+O              The same, when the preview has focus\n"
"    Drag and drop       Drop files on the window to open them in new tabs\n"
"    Ctrl+Q              Quit (when the preview has focus)\n"
"    F2                  Copy the full path of the open file to the clipboard\n"
"    F5                  Reload the file from disk, keeping the scroll position.\n"
"                        With the editor running Neovim re-reads it, unless the\n"
"                        buffer has unsaved changes (then nothing is reloaded)\n"
"                        mdv also does this by itself whenever the file changes\n"
"                        on disk (another editor, git, a script), so F5 is\n"
"                        rarely needed\n"
"    Alt+Left / Right    Back / forward after following a link or opening a\n"
"                        file (the mouse's side buttons too); mdv returns to\n"
"                        where you were scrolled\n"
"    F7                  Switch the text between Open Sans and Source Serif 4.\n"
"                        The Aa button in the title bar, left of minimize,\n"
"                        does the same\n"
"    F8                  Switch between the light and dark theme; the sun /\n"
"                        moon button in the title bar does the same. mdv\n"
"                        keeps the choice, also after a restart; switching\n"
"                        back to the theme Windows uses follows Windows again\n"
"    F12                 Save the whole rendered document as a PNG image (asks\n"
"                        where). The image always has the same width (the\n"
"                        text column with its margins, 984 pixels at 100%),\n"
"                        whatever the window's size, times the display scale\n"
"                        and zoom, in the current light / dark theme. The same\n"
"                        picture without a window: mdv --png FILE\n"
"\n"
"TABS\n"
"    Every open file has a tab. The tab strip under the title bar appears\n"
"    once a second file is open; with one file mdv looks as it always did.\n"
"    Each tab keeps its own scroll position and back / forward history, and\n"
"    switching back to a tab is instant. A file already open in a tab is not\n"
"    opened twice: its tab is shown.\n"
"\n"
"    Ctrl+Tab            Next tab (also Ctrl+PgDn)\n"
"    Ctrl+PgUp           Previous tab. Ctrl+Shift+Tab does the same while only\n"
"                        one pane is shown; with the editor beside the preview\n"
"                        it moves the focus between them\n"
"    Ctrl+1 ... Ctrl+8   Tab 1 to 8; Ctrl+9 the last tab (preview focused)\n"
"    Ctrl+Shift+PgUp/Dn  Move the tab left / right; dragging a tab works too\n"
"    Ctrl+W              Close the tab (preview focused); Ctrl+F4 anywhere.\n"
"                        Also the tab's x button or a middle click on it.\n"
"                        Closing the last tab leaves an empty window\n"
"    Ctrl+click          On a link to a Markdown file: open it in a new tab\n"
"                        behind the current one (a middle click too). A plain\n"
"                        click opens it in the same tab\n"
"    +                   The button after the last tab opens files; with one\n"
"                        file open it is in the title bar, left of Aa\n"
"\n"
"    mdv watches the file of the tab on screen for changes. A tab that was\n"
"    in the background is read again when it is shown, if its file changed\n"
"    meanwhile. The editor is one Neovim for all tabs: each tab is a buffer,\n"
"    switching tabs switches the buffer (unsaved edits stay in it), and\n"
"    switching buffers in Neovim (:bnext, gf) shows that file's tab.\n"
"    Closing a tab drops its buffer unless it has unsaved changes.\n"
"\n"
"    With the editor running, files are opened in Neovim and the preview\n"
"    follows its buffer. Closing the window asks Neovim to quit, so unsaved\n"
"    changes are never lost silently: Neovim refuses and tells you why.\n"
"\n"
"PREVIEW: SCROLLING (Vim-style keys work too)\n"
"    Up / Down, j / k            One line up / down (5j: five lines)\n"
"    PgUp / PgDn                 One page up / down\n"
"    Space / Shift+Space         One page down / up\n"
"    Ctrl+d / Ctrl+u             Half a page down / up\n"
"    Ctrl+b                      One page up (Ctrl+F is find)\n"
"    Home / End, gg / G          Start / end of the document\n"
"    42G or 42gg                 Jump to source line 42\n"
"    Mouse wheel                 Scroll the pane under the mouse\n"
"    Ctrl+wheel, Ctrl+= / Ctrl+- Zoom the preview in / out, 50% to 300%\n"
"    Ctrl+0                      Zoom back to 100%\n"
"    Ctrl+Shift+= / Ctrl+Shift+- Preview text size, 10 to 32 px (saved)\n"
"    Ctrl+Shift+0                Text size back to 16 px\n"
"    Shift+wheel                 Scroll a wide code block sideways (a\n"
"                                horizontal wheel or touchpad works too;\n"
"                                a thin bar shows where you are)\n"
"\n"
"PREVIEW: SEARCH\n"
"    Ctrl+F or /         Search forward; the first match is shown as you type\n"
"    ?                   Search backward\n"
"    Enter / Esc         Keep the match / cancel and go back\n"
"    n / N, F3 / Shift+F3  Next / previous match (wraps around, with a message).\n"
"                        The search bar and these show which match it is and\n"
"                        how many there are: \"3 of 12\"\n"
"\n"
"    Search is case-insensitive unless the text contains a capital letter.\n"
"    The current match is selected, so Ctrl+C copies it.\n"
"\n"
"PREVIEW: SELECTING AND COPYING\n"
"    Mouse drag          Select text (dragging past the edge scrolls)\n"
"    Shift+click         Extend the selection\n"
"    Ctrl+A              Select everything\n"
"    Ctrl+C, Ctrl+Insert Copy as rich text: pasting into Word, Outlook, Teams or\n"
"                        a browser keeps headings, lists, links, tables and code\n"
"                        colours; plain-text programs get the plain text\n"
"    Ctrl+Shift+C        Copy as plain text only\n"
"    Copy button         Hover a code block and click the button in its\n"
"                        top-right corner to copy its code as plain text\n"
"                        (no fences, no language name)\n"
"\n"
"PREVIEW: LINKS\n"
"    Click               Open the link. Web and mailto: links open in the\n"
"                        browser / mail program. Links to Markdown files open in\n"
"                        mdv (in Neovim when the editor runs). Other local files\n"
"                        open with their usual program. Programs and scripts\n"
"                        (.exe, .bat, .ps1, .lnk, ...), other URL schemes and\n"
"                        files on another computer's share ask first. %20-style\n"
"                        escapes and file:// links are understood. #anchors\n"
"                        jump to the heading with that GitHub-style anchor\n"
"                        (\"## Hello, World!\" is #hello-world), in this file\n"
"                        or, as in other.md#setup, in the file the link opens.\n"
"\n"
"EDITOR\n"
"    The editor pane is a real Neovim (nvim --embed). Every key except mdv's\n"
"    Ctrl+Shift shortcuts and F1, F2, F5, F7, F8 and F12 goes to Neovim, including\n"
"    the mouse.\n"
"\n"
"    - The preview re-renders from the buffer as you type, before you save.\n"
"    - Scrolling is kept in sync both ways: scroll the editor and the preview\n"
"      follows; scroll the preview and the editor follows. At the end of the\n"
"      file both show the end.\n"
"    - Neovim must be on PATH (version 0.12 or newer). If it cannot be\n"
"      started, mdv stays a viewer and says why.\n"
"    - mdv runs Neovim with its own configuration, embedded in mdv.exe and\n"
"      written to %APPDATA%\\mdv\\init.lua (nvim -u <that file>): hybrid line\n"
"      numbers, soft wrap, 2-space indent, no swap files, Space as leader,\n"
"      English spell checking, y / d / p on the Windows clipboard\n"
"      (win32yank.exe from the Neovim release, else PowerShell) and the\n"
"      catppuccin-mocha colour scheme. Loaded on first use: mini.surround\n"
"      (gsa gsd gsr ...), mini.ai (a/i text objects), mini.pairs, mini.move\n"
"      (Alt+h/j/k/l) and flash.nvim (s, S). Plugins are installed on first\n"
"      run with vim.pack (needs git and a network connection once; without\n"
"      it the default colours are used).\n"
"      Your own init.lua is not loaded, but its folder stays on runtimepath,\n"
"      so its after/ftplugin and spell files still apply.\n"
"\n"
"RENDERING\n"
"    Headings (ATX and setext), paragraphs, hard line breaks, bold, italic,\n"
"    strikethrough, inline code, links (inline, reference, autolinks, e-mail),\n"
"    images (PNG, JPG, GIF, BMP, SVG, QOI, ... loaded in the background; http\n"
"    and https images are downloaded), bulleted / numbered / nested / task lists,\n"
"    nested block quotes, GitHub alerts (> [!NOTE], [!TIP], [!IMPORTANT],\n"
"    [!WARNING], [!CAUTION]), tables with column alignment, horizontal rules, HTML\n"
"    entities, emoji (Noto Color Emoji, including skin tones, flags and ZWJ\n"
"    sequences), and fenced code blocks with syntax highlighting for C, C++,\n"
"    C#, Python, JavaScript, JSON, Bash, Rust, Go, Lua, YAML, PowerShell,\n"
"    XML, Bicep, Razor, HTML, CSS, Markdown and Gherkin.\n"
"    LaTeX math ($x_1$, $$...$$, ```math) is typeset like TeX with the\n"
"    OpenType MATH table of Noto Sans Math. Mermaid flowcharts, sequence and\n"
"    class diagrams and Gantt charts are drawn by mdv itself (a button shows\n"
"    the source); other diagram code gets a button that opens it on\n"
"    mermaid.live or kroki.io. [[_TOC_]] becomes a table of contents.\n"
"    Simple HTML as GitHub READMEs use it: <br>, <kbd>, <sub>, <sup>, <b>, <i>,\n"
"    <del>, <code>, <a href>, <img src width height>, <details> / <summary>\n"
"    (always open), <h1>...<h6>, <p align=\"center\">; comments are hidden.\n"
"    Other HTML (<table>, <pre>, <svg>) is shown as source.\n"
"    The colours follow the Windows light / dark theme; code blocks use\n"
"    Catppuccin colours: Latte when light, Mocha when dark.\n"
"\n"
"    YAML front matter (between --- lines at the top of the file) is shown as\n"
"    a highlighted YAML code block labelled \"frontmatter\"; its http(s) URLs\n"
"    are clickable links.\n"
"    TOML front matter (+++) is hidden.\n"
"\n"
"    Fonts (Open Sans, Source Serif 4, Roboto Mono Nerd Font, Noto Color Emoji,\n"
"    Noto Sans Math and Symbols 2 for arrows and symbols) are built into mdv.exe;\n"
"    nothing has to be installed besides Neovim for the editor.\n"
"\n"
"ENVIRONMENT\n"
"    MDV_RENDERER         Default SDL renderer, as for --renderer (which wins).\n"
"    MDV_FONT_HINTING     none (default), light or normal: how text glyphs are\n"
"                        fitted to the pixel grid. none is the smoothest (the\n"
"                        fonts' own shapes, most anti-aliasing); light also\n"
"                        snaps heights to pixels (a bit sharper); normal snaps\n"
"                        widths too (crisp, but boxy and unevenly spaced). Code\n"
"                        always uses normal, so columns line up.\n"
"    MDV_FONT_AA          subpixel, bgr or grayscale. By default mdv follows\n"
"                        Windows: ClearType on gives subpixel (coloured)\n"
"                        anti-aliasing in the panel's RGB/BGR order, off gives\n"
"                        grayscale. The software renderer and F12 pictures\n"
"                        are always grayscale.\n"
"\n"
"STARTUP TIMING LOG\n"
"    Debug builds, and Release builds configured with -DMDV_TIMING_LOG=ON,\n"
"    time every startup step. After the first full render the report goes to\n"
"    %TEMP%\\mdv-timing.log, the debugger's output window and the console mdv\n"
"    was started from (or stderr when redirected: mdv 2> timing.txt). Other\n"
"    Release builds contain none of this code, so they show no\n"
"    timing toast and write no log file.\n"
"\n"
"EXIT STATUS\n"
"    0   mdv was closed normally, or --help / --version was shown\n"
"    1   mdv could not start (the window could not be created)\n"
"    1   --png: a file could not be read, rendered or saved\n"
"    2   unknown option or bad option value\n"
"\n"
"EXAMPLES\n"
"    mdv README.md                View a file\n"
"    mdv README.md docs\\*.md      View several files, one per tab\n"
"    mdv -e notes.md              Edit a file with the live preview beside it\n"
"    mdv -e --notepad notes.md    Edit it in the Notepad-style editor\n"
"    mdv --dark README.md         View a file in the dark theme\n"
"    mdv --png README.md          Save README.png, no window\n"
"    mdv --png --dark --scale 2 -o shot.png README.md\n"
"                                 A dark, double-size picture\n"
"    mdv --help | more            Read this help page by page\n"
"    mdv -- -strange-name.md      Open a file whose name starts with '-'\n"
"\n"
"MORE\n"
"    docs/features.md in the source tree is a tour of everything mdv renders;\n"
"    open it in mdv. Source: https://github.com/soltys/mdv\n";

static void print(const char *text, bool error)
{
    cli_print(text, error, true);
}

/* mdv 0.2.0+51.gc9c4d40
 * build 51, commit c9c4d40 */
static void print_version(void)
{
    char *text = NULL;
    const char *commit = mdv_git_commit();
    if (*commit)
        SDL_asprintf(&text, "mdv %s\nbuild %d, commit %s%s\n", mdv_version_full(),
                     mdv_build_number(), commit, mdv_git_dirty() ? ", modified" : "");
    else
        SDL_asprintf(&text, "mdv %s\n", mdv_version_full());
    print(text ? text : "mdv\n", false);
    SDL_free(text);
}

#ifdef _WIN32
static bool write_console(HANDLE con, const char *text)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0); /* with the NUL */
    WCHAR *wide = n > 0 ? SDL_malloc(sizeof(WCHAR) * (size_t)n) : NULL;
    if (!wide) return false;
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, n);
    DWORD written;
    bool ok = WriteConsoleW(con, wide, (DWORD)(n - 1), &written, NULL);
    SDL_free(wide);
    return ok;
}

/* Writes to the console mdv runs in. False if there is none.
 *
 * mdv.exe is a console program whose manifest asks for no console of its
 * own (consoleAllocationPolicy "detached"): started from cmd, PowerShell
 * or Windows Terminal it shares the shell's console and the shell waits
 * for it, so text lands before the next prompt, as with any command line
 * tool. Started from Explorer it has no console. */
static bool console_write(const char *text)
{
    HANDLE con = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    if (con && con != INVALID_HANDLE_VALUE && GetConsoleMode(con, &mode)) return write_console(con, text);
    con = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, 0, NULL);
    if (con == INVALID_HANDLE_VALUE) return false;
    bool ok = write_console(con, text);
    CloseHandle(con);
    return ok;
}

static bool redirected(DWORD which, HANDLE *h)
{
    *h = GetStdHandle(which);
    DWORD type = *h && *h != INVALID_HANDLE_VALUE ? GetFileType(*h) : FILE_TYPE_UNKNOWN;
    return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
}
#endif

void cli_harden_process(void)
{
#ifdef _WIN32
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    /* CreateProcess (and Neovim, which inherits it) skip the current
     * folder when looking for a program given without a path. */
    SetEnvironmentVariableW(L"NoDefaultCurrentDirectoryInExePath", L"1");
    /* SDL hands child processes its own copy of the environment. */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "NoDefaultCurrentDirectoryInExePath", "1", true);
#endif
}

#ifdef _WIN32
/* The command line for the detached copy: mdv's own, plus the files read
 * from stdin (the copy has no stdin). They go in as full paths, which
 * never start with '-', each quoted the way CommandLineToArgvW reads it
 * (Windows names have no '"'; backslashes before the closing quote are
 * doubled). */
static WCHAR *detached_command_line(const CliOptions *opts)
{
    const WCHAR *line = GetCommandLineW();
    size_t chars = wcslen(line);
    size_t cap = chars + 1;
    WCHAR **full = opts->piped_count > 0 ? SDL_calloc((size_t)opts->piped_count, sizeof(WCHAR *)) : NULL;
    for (int i = 0; full && i < opts->piped_count; ++i) {
        const char *name = opts->files[opts->piped_first + i];
        int wn = MultiByteToWideChar(CP_UTF8, 0, name, -1, NULL, 0);
        WCHAR *wide = wn > 0 ? SDL_malloc(sizeof(WCHAR) * (size_t)wn) : NULL;
        if (wide) MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, wn);
        DWORD n = wide ? GetFullPathNameW(wide, 0, NULL, NULL) : 0;
        full[i] = n ? SDL_malloc(sizeof(WCHAR) * n) : NULL;
        if (full[i] && GetFullPathNameW(wide, n, full[i], NULL) == 0) full[i][0] = L'\0';
        SDL_free(wide);
        if (full[i]) cap += 2 * wcslen(full[i]) + 3; /* space, quotes, doubled backslashes */
    }
    WCHAR *cmd = SDL_malloc(cap * sizeof(WCHAR));
    if (cmd) {
        SDL_memcpy(cmd, line, chars * sizeof(WCHAR));
        size_t at = chars;
        for (int i = 0; full && i < opts->piped_count; ++i) {
            const WCHAR *p = full[i];
            if (!p || !*p) continue;
            size_t n = wcslen(p), tail = 0;
            while (tail < n && p[n - 1 - tail] == L'\\') ++tail;
            cmd[at++] = L' ';
            cmd[at++] = L'"';
            SDL_memcpy(cmd + at, p, n * sizeof(WCHAR));
            at += n;
            for (size_t k = 0; k < tail; ++k) cmd[at++] = L'\\';
            cmd[at++] = L'"';
        }
        cmd[at] = L'\0';
    }
    for (int i = 0; full && i < opts->piped_count; ++i) SDL_free(full[i]);
    SDL_free(full);
    return cmd;
}
#endif

bool cli_detach_from_console(const CliOptions *opts)
{
#ifdef _WIN32
    DWORD pids[2];
    DWORD n = GetConsoleProcessList(pids, 2);
    if (n == 0) return false; /* no console: Explorer, a shortcut, the copy below */
    if (n == 1) {
        /* A console made just for mdv: Windows without the "detached"
         * policy, started from Explorer. Close its window right away. */
        FreeConsole();
        return false;
    }
    /* Started from a shell, which now waits for mdv to exit. The viewer
     * can run for hours, so it goes on as a copy of mdv that is detached
     * from the console, and this process ends: the prompt comes back at
     * once, as it did when mdv.exe was a GUI program. With stderr
     * redirected (mdv 2> timing.txt) mdv stays: the shell waits then. */
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode;
    if (!err || err == INVALID_HANDLE_VALUE || !GetConsoleMode(err, &mode)) return false;
    WCHAR exe[4096];
    DWORD len = GetModuleFileNameW(NULL, exe, (DWORD)SDL_arraysize(exe));
    if (len == 0 || len >= SDL_arraysize(exe)) return false;
    WCHAR *cmd = detached_command_line(opts); /* CreateProcessW may write to it */
    if (!cmd) return false;
    STARTUPINFOW si;
    SDL_zero(si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    bool ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &si, &pi);
    SDL_free(cmd);
    if (!ok) return false;
    AllowSetForegroundWindow(pi.dwProcessId); /* its window comes to the front */
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    (void)opts;
    return false;
#endif
}

void cli_print_both(const char *out_text, const char *err_text, bool box)
{
    if (out_text && !*out_text) out_text = NULL;
    if (err_text && !*err_text) err_text = NULL;
    if (!out_text && !err_text) return;
#ifdef _WIN32
    /* 1. Redirected to a file or pipe: write the UTF-8 bytes as they are. */
    HANDLE h;
    DWORD written;
    if (out_text && redirected(STD_OUTPUT_HANDLE, &h)) {
        WriteFile(h, out_text, (DWORD)SDL_strlen(out_text), &written, NULL);
        out_text = NULL;
    }
    if (err_text && redirected(STD_ERROR_HANDLE, &h)) {
        WriteFile(h, err_text, (DWORD)SDL_strlen(err_text), &written, NULL);
        err_text = NULL;
    }
    if (!out_text && !err_text) return;
    /* What is left goes to the console in one piece. */
    char *both = NULL;
    const char *text = out_text && err_text
        ? (SDL_asprintf(&both, "%s%s", out_text, err_text) > 0 ? both : out_text)
        : out_text ? out_text : err_text;
    /* 2. Started from a console (cmd, PowerShell, Windows Terminal). */
    /* 3. No console at all: a message box (not for --png, which must
     *    never wait for a click). */
    if (!console_write(text) && box)
        SDL_ShowSimpleMessageBox(err_text ? SDL_MESSAGEBOX_ERROR : SDL_MESSAGEBOX_INFORMATION,
                                 "mdv", text, NULL);
    SDL_free(both);
#else
    (void)box;
    if (out_text) { fputs(out_text, stdout); fflush(stdout); }
    if (err_text) { fputs(err_text, stderr); fflush(stderr); }
#endif
}

void cli_print(const char *text, bool error, bool box)
{
    if (error) cli_print_both(NULL, text, box);
    else cli_print_both(text, NULL, box);
}

/* --------------------------------------------------- file wildcards -- */

/* Windows shells (cmd, PowerShell) pass * and ? on to the program, so mdv
 * expands them itself: "docs\*.md" opens every match, in name order. Only
 * the last part of a path may have wildcards. */

static bool add_file(CliOptions *out, int *cap, const char *path)
{
    if (out->file_count == *cap) {
        int n = SDL_max(8, *cap * 2);
        const char **files = SDL_realloc(out->files, sizeof(char *) * (size_t)n);
        if (!files) return false;
        out->files = files;
        *cap = n;
    }
    out->files[out->file_count++] = path;
    return true;
}

static bool wild_match(const char *pat, const char *name)
{
    for (; *pat; ++pat, ++name) {
        if (*pat == '*') {
            while (pat[1] == '*') ++pat;
            if (!pat[1]) return true;
            for (; *name; ++name) if (wild_match(pat + 1, name)) return true;
            return false;
        }
        if (!*name) return false;
#ifdef _WIN32
        if (*pat != '?' && SDL_tolower((unsigned char)*pat) != SDL_tolower((unsigned char)*name)) return false;
#else
        if (*pat != '?' && *pat != *name) return false;
#endif
    }
    return !*name;
}

typedef struct Matches {
    const char *dir;      /* as typed, with its separator, "" for none */
    const char *pattern;
    char **names;
    int count, cap;
} Matches;

static SDL_EnumerationResult SDLCALL collect(void *userdata, const char *dirname, const char *fname)
{
    Matches *m = userdata;
    if (fname[0] == '.' && (!fname[1] || (fname[1] == '.' && !fname[2]))) return SDL_ENUM_CONTINUE;
    if (!wild_match(m->pattern, fname)) return SDL_ENUM_CONTINUE;
    char *full = NULL;
    SDL_asprintf(&full, "%s%s", dirname, fname);
    SDL_PathInfo info;
    bool file = full && SDL_GetPathInfo(full, &info) && info.type == SDL_PATHTYPE_FILE;
    SDL_free(full);
    if (!file) return SDL_ENUM_CONTINUE;
    if (m->count == m->cap) {
        int n = SDL_max(16, m->cap * 2);
        char **names = SDL_realloc(m->names, sizeof(char *) * (size_t)n);
        if (!names) return SDL_ENUM_FAILURE;
        m->names = names;
        m->cap = n;
    }
    char *path = NULL;
    SDL_asprintf(&path, "%s%s", m->dir, fname);
    if (path) m->names[m->count++] = path;
    return SDL_ENUM_CONTINUE;
}

static int SDLCALL by_name(const void *a, const void *b)
{
    return SDL_strcasecmp(*(char *const *)a, *(char *const *)b);
}

/* Adds the files matching arg; false when nothing matched (then the
 * argument is taken as a plain name and shows an error in its tab). */
static bool expand_wildcards(CliOptions *out, int *cap, const char *arg)
{
    const char *name = arg;
    for (const char *p = arg; *p; ++p) if (*p == '/' || *p == '\\') name = p + 1;
    if (!SDL_strpbrk(name, "*?")) return false;
    if (SDL_strpbrk(arg, "*?") < name) return false; /* wildcards in a folder name */
    char *dir = SDL_strndup(arg, (size_t)(name - arg));
    if (!dir) return false;
    Matches m = {dir, name, NULL, 0, 0};
    SDL_EnumerateDirectory(dir[0] ? dir : ".", collect, &m);
    if (m.count > 1) SDL_qsort(m.names, (size_t)m.count, sizeof(char *), by_name);
    /* The names stay allocated: they are the files for mdv's whole run. */
    for (int i = 0; i < m.count; ++i) add_file(out, cap, m.names[i]);
    SDL_free(m.names);
    SDL_free(dir);
    return m.count > 0;
}

/* ------------------------------------------------ file names on stdin -- */

/* fd -e md | fzf | mdv: the picked file names come on stdin, one a line.
 * Only read when stdin is a pipe or a file, so mdv started from Explorer,
 * a shortcut or a plain prompt never waits for input. */

#define STDIN_MAX (1u << 20) /* a megabyte of names is plenty */

#ifdef _WIN32
static bool stdin_redirected(bool explicit_dash)
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD type = h && h != INVALID_HANDLE_VALUE ? GetFileType(h) : FILE_TYPE_UNKNOWN;
    if (type != FILE_TYPE_PIPE && type != FILE_TYPE_DISK) return false;
    if (explicit_dash) return true;
    /* Started by another program with a pipe it may never close (an IDE,
     * a launcher): no console then, and mdv must not hang before its
     * window. A shell pipeline always has one. */
    DWORD pids[1];
    return GetConsoleProcessList(pids, 1) > 0;
}

static char *read_stdin(size_t *len)
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    size_t cap = 4096, n = 0;
    char *buf = SDL_malloc(cap + 1);
    if (!buf) return NULL;
    for (;;) {
        if (n == cap) {
            if (cap >= STDIN_MAX) break;
            char *b = SDL_realloc(buf, cap * 2 + 1);
            if (!b) break;
            buf = b;
            cap *= 2;
        }
        DWORD got = 0;
        if (!ReadFile(h, buf + n, (DWORD)(cap - n), &got, NULL) || got == 0) break;
        n += got;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

/* PowerShell 7.4+, cmd and Git Bash pass fzf's UTF-8 bytes on as they are;
 * Windows PowerShell 5.1 re-encodes a native pipeline with $OutputEncoding.
 * Text that is not UTF-8 is taken as the console's code page. */
static char *to_utf8(char *text, size_t len)
{
    if (len == 0 || len > SDL_MAX_SINT32) return text;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, (int)len, NULL, 0) > 0) return text;
    UINT cp = GetConsoleCP();
    if (!cp) cp = CP_ACP;
    int wn = MultiByteToWideChar(cp, 0, text, (int)len, NULL, 0);
    WCHAR *wide = wn > 0 ? SDL_malloc(sizeof(WCHAR) * (size_t)wn) : NULL;
    if (!wide) return text;
    MultiByteToWideChar(cp, 0, text, (int)len, wide, wn);
    int un = WideCharToMultiByte(CP_UTF8, 0, wide, wn, NULL, 0, NULL, NULL);
    char *utf8 = un > 0 ? SDL_malloc((size_t)un + 1) : NULL;
    if (utf8) {
        WideCharToMultiByte(CP_UTF8, 0, wide, wn, utf8, un, NULL, NULL);
        utf8[un] = '\0';
        SDL_free(text);
        text = utf8;
    }
    SDL_free(wide);
    return text;
}
#else
#include <sys/stat.h>
#include <unistd.h>

static bool stdin_redirected(bool explicit_dash)
{
    struct stat st;
    if (fstat(0, &st) != 0) return false;
    return explicit_dash || S_ISFIFO(st.st_mode) || S_ISREG(st.st_mode);
}

static char *read_stdin(size_t *len)
{
    size_t cap = 4096, n = 0;
    char *buf = SDL_malloc(cap + 1);
    if (!buf) return NULL;
    for (;;) {
        if (n == cap) {
            if (cap >= STDIN_MAX) break;
            char *b = SDL_realloc(buf, cap * 2 + 1);
            if (!b) break;
            buf = b;
            cap *= 2;
        }
        ssize_t got = read(0, buf + n, cap - n);
        if (got <= 0) break;
        n += (size_t)got;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

static char *to_utf8(char *text, size_t len)
{
    (void)len;
    return text;
}
#endif

/* Adds every non-empty line of stdin as a file, at the current end of the
 * list. The text stays allocated: the names are mdv's for its whole run. */
static void add_stdin_files(CliOptions *out, int *cap)
{
    size_t len = 0;
    char *text = read_stdin(&len);
    if (!text) return;
    text = to_utf8(text, len);
    out->piped_first = out->file_count;
    char *p = text;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n') ++p;
        char *end = p;
        if (*p) *p++ = '\0';
        while (end > line && (end[-1] == '\r' || end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
        while (*line == ' ' || *line == '\t') ++line;
        if (*line) add_file(out, cap, line);
    }
    out->piped_count = out->file_count - out->piped_first;
    if (out->piped_count == 0) SDL_free(text);
}

static bool is(const char *arg, const char *a, const char *b)
{
    return SDL_strcmp(arg, a) == 0 || (b && SDL_strcmp(arg, b) == 0);
}

static int bad_value(const char *option, const char *value, const char *want)
{
    char *msg = NULL;
    SDL_asprintf(&msg, "mdv: bad value '%s' for %s (expected %s)\n", value, option, want);
    print(msg ? msg : "mdv: bad option value\n", true);
    SDL_free(msg);
    return 2;
}

int cli_parse(int argc, char **argv, CliOptions *out)
{
    SDL_zerop(out);
    out->serif = true; /* Source Serif 4 body text unless --sans */
    bool only_files = false, read_stdin_done = false;
    int files_cap = 0;
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (!only_files && a[0] == '-' && a[1] != '\0') {
            const char *theme = NULL, *font = NULL, *number = NULL;
            float *num_out = NULL;
            if (is(a, "-e", "--edit")) out->edit = true;
            else if (is(a, "--notepad", NULL)) out->notepad = true;
            else if (is(a, "-l", "--light")) out->theme = CLI_THEME_LIGHT, out->theme_set = true;
            else if (is(a, "-d", "--dark")) out->theme = CLI_THEME_DARK, out->theme_set = true;
            else if (SDL_strncmp(a, "--theme=", 8) == 0) theme = a + 8;
            else if (is(a, "--theme", NULL)) theme = i + 1 < argc ? argv[++i] : "";
            else if (is(a, "--serif", NULL)) out->serif = true, out->serif_set = true;
            else if (is(a, "--sans", "--sans-serif")) out->serif = false, out->serif_set = true;
            else if (SDL_strncmp(a, "--font=", 7) == 0) font = a + 7;
            else if (is(a, "--font", NULL)) font = i + 1 < argc ? argv[++i] : "";
            else if (SDL_strncmp(a, "--renderer=", 11) == 0) out->renderer = a + 11;
            else if (is(a, "--renderer", NULL)) out->renderer = i + 1 < argc ? argv[++i] : "";
            else if (is(a, "--png", NULL)) out->png = true;
            else if (SDL_strncmp(a, "--output=", 9) == 0) out->output = a + 9;
            else if (is(a, "-o", "--output")) {
                if (i + 1 >= argc) return bad_value(a, "", "a file or folder name");
                out->output = argv[++i];
            }
            else if (SDL_strncmp(a, "--width=", 8) == 0) number = a + 8, num_out = &out->width;
            else if (is(a, "--width", NULL)) number = i + 1 < argc ? argv[++i] : "", num_out = &out->width;
            else if (SDL_strncmp(a, "--scale=", 8) == 0) number = a + 8, num_out = &out->scale;
            else if (is(a, "--scale", NULL)) number = i + 1 < argc ? argv[++i] : "", num_out = &out->scale;
            else if (is(a, "--path-add", NULL)) out->path_op = 1, out->path_dir = NULL;
            else if (SDL_strncmp(a, "--path-add=", 11) == 0) out->path_op = 1, out->path_dir = a + 11;
            else if (is(a, "--path-remove", NULL)) out->path_op = -1, out->path_dir = NULL;
            else if (SDL_strncmp(a, "--path-remove=", 14) == 0) out->path_op = -1, out->path_dir = a + 14;
            else if (is(a, "-h", "--help")) { print(HELP, false); return 0; }
            else if (is(a, "-V", "--version")) { print_version(); return 0; }
            else if (is(a, "--", NULL)) only_files = true;
            else {
                char *msg = NULL;
                SDL_asprintf(&msg, "mdv: unknown option '%s'\nTry 'mdv --help' for the list of options.\n", a);
                print(msg ? msg : "mdv: unknown option\n", true);
                SDL_free(msg);
                return 2;
            }
            if (number) {
                char *end = NULL;
                double v = SDL_strtod(number, &end);
                bool is_width = num_out == &out->width;
                bool ok = *number && end && !*end &&
                          (is_width ? v >= 100 && v <= 16384 : v >= 0.5 && v <= 4);
                if (!ok) return bad_value(a, number, is_width ? "a width in pixels, 100 to 16384"
                                                               : "a scale from 0.5 to 4, e.g. 2 or 1.5");
                *num_out = (float)v;
            }
            if (font) {
                out->serif_set = true;
                if (SDL_strcasecmp(font, "serif") == 0) out->serif = true;
                else if (SDL_strcasecmp(font, "sans") == 0 || SDL_strcasecmp(font, "sans-serif") == 0)
                    out->serif = false;
                else {
                    char *msg = NULL;
                    SDL_asprintf(&msg, "mdv: unknown font '%s' (use sans or serif)\n", font);
                    print(msg ? msg : "mdv: unknown font\n", true);
                    SDL_free(msg);
                    return 2;
                }
            }
            if (theme) {
                out->theme_set = true;
                if (SDL_strcasecmp(theme, "light") == 0) out->theme = CLI_THEME_LIGHT;
                else if (SDL_strcasecmp(theme, "dark") == 0) out->theme = CLI_THEME_DARK;
                else if (SDL_strcasecmp(theme, "system") == 0 || SDL_strcasecmp(theme, "auto") == 0)
                    out->theme = CLI_THEME_SYSTEM;
                else {
                    char *msg = NULL;
                    SDL_asprintf(&msg, "mdv: unknown theme '%s' (use light, dark or system)\n", theme);
                    print(msg ? msg : "mdv: unknown theme\n", true);
                    SDL_free(msg);
                    return 2;
                }
            }
        } else if (!only_files && (is(a, "/?", "/h") || is(a, "/help", NULL))) {
            print(HELP, false);
            return 0;
        } else if (!only_files && is(a, "-", NULL)) {
            /* mdv -: the file names are on stdin (read once). */
            if (!read_stdin_done && stdin_redirected(true)) add_stdin_files(out, &files_cap);
            read_stdin_done = true;
            if (!out->file && out->file_count > 0) out->file = out->files[0];
            if (out->file_count == 0) out->stdin_empty = true;
        } else {
            /* Only an argument with * or ? costs anything here. */
            if (!expand_wildcards(out, &files_cap, a)) add_file(out, &files_cap, a);
            if (!out->file && out->file_count > 0) out->file = out->files[0];
        }
    }
    /* No FILE but a pipe: fd -e md | fzf | mdv. */
    if (out->file_count == 0 && !read_stdin_done && !out->path_op && stdin_redirected(false)) {
        add_stdin_files(out, &files_cap);
        out->file = out->file_count > 0 ? out->files[0] : NULL;
        out->stdin_empty = out->file_count == 0;
    }
    if (out->stdin_empty && out->file_count == 0) return 1; /* fzf cancelled: no window */
    if (out->output) out->png = true; /* -o alone means --png */
    if (out->png && out->file_count == 0) {
        print("mdv: --png needs a Markdown file to render\n"
              "Try 'mdv --help' for the list of options.\n", true);
        return 2;
    }
    return -1;
}
