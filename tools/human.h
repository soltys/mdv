/* Build-time helpers (never shipped) shared by tools/font_trim.c and
 * tools/ts_pack.c: sizes and counts in the build log as people read them. */
#ifndef MDV_TOOLS_HUMAN_H
#define MDV_TOOLS_HUMAN_H

#include <stdio.h>

/* "24.2 MB", "512 KB", "900 bytes" (1024-based, as Explorer shows sizes). */
static inline const char *human_size(char *buf, size_t cap, size_t n)
{
    if (n >= 1024u * 1024u) snprintf(buf, cap, "%.1f MB", (double)n / (1024.0 * 1024.0));
    else if (n >= 1024u) snprintf(buf, cap, "%.0f KB", (double)n / 1024.0);
    else snprintf(buf, cap, "%zu bytes", n);
    return buf;
}

/* "42,352" */
static inline const char *human_count(char *buf, size_t cap, size_t n)
{
    char digits[32];
    const int len = snprintf(digits, sizeof digits, "%zu", n);
    size_t o = 0;
    for (int i = 0; i < len && o + 2 < cap; i++) {
        if (i > 0 && (len - i) % 3 == 0) buf[o++] = ',';
        buf[o++] = digits[i];
    }
    buf[o] = 0;
    return buf;
}

/* How much smaller after is than before, in percent. */
static inline double human_saved(size_t before, size_t after)
{
    return before ? 100.0 * ((double)before - (double)after) / (double)before : 0.0;
}

/* The one summary line both tools print, e.g.
 *   font_trim: NotoColorEmoji.ttf: 24.2 MB, trimmed to 4.8 MB, zstd to 2.4 MB (90% smaller), 42,352 glyphs, none removed
 *   ts_pack: markdown: 1.2 MB, zstd to 48 KB (96% smaller), 34 tables
 * trimmed / zstd of 0 leave that step out; the percentage compares the
 * original with the last size. */
static inline void human_report(const char *tool, const char *subject, size_t original,
                         size_t trimmed, size_t zstd, const char *details)
{
    char a[32], b[32], c[32];
    size_t last = original;
    printf("%s: %s: %s", tool, subject, human_size(a, sizeof a, original));
    if (trimmed) printf(", trimmed to %s", human_size(b, sizeof b, last = trimmed));
    if (zstd) printf(", zstd to %s", human_size(c, sizeof c, last = zstd));
    printf(" (%.0f%% smaller)", human_saved(original, last));
    if (details && *details) printf(", %s", details);
    printf("\n");
}

#endif
