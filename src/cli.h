#ifndef MDV_CLI_H
#define MDV_CLI_H

#include <stdbool.h>

enum { CLI_THEME_SYSTEM, CLI_THEME_LIGHT, CLI_THEME_DARK };

typedef struct CliOptions {
    const char *file;   /* first Markdown file to open (the active tab), or NULL */
    const char **files; /* every file on the command line, one tab each */
    int file_count;
    bool edit;          /* -e / --edit: open with the editor */
    bool notepad;       /* --notepad: edit in Windows Notepad, never Neovim */
    int theme;          /* CLI_THEME_*: --light / --dark / --theme */
    bool theme_set;     /* a theme option was given (else the saved theme) */
    const char *renderer; /* --renderer=NAME, or NULL for the default */
    bool serif;         /* Source Serif 4 body text (default); false: --sans */
    bool serif_set;     /* a font option was given (else the saved font) */
    bool png;           /* --png (or -o): render to PNG files, no window */
    const char *output; /* -o / --output=PATH: PNG file, or folder for several */
    float width;        /* --width=PX for --png, 0 = the preview's natural width */
    float scale;        /* --scale=N for --png (pixel density), 0 = 1 */
    int path_op;        /* 1: --path-add[=DIR], -1: --path-remove[=DIR] (installer) */
    const char *path_dir; /* their DIR, or NULL for mdv.exe's folder */
    int piped_first;    /* files[piped_first..+piped_count) came from stdin */
    int piped_count;    /* (fd -e md | fzf | mdv), see cli_parse */
    bool stdin_empty;   /* stdin was read and named no file: mdv exits */
} CliOptions;

/* Parses the command line. Returns -1 to go on and start mdv, or an exit
 * code when mdv should stop right away (--help, --version, a bad option);
 * the text has already been printed then. */
int cli_parse(int argc, char **argv, CliOptions *out);
/* Without FILE and with stdin redirected from a pipe or file while mdv
 * runs from a shell (fd -e md | fzf | mdv, mdv < list.txt), or with FILE
 * given as -, each non-empty line of stdin is a file to open. cli_parse
 * does this; when stdin held no name at all it returns 1 (nothing to show,
 * e.g. fzf was cancelled with Esc). */

/* Prints text where the user can see it: stdout / stderr when redirected,
 * else the console mdv was started from, else (only if box is true) a
 * message box. */
void cli_print(const char *text, bool error, bool box);
/* Windows, first thing in main(): DLLs that are loaded later (the
 * delay-loaded ones, WinHTTP, ...) come only from System32, never from
 * the folder mdv.exe sits in (a Downloads folder may hold a planted
 * version.dll); and programs mdv starts by name (nvim) are not looked
 * for in the current folder, which is often the folder of the document.
 * Elsewhere it does nothing. */
void cli_harden_process(void);

/* Windows: mdv was started from a console (the shell waits for it) to
 * show a window. Starts a detached copy with the same command line (plus
 * the files read from stdin, as full paths) and returns true: then this
 * process should exit right away. False when there is nothing to do (no
 * console) or it failed (mdv runs as it is). */
bool cli_detach_from_console(const CliOptions *opts);

/* The same for normal output and errors together (either may be NULL):
 * on the console they are written in one go, so the shell's prompt is
 * drawn again only once, after both. */
void cli_print_both(const char *out_text, const char *err_text, bool box);

#endif
