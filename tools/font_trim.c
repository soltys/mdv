/* Build-time helper (never shipped): removes the Nerd Font icons from a
 * Roboto Mono Nerd Font face with HarfBuzz's subsetter and stores the result
 * zstd-compressed (or as plain TTF).
 *
 *   font_trim <in.ttf> <out.ttf.zst | out.ttf>
 *
 * Every code point outside the Private Use Areas (U+E000-F8FF and planes
 * 15-16, where Nerd Fonts puts its ~10,000 icons) is kept, with all tables,
 * layout features and hinting instructions. Only the Regular face keeps its
 * icons: src/fonts.c makes it the first fallback of the Italic, Bold and
 * Bold Italic faces, so an icon in bold code still shows, one cell wide. */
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
    if (argc != 3) {
        fprintf(stderr, "usage: font_trim <in.ttf> <out.ttf.zst | out.ttf>\n");
        return 2;
    }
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
        if (is_pua(c)) ++dropped;
        else hb_set_add(keep, c);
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
    printf("font_trim: %s: %u -> %u bytes (%zu icons removed)%s\n", argv[1],
           hb_blob_get_length(blob), len, dropped, zst ? ", zstd" : "");
    free(packed);
    hb_blob_destroy(out);
    hb_face_destroy(sub);
    hb_subset_input_destroy(input);
    hb_set_destroy(all);
    hb_face_destroy(face);
    hb_blob_destroy(blob);
    return 0;
}
