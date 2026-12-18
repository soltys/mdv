#ifndef MDV_LINKS_H
#define MDV_LINKS_H

#include <stdbool.h>

/* The file a local link or image path means, for a document at doc_path:
 * - "a/b.md", "../x.png": next to the document;
 * - "/docs/a.md", "\docs\a.md": from the repository root, the nearest
 *   folder above the document that holds .git (as on GitHub and Azure
 *   DevOps), else as written (the drive root on Windows);
 * - "C:/x.md", "//server/share/x.md": as written.
 * `local` is already percent-decoded and has no #fragment. SDL_free the
 * result. */
char *link_resolve(const char *doc_path, const char *local);

/* "L45", "L45-L50", "L45C3": the first line number of a GitHub / Azure
 * DevOps line anchor, 0 if the anchor is something else. */
int link_line_anchor(const char *anchor);

/* Starts Neovim at `line` of `path` in a console window of its own.
 * Windows only (false elsewhere, or when nvim is not on PATH). */
bool link_open_in_nvim(const char *path, int line);

/* "\\server\share\x", "//server/x", "\\?\UNC\..." : a path Windows
 * opens over the network (SMB / WebDAV), sending the user's Windows sign-in
 * (NTLM) to that server. */
bool link_is_unc(const char *path);

/* A UNC path on another server than the document's own (a document opened
 * from \\server\share may use files next to it on the same server). Such
 * paths are never touched without the user's say-so. */
bool link_is_foreign_unc(const char *doc_path, const char *path);

/* A file Windows would run rather than show when opened (.exe, .bat,
 * .ps1, .lnk, .hta, .js, ...): opening it from a link needs a yes. Also
 * true when the name ends in dots or spaces (Windows drops them) or names
 * an alternate data stream. */
bool link_is_program(const char *path);

/* The URL schemes a link may open without asking: http, https, mailto. */
bool link_is_safe_scheme(const char *url);

/* In place: "My%20Notes.md" -> "My Notes.md". */
void link_percent_decode(char *s);
/* .md, .markdown, .mdown, .mkd, .mkdn (any case). */
bool link_is_markdown(const char *path);
/* "scheme:" in front (RFC 3986: a letter, then letters, digits, + - .).
 * One letter is a drive ("C:/notes.md"), not a scheme. */
bool link_has_scheme(const char *u);

#endif
