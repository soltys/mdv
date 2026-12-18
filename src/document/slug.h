#ifndef MDV_SLUG_H
#define MDV_SLUG_H

#include <stddef.h>

/* GitHub's anchor for a heading title: lower case, punctuation and emoji
 * dropped, spaces become hyphens ("Hello, World!" -> "hello-world"). The
 * -1, -2 suffixes for repeated titles are added by the caller. SDL_free
 * the result. */
char *slug_from_title(const char *s, size_t len);

/* "#Za%C5%BC" -> "zaż": what a link's anchor means, for comparing with
 * slugs and HTML ids ("#" optional, percent escapes decoded, lower case).
 * SDL_free the result. */
char *slug_normalize(const char *anchor);

#endif
