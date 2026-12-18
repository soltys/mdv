/*
 * Heading anchors, following GitHub's rule so links written for GitHub work
 * in mdv. Used by the outline (heading anchors), the document ([[_TOC_]])
 * and #links to HTML ids.
 */
#include "slug.h"

#include <SDL3/SDL.h>

static Uint32 lower_cp(Uint32 c)
{
    if (c < 0x80) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 0x20;
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177)) return c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1) ? c + 1 : c;
    if (c == 0x178) return 0xFF;
    if (c >= 0x391 && c <= 0x3AB && c != 0x3A2) return c + 0x20; /* Greek */
    if (c >= 0x410 && c <= 0x42F) return c + 0x20;               /* Cyrillic */
    if (c >= 0x400 && c <= 0x40F) return c + 0x50;
    return c;
}

/* Symbols, punctuation and emoji, which GitHub leaves out of anchors. */
static bool dropped_cp(Uint32 c)
{
    if (c < 0x80) {
        return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                 c == ' ' || c == '-' || c == '_');
    }
    return (c >= 0xA0 && c <= 0xBF) || c == 0xD7 || c == 0xF7 ||
           (c >= 0x2000 && c <= 0x2BFF) ||  /* punctuation, arrows, symbols */
           (c >= 0x3000 && c <= 0x303F) ||  /* CJK punctuation */
           (c >= 0xFE00 && c <= 0xFE0F) ||  /* variation selectors */
           (c >= 0x1F000 && c <= 0x1FAFF) || /* emoji */
           c >= 0xE0000;
}

static void put_utf8(char *out, size_t *n, Uint32 c)
{
    char buf[4];
    char *end = SDL_UCS4ToUTF8(c, buf);
    for (char *p = buf; p < end; ++p) out[(*n)++] = *p;
}

char *slug_from_title(const char *s, size_t len)
{
    char *out = SDL_malloc(len * 2 + 1);
    if (!out) return NULL;
    size_t n = 0;
    while (len > 0) {
        Uint32 c = SDL_StepUTF8(&s, &len);
        if (c == 0) break;
        if (dropped_cp(c)) continue;
        if (c == ' ' || c == '\n' || c == '\t') { out[n++] = '-'; continue; }
        put_utf8(out, &n, lower_cp(c));
    }
    out[n] = 0;
    return out;
}

static int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

char *slug_normalize(const char *a)
{
    if (*a == '#') ++a;
    size_t len = SDL_strlen(a);
    char *dec = SDL_malloc(len + 1);
    if (!dec) return NULL;
    size_t n = 0;
    for (size_t i = 0; i < len; ++i) {
        int hi, lo;
        if (a[i] == '%' && i + 2 < len && (hi = hex(a[i + 1])) >= 0 && (lo = hex(a[i + 2])) >= 0) {
            dec[n++] = (char)(hi * 16 + lo);
            i += 2;
        } else {
            dec[n++] = a[i];
        }
    }
    dec[n] = 0;
    char *out = SDL_malloc(n * 2 + 1);
    if (out) {
        const char *p = dec;
        size_t left = n, k = 0;
        while (left > 0) {
            Uint32 c = SDL_StepUTF8(&p, &left);
            if (c == 0) break;
            put_utf8(out, &k, lower_cp(c));
        }
        out[k] = 0;
    }
    SDL_free(dec);
    return out;
}
