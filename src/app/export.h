#ifndef MDV_EXPORT_H
#define MDV_EXPORT_H

#include "cli.h"

/* mdv --png: renders opts->files to PNG images without opening a window
 * and prints what was saved. Returns the exit code: 0 all saved, 1 some
 * file could not be read, rendered or saved, 2 bad use of -o. */
int export_png(const CliOptions *opts);

#endif
