#ifndef MDV_USERPATH_H
#define MDV_USERPATH_H

#include <stdbool.h>

/* mdv --path-add[=DIR] / --path-remove[=DIR]: adds DIR (default: the
 * folder mdv.exe is in) to the user PATH (HKCU\Environment), or takes every
 * entry that names it away, and tells running programs (Explorer, Windows
 * Terminal) that the environment changed. The installer uses this instead
 * of NSIS, whose strings stop at 1024 characters: longer PATHs are common.
 * Prints errors only; returns the exit code (0 also when nothing had to
 * change). Elsewhere than Windows it prints an error and returns 1. */
int userpath_run(bool add, const char *dir);

#endif
