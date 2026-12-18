#ifndef MDV_PATHS_H
#define MDV_PATHS_H

#include <stdbool.h>

/* The file name part of path ("C:\docs\a.md" -> "a.md"). */
const char *path_base_name(const char *path);
/* An absolute path, with the platform's separators. SDL_free the result. */
char *path_absolute(const char *path);
/* The same file, however it was spelled ("docs/a.md", "C:\x\docs\a.md");
 * case-insensitive on Windows. */
bool path_same(const char *a, const char *b);

#endif
