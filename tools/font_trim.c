/* Build-time helper (never shipped): trims an embedded font with HarfBuzz's
 * subsetter and stores the result zstd-compressed (or as plain TTF).
 *
 *   font_trim [--emoji] <in.ttf> <out.ttf.zst | out.ttf>
 *
 * Default (Roboto Mono Nerd Font faces): every code point outside the
 * Private Use Areas (U+E000-F8FF and planes 15-16, where Nerd Fonts puts
 * its ~10,000 icons) is kept, with all tables, layout features and hinting
 * instructions. Only the Regular face keeps its icons: src/fonts.c makes it
 * the first fallback of the Italic, Bold and Bold Italic faces, so an icon
 * in bold code still shows, one cell wide.
 *
 * --emoji (Noto Color Emoji): every code point is kept, but the COLRv1
 * colour outlines (COLR + CPAL and the ~38,000 glyphs only they use) go.
 * The font carries each emoji twice, also as SVG, and FreeType only draws
 * the SVG copy (COLRv1 needs a painter FreeType does not have). */
#include <hb.h>
#include <hb-subset.h>
#include <zstd.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int is_pua(hb_codepoint_t c)
{
    return (c >= 0xE000 && c <= 0xF8FF) || c >= 0xF0000;
}

int main(int argc, char **argv)
{
    const int emoji = argc == 4 && strcmp(argv[1], "--emoji") == 0;
    if (argc != 3 + emoji) {
        fprintf(stderr, "usage: font_trim [--emoji] <in.ttf> <out.ttf.zst | out.ttf>\n");
        return 2;
    }
    argv += emoji;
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
        if (!emoji && is_pua(c)) ++dropped;
        else hb_set_add(keep, c);
    }
    if (emoji) {
        hb_set_t *drop = hb_subset_input_set(input, HB_SUBSET_SETS_DROP_TABLE_TAG);
        hb_set_add(drop, HB_TAG('C', 'O', 'L', 'R'));
        hb_set_add(drop, HB_TAG('C', 'P', 'A', 'L'));
    }
    hb_face_t *sub = hb_subset_or_fail(face, input);
    if (!sub) { fprintf(stderr, "font_trim: subsetting %s failed\n", argv[1]); return 1; }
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
         * src/assets.c reads (CMake's frames for the other fonts don't). */
        size = ZSTD_compress(packed, cap, data, len, 19);
        if (ZSTD_isError(size)) { fprintf(stderr, "font_trim: %s\n", ZSTD_getErrorName(size)); return 1; }
        bytes = packed;
    }
    FILE *f = fopen(argv[2], "wb");
    if (!f || fwrite(bytes, 1, size, f) != size || fclose(f) != 0) { perror(argv[2]); return 1; }
    printf("font_trim: %s: %u -> %u bytes, %u -> %u glyphs (%zu icons removed)%s\n", argv[1],
           hb_blob_get_length(blob), len, hb_face_get_glyph_count(face),
           hb_face_get_glyph_count(sub), dropped, zst ? ", zstd" : "");
    free(packed);
    hb_blob_destroy(out);
    hb_face_destroy(sub);
    hb_subset_input_destroy(input);
    hb_set_destroy(all);
    hb_face_destroy(face);
    hb_blob_destroy(blob);
    return 0;
}
