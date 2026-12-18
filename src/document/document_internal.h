#ifndef MDV_DOCUMENT_INTERNAL_H
#define MDV_DOCUMENT_INTERNAL_H

/* Helpers shared by the files that build a Document (document.c,
 * autolink.c, highlight.c): growing arrays and appending to doc->strings.
 * Not for readers of a finished Document. */

#include "document.h"

#include <SDL3/SDL.h>

#define GROW(arr, count, cap, init)                                       \
    do {                                                                  \
        if ((count) == (cap)) {                                           \
            (cap) = (cap) ? (cap) * 2 : (init);                           \
            (arr) = SDL_realloc((arr), sizeof(*(arr)) * (size_t)(cap));   \
        }                                                                 \
    } while (0)

/* ------------------------------------------------------------ strings -- */

static inline uint32_t str_begin(Document *doc) { return (uint32_t)doc->strings_len; }

static inline void str_append(Document *doc, const char *s, size_t n)
{
    if (doc->strings_len + n + 1 > doc->strings_cap) {
        size_t cap = doc->strings_cap ? doc->strings_cap : 4096;
        while (cap < doc->strings_len + n + 1) cap *= 2;
        doc->strings = SDL_realloc(doc->strings, cap);
        doc->strings_cap = cap;
    }
    SDL_memcpy(doc->strings + doc->strings_len, s, n);
    doc->strings_len += n;
}

static inline uint32_t str_end(Document *doc, uint32_t begin)
{
    uint32_t len = (uint32_t)doc->strings_len - begin;
    str_append(doc, "", 1);
    return len;
}

static inline uint32_t str_add(Document *doc, const char *s, size_t n, uint32_t *len)
{
    uint32_t off = str_begin(doc);
    str_append(doc, s, n);
    *len = str_end(doc, off);
    return off;
}

#endif
