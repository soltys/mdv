#ifndef MDV_PLATFORM_H
#define MDV_PLATFORM_H

/* The operating system calls mdv makes that SDL does not cover: console
 * and standard streams, process start-up, pipes to Neovim, starting a
 * program in a console window and HTTP downloads. platform_win32.c is the
 * Windows side, platform_posix.c Linux (and macOS development builds).
 *
 * Windows-only modules with no POSIX counterpart stay as they are:
 * chrome.c (title bar), userpath.c (user PATH), watch.c and timing.c keep
 * their own small #ifdefs. */

#include <stdbool.h>
#include <stddef.h>

#include <SDL3/SDL.h>

/* ---------------------------------------------------------- process -- */

/* Windows, first thing in main(): DLLs that are loaded later (the
 * delay-loaded ones, WinHTTP, ...) come only from System32, never from
 * the folder mdv.exe sits in (a Downloads folder may hold a planted
 * version.dll); and programs mdv starts by name (nvim) are not looked
 * for in the current folder, which is often the folder of the document.
 * Elsewhere it does nothing. */
void platform_harden_process(void);

/* mdv was started from a console (the shell waits for it) to show a
 * window. Windows: starts a detached copy with the same command line, plus
 * `files` (the names read from stdin) as full paths, and returns true:
 * then this process should exit right away. Linux: forks; the child goes on
 * in its own session with stdio on /dev/null (false), the parent returns
 * true. False when there is nothing to do (no terminal, or stderr
 * redirected: mdv 2> log) or it failed (mdv runs as it is). Call it before
 * any thread is started. */
bool platform_detach_from_console(const char *const *files, int count);

/* Runs a terminal program (argv[0] looked up on PATH, NULL-terminated,
 * UTF-8) in a new console window and does not wait for it. Windows: a new
 * console. Linux: $TERMINAL, else the first terminal emulator found
 * (x-terminal-emulator, kitty, foot, alacritty, wezterm, gnome-terminal,
 * konsole, xfce4-terminal, xterm, ...). False if it could not start. */
bool platform_open_console(const char *const *argv);

/* ---------------------------------------------------------- console -- */

/* Writes normal output and errors (either may be NULL): to stdout / stderr
 * when redirected, else to the console mdv was started from in one piece,
 * else (only if box is true) into a message box. */
void platform_print(const char *out_text, const char *err_text, bool box);

/* Whether stdin holds file names to read: a file or pipe. Without
 * explicit_dash ("mdv -") a pipe counts on Windows only when mdv shares a
 * console (a shell pipeline), so a launcher's pipe never blocks start-up. */
bool platform_stdin_redirected(bool explicit_dash);

/* All of stdin (at most a megabyte) as NUL-terminated UTF-8; on Windows
 * text that is not UTF-8 is converted from the console code page. NULL on
 * failure. Free with SDL_free. */
char *platform_read_stdin(size_t *len);

/* ------------------------------------------------------------ pipes -- */

/* SDL creates process pipes non-blocking; the Neovim reader thread wants
 * to sleep in read() and writes should never be partial. */
void platform_pipe_blocking(SDL_IOStream *io);

/* One read of whatever is available. SDL_ReadIO is avoided on purpose: on
 * POSIX it follows a short read with a second read() to rule out EOF, which
 * on a blocking pipe waits for nvim's *next* output, so the tail of every
 * burst (a response, the last redraw) arrived late. Returns bytes read,
 * 0 when nothing is ready, -1 on EOF or error. */
long long platform_pipe_read(SDL_IOStream *io, char *dst, size_t size);

/* ---------------------------------------------------------- network -- */

/* Downloads an http(s) URL: the body of an HTTP 200 answer of at most
 * max_bytes (SDL_free it), else NULL. Windows uses WinHTTP (delay-loaded,
 * system proxy, never sends the user's Windows credentials); Linux uses
 * libcurl, loaded with dlopen on the first remote image (no build or
 * install dependency: without libcurl.so.4 images stay alt text; proxies
 * from http_proxy / https_proxy). Blocking: call it on a worker thread. */
void *platform_http_get(const char *url, size_t max_bytes, size_t *out_len);

#endif
