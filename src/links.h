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

#endif
