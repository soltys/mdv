/* Build-time helper (never shipped): trims an embedded font with HarfBuzz's
 * subsetter and stores the result zstd-compressed (or as plain TTF).
 *
 *   font_trim [--keep-only-colrv1] <in.ttf> <out.ttf.zst | out.ttf>
 *
 * Default (Roboto Mono Nerd Font faces): every code point outside the
 * Private Use Areas (U+E000-F8FF and planes 15-16, where Nerd Fonts puts
 * its ~10,000 icons) is kept, with all tables, layout features and hinting
 * instructions. Only the Regular face keeps its icons: src/render/fonts.c makes it
 * the first fallback of the Italic, Bold and Bold Italic faces, so an icon
 * in bold code still shows, one cell wide.
 *
 * --keep-only-colrv1 (Noto Color Emoji, which carries every emoji twice, as
 * SVG and as COLRv1): the SVG copy goes and
 * a stand-in SVG table takes its place, in which every glyph with COLRv1
 * paint points to one empty document starting with <svg id="mdv-colrv1".
 * FreeType then sends those glyphs to mdv's SVG hooks (src/render/colr.c), which
 * paint them from the COLR table with HarfBuzz's raster library. */
#include <hb.h>
#include <hb-subset.h>
#include <hb-ot.h>
#include <zstd.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "human.h"

static int is_pua(hb_codepoint_t c)
{
    return (c >= 0xE000 && c <= 0xF8FF) || c >= 0xF0000;
}

static void put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void put32(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v;
}

/* A copy of face with a stand-in SVG table: one record per run of glyphs
 * that have COLRv1 paint, all pointing to the same tiny document (see
 * src/render/colr.c). NULL if the font has no COLRv1 glyphs. */
static hb_face_t *add_stand_in_svg(hb_face_t *face)
{
    static const char doc[] = "<svg id=\"mdv-colrv1\" xmlns=\"http://www.w3.org/2000/svg\"/>";
    const unsigned glyphs = hb_face_get_glyph_count(face);
    unsigned runs = 0;
    for (unsigned g = 0; g < glyphs; ++g) {
        if (hb_ot_color_glyph_has_paint(face, g) && (g == 0 || !hb_ot_color_glyph_has_paint(face, g - 1))) ++runs;
    }
    if (!runs) return NULL;
    /* Header (10 bytes), document list: count + 12-byte records, document. */
    const size_t list = 10, records = 2 + 12 * (size_t)runs, size = list + records + sizeof doc - 1;
    unsigned char *t = calloc(1, size);
    if (!t) return NULL;
    put16(t, 0);
    put32(t + 2, list);
    put16(t + list, runs);
    unsigned char *r = t + list + 2;
    for (unsigned g = 0; g < glyphs;) {
        if (!hb_ot_color_glyph_has_paint(face, g)) { ++g; continue; }
        unsigned end = g;
        while (end + 1 < glyphs && hb_ot_color_glyph_has_paint(face, end + 1)) ++end;
        put16(r, g);
        put16(r + 2, end);
        put32(r + 4, records);         /* from the start of the document list */
        put32(r + 8, sizeof doc - 1);
        r += 12;
        g = end + 1;
    }
    memcpy(t + list + records, doc, sizeof doc - 1);

    hb_face_t *out = hb_face_builder_create();
    unsigned count = 64;
    hb_tag_t tags[64];
    count = hb_face_get_table_tags(face, 0, &count, tags);
    for (unsigned i = 0; i < count; ++i) {
        hb_blob_t *b = hb_face_reference_table(face, tags[i]);
        hb_face_builder_add_table(out, tags[i], b);
        hb_blob_destroy(b);
    }
    hb_blob_t *svg = hb_blob_create((const char *)t, (unsigned)size, HB_MEMORY_MODE_READONLY, t, free);
    hb_face_builder_add_table(out, HB_TAG('S', 'V', 'G', ' '), svg);
    hb_blob_destroy(svg);
    printf("font_trim: stand-in SVG table for %u runs of COLRv1 glyphs\n", runs);
    return out;
}

/* "C:/fonts/x.ttf" -> "x.ttf" */
static const char *base_name(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; p++)
        if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

int main(int argc, char **argv)
{
    const int colrv1 = argc == 4 && strcmp(argv[1], "--keep-only-colrv1") == 0;
    if (argc != 3 + colrv1) {
        fprintf(stderr, "usage: font_trim [--keep-only-colrv1] <in.ttf> <out.ttf.zst | out.ttf>\n");
        return 2;
    }
    argv += colrv1;
    hb_blob_t *blob = hb_blob_create_from_file_or_fail(argv[1]);
    if (!blob) { fprintf(stderr, "font_trim: cannot read %s\n", argv[1]); return 1; }
    hb_face_t *face = hb_face_create(blob, 0);

    hb_set_t *all = hb_set_create();
    hb_face_collect_unicodes(face, all);
    hb_subset_input_t *input = hb_subset_input_create_or_fail();
    if (!input) return 1;
    /* Keep every table, name, feature and the glyph ids' order as far as
     * possible: only the icons' code points (and glyphs only they use) go. */
    hb_subset_input_keep_everything(input);
    hb_set_t *keep = hb_subset_input_unicode_set(input);
    hb_set_clear(keep); /* keep_everything selects all code points and glyphs */
    hb_set_clear(hb_subset_input_glyph_set(input));
    size_t dropped = 0;
    for (hb_codepoint_t c = HB_SET_VALUE_INVALID; hb_set_next(all, &c);) {
        if (!colrv1 && is_pua(c)) ++dropped;
        else hb_set_add(keep, c);
    }
    if (colrv1) {
        hb_set_add(hb_subset_input_set(input, HB_SUBSET_SETS_DROP_TABLE_TAG), HB_TAG('S', 'V', 'G', ' '));
    }
    hb_face_t *sub = hb_subset_or_fail(face, input);
    if (!sub) { fprintf(stderr, "font_trim: subsetting %s failed\n", argv[1]); return 1; }
    if (colrv1) {
        hb_face_t *with_svg = add_stand_in_svg(sub);
        if (!with_svg) { fprintf(stderr, "font_trim: %s has no COLRv1 glyphs\n", argv[1]); return 1; }
        hb_face_destroy(sub);
        sub = with_svg;
    }
    hb_blob_t *out = hb_face_reference_blob(sub);
    unsigned len = 0;
    const char *data = hb_blob_get_data(out, &len);
    if (!len) { fprintf(stderr, "font_trim: empty result\n"); return 1; }

    const size_t n = strlen(argv[2]);
    const int zst = n > 4 && strcmp(argv[2] + n - 4, ".zst") == 0;
    const void *bytes = data;
    size_t size = len;
    void *packed = NULL;
    if (zst) {
        size_t cap = ZSTD_compressBound(len);
        packed = malloc(cap);
        if (!packed) return 1;
        /* ZSTD_compress records the original size in the frame, which
         * src/render/assets.c reads (CMake's frames for the other fonts don't). */
        size = ZSTD_compress(packed, cap, data, len, 19);
        if (ZSTD_isError(size)) { fprintf(stderr, "font_trim: %s\n", ZSTD_getErrorName(size)); return 1; }
        bytes = packed;
    }
    FILE *f = fopen(argv[2], "wb");
    if (!f || fwrite(bytes, 1, size, f) != size || fclose(f) != 0) { perror(argv[2]); return 1; }
    const unsigned orig = hb_blob_get_length(blob);
    char details[96], g1[32], g2[32], g3[32];
    const unsigned before = hb_face_get_glyph_count(face), after = hb_face_get_glyph_count(sub);
    if (before == after)
        snprintf(details, sizeof details, "%s glyphs, none removed", human_count(g1, sizeof g1, after));
    else
        snprintf(details, sizeof details, "%s of %s glyphs kept (%s icons removed)",
                 human_count(g1, sizeof g1, after), human_count(g2, sizeof g2, before),
                 human_count(g3, sizeof g3, dropped));
    human_report("font_trim", base_name(argv[1]), orig, len, zst ? size : 0, details);
    free(packed);
    hb_blob_destroy(out);
    hb_face_destroy(sub);
    hb_subset_input_destroy(input);
    hb_set_destroy(all);
    hb_face_destroy(face);
    hb_blob_destroy(blob);
    return 0;
}
