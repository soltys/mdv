#include "fonts.h"
#include "assets.h"
#include "timing.h"
#include "text.h"

#include <SDL3/SDL.h>

typedef struct FontEntry {
    FontFace face;
    float px;
    TTF_Font *font;
    TTF_Font *math;  /* symbol fallbacks, same size, shared between faces */
    TTF_Font *symbols;
    TTF_Font *nerd;  /* Nerd Font icons for the proportional faces */
    bool owns_fallbacks;
    bool pinned;     /* asked for by the UI (fonts_get): never freed */
    Uint32 used;     /* doc_epoch when last asked for */
} FontEntry;

static const int face_asset[FONT_FACE_COUNT] = {
    [FONT_REGULAR]     = ASSET_ROBOTO_REGULAR,
    [FONT_ITALIC]      = ASSET_ROBOTO_ITALIC,
    [FONT_MEDIUM]      = ASSET_ROBOTO_MEDIUM,
    [FONT_BOLD]        = ASSET_ROBOTO_BOLD,
    [FONT_BOLD_ITALIC] = ASSET_ROBOTO_BOLD_ITALIC,
    [FONT_LIGHT]       = ASSET_ROBOTO_LIGHT,
    [FONT_MONO]        = ASSET_ROBOTO_MONO,
    [FONT_MONO_ITALIC] = ASSET_ROBOTO_MONO_ITALIC,
    [FONT_MONO_BOLD]   = ASSET_ROBOTO_MONO_BOLD,
    [FONT_MONO_BOLD_ITALIC] = ASSET_ROBOTO_MONO_BOLD_ITALIC,
    [FONT_SERIF]       = ASSET_SERIF_REGULAR,
    [FONT_SERIF_ITALIC] = ASSET_SERIF_ITALIC,
    [FONT_SERIF_MEDIUM] = ASSET_SERIF_MEDIUM,
    [FONT_SERIF_BOLD]  = ASSET_SERIF_BOLD,
    [FONT_SERIF_BOLD_ITALIC] = ASSET_SERIF_BOLD_ITALIC,
};

#if MDV_TIMING
static const char *const face_name[FONT_FACE_COUNT] = {
    [FONT_REGULAR] = "Roboto Regular", [FONT_ITALIC] = "Roboto Italic",
    [FONT_MEDIUM] = "Roboto Medium", [FONT_BOLD] = "Roboto Bold",
    [FONT_BOLD_ITALIC] = "Roboto Bold Italic", [FONT_LIGHT] = "Roboto Light",
    [FONT_MONO] = "Roboto Mono", [FONT_MONO_ITALIC] = "Roboto Mono Italic",
    [FONT_MONO_BOLD] = "Roboto Mono Bold", [FONT_MONO_BOLD_ITALIC] = "Roboto Mono Bold Italic",
    [FONT_SERIF] = "Roboto Serif Regular", [FONT_SERIF_ITALIC] = "Roboto Serif Italic",
    [FONT_SERIF_MEDIUM] = "Roboto Serif Medium", [FONT_SERIF_BOLD] = "Roboto Serif Bold",
    [FONT_SERIF_BOLD_ITALIC] = "Roboto Serif Bold Italic",
};
#endif

/* Grows as needed: every zoom step brings a new set of sizes, and a fixed
 * cap (it was 128) silently handed out the first font, so text stopped
 * growing past ~130% zoom while images and diagrams still did. */
static FontEntry *cache;
static int cache_count, cache_cap;

/* Noto Color Emoji, one per size, opened only when some text needs it: it
 * is a 25 MB font that takes ~4 ms to open per size (and must be unpacked
 * first), and most documents have no emoji at all. */
typedef struct EmojiEntry { float px; TTF_Font *font; bool pinned; Uint32 used; } EmojiEntry;
static EmojiEntry *emoji_cache;
static int emoji_count, emoji_cap;

/* Bumped by fonts_doc_begin(); see fonts_doc_collect(). */
static Uint32 doc_epoch = 1, collected_epoch;

/* Makes room for one more element in a growable array. */
static bool grow(void **items, int count, int *cap, size_t item_size)
{
    if (count < *cap) return true;
    int n = *cap ? *cap * 2 : 64;
    void *p = SDL_realloc(*items, (size_t)n * item_size);
    if (!p) return false;
    *items = p;
    *cap = n;
    return true;
}

/* Hinting for the proportional faces (Roboto, Roboto Serif) and the symbol
 * fallbacks. None: glyphs are drawn from the outlines as designed, with the
 * softest anti-aliasing, as macOS and Chrome's grayscale text do. Light snaps heights (baseline, x-height)
 * to pixels: a little sharper, a little harder. Full ("normal") hinting also
 * squeezes every glyph and its advance onto whole pixels; Roboto Serif and
 * the Nerd Font have no hints of their own, so FreeType's auto-hinter does
 * that and the letters come out boxy and unevenly spaced.
 * MDV_FONT_HINTING=none | light | normal overrides it. */
static TTF_HintingFlags text_hinting = TTF_HINTING_NONE;

/* --------------------------------------------- Roboto Serif backtick -- */

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

/* Where the glyph of `cp` is stored in a format 4 cmap subtable at `sub`:
 * the glyphIdArray slot (and the segment's delta), 0 when the segment maps
 * by delta alone or cp is not mapped. */
static uint32_t cmap4_slot(const uint8_t *f, size_t size, uint32_t sub, uint16_t cp, uint16_t *delta)
{
    if (sub + 14 > size || be16(f + sub) != 4) return 0;
    const uint32_t segs = be16(f + sub + 6) / 2u;
    const uint32_t ends = sub + 14, starts = ends + 2 * segs + 2, deltas = starts + 2 * segs, ranges = deltas + 2 * segs;
    if (ranges + 2 * segs > size) return 0;
    for (uint32_t k = 0; k < segs; ++k) {
        if (cp > be16(f + ends + 2 * k)) continue;
        const uint16_t start = be16(f + starts + 2 * k), ro = be16(f + ranges + 2 * k);
        if (cp < start || !ro) return 0;
        const uint32_t slot = ranges + 2 * k + ro + 2u * (uint32_t)(cp - start);
        if (slot + 2 > size) return 0;
        *delta = be16(f + deltas + 2 * k);
        return slot;
    }
    return 0;
}

/* The glyph of `cp` in a format 4 cmap subtable at `sub`, 0 if none. */
static uint16_t cmap4_glyph(const uint8_t *f, size_t size, uint32_t sub, uint16_t cp)
{
    if (sub + 14 > size || be16(f + sub) != 4) return 0;
    const uint32_t segs = be16(f + sub + 6) / 2u;
    const uint32_t ends = sub + 14, starts = ends + 2 * segs + 2, deltas = starts + 2 * segs, ranges = deltas + 2 * segs;
    if (ranges + 2 * segs > size) return 0;
    for (uint32_t k = 0; k < segs; ++k) {
        if (cp > be16(f + ends + 2 * k)) continue;
        const uint16_t start = be16(f + starts + 2 * k), ro = be16(f + ranges + 2 * k);
        const uint16_t delta = be16(f + deltas + 2 * k);
        if (cp < start) return 0;
        if (!ro) return (uint16_t)(cp + delta);
        const uint32_t slot = ranges + 2 * k + ro + 2u * (uint32_t)(cp - start);
        if (slot + 2 > size || !be16(f + slot)) return 0;
        return (uint16_t)(be16(f + slot) + delta);
    }
    return 0;
}

/* Roboto Serif's ` and ´ glyphs are combining marks to its shaping
 * tables (GDEF class 3 and in GPOS mark-to-base), so HarfBuzz gives them no
 * width and puts them on the letter before: "\`code\`" draws as "`codè".
 * In a private copy of the font, U+0060 and U+00B4 use the glyphs of
 * U+02CB and U+02CA instead, which look the same but are ordinary
 * spacing glyphs. Text, copy and search still see the real characters.
 * NULL when the font does not need it. */
static uint8_t *fix_spacing_accents(const void *data, size_t size)
{
    const uint8_t *f = data;
    if (size < 12) return NULL;
    uint32_t cmap = 0;
    const uint16_t tables = be16(f + 4);
    for (uint16_t i = 0; i < tables && 12 + 16u * (i + 1u) <= size; ++i) {
        if (SDL_memcmp(f + 12 + 16 * i, "cmap", 4) == 0) cmap = be32(f + 12 + 16 * i + 8);
    }
    if (!cmap || cmap + 4 > size) return NULL;
    static const uint16_t pairs[][2] = {{0x60, 0x2CB}, {0xB4, 0x2CA}};
    uint8_t *copy = NULL;
    const uint16_t subs = be16(f + cmap + 2);
    for (uint16_t i = 0; i < subs && cmap + 4 + 8u * (i + 1u) <= size; ++i) {
        const uint32_t sub = cmap + be32(f + cmap + 4 + 8 * i + 4);
        for (size_t k = 0; k < SDL_arraysize(pairs); ++k) {
            uint16_t d_from = 0;
            const uint32_t from = cmap4_slot(f, size, sub, pairs[k][0], &d_from);
            const uint16_t gid = cmap4_glyph(f, size, sub, pairs[k][1]); /* the spacing glyph */
            if (!from || !gid) continue;
            const uint16_t stored = (uint16_t)(gid - d_from);       /* as the source slot stores it */
            if (be16(f + from) == stored) continue;
            if (!copy) {
                if (!(copy = SDL_malloc(size))) return NULL;
                SDL_memcpy(copy, data, size);
                f = copy;
            }
            copy[from] = (uint8_t)(stored >> 8);
            copy[from + 1] = (uint8_t)stored;
        }
    }
    return copy;
}

static TTF_Font *open_asset(int asset, float px, TTF_HintingFlags hinting)
{
    const void *data;
    size_t size;
    if (!asset_get(asset, &data, &size)) {
        SDL_SetError("embedded asset %d missing", asset);
        return NULL;
    }
    /* Serif faces: the copy with the fixed backtick, made once per face and
     * kept (FreeType reads the bytes for as long as the font is open). */
    static const int serif_assets[] = {ASSET_SERIF_REGULAR, ASSET_SERIF_ITALIC, ASSET_SERIF_MEDIUM,
                                       ASSET_SERIF_BOLD, ASSET_SERIF_BOLD_ITALIC};
    static void *fixed[SDL_arraysize(serif_assets)];
    static bool tried[SDL_arraysize(serif_assets)];
    static SDL_SpinLock fix_lock;
    for (size_t i = 0; i < SDL_arraysize(serif_assets); ++i) {
        if (serif_assets[i] != asset) continue;
        SDL_LockSpinlock(&fix_lock);
        if (!tried[i]) {
            fixed[i] = fix_spacing_accents(data, size);
            tried[i] = true;
        }
        if (fixed[i]) data = fixed[i];
        SDL_UnlockSpinlock(&fix_lock);
        break;
    }
    /* The IO stream only wraps the bytes (the mapped executable, or the
     * unpacked copy of a compressed font); FreeType reads tables lazily. */
    SDL_IOStream *io = SDL_IOFromConstMem(data, size);
    if (!io) return NULL;
    TTF_Font *font = TTF_OpenFontIO(io, true, px);
    /* Set before any glyph is loaded, so no cache is flushed. */
    if (font) {
        TTF_SetFontHinting(font, hinting);
        mdv_text_register_font(font, data, size, px, hinting);
    }
    return font;
}

static TTF_Font *get_font(FontFace face, float px, bool pin);

static TTF_Font *create_entry(FontFace face, float px, bool pin)
{
    /* Roboto Serif has no Greek (Roboto has): Roboto of the same size comes
     * first in a serif face's fallbacks. Opened before this entry so it is
     * cached (and owns the size's symbol fallbacks) on its own. */
    const bool serif = face >= FONT_SERIF && face <= FONT_SERIF_BOLD_ITALIC;
    TTF_Font *sans = serif ? get_font(FONT_REGULAR, px, pin) : NULL;
    if (!grow((void **)&cache, cache_count, &cache_cap, sizeof *cache)) return NULL;
    TIMING_MARK("(work before font open)");
    /* Monospace faces keep full hinting: whole-pixel advances keep every
     * column on the editor's cell grid and code evenly spaced. */
    const bool mono = face == FONT_MONO || face == FONT_MONO_ITALIC || face == FONT_MONO_BOLD ||
                      face == FONT_MONO_BOLD_ITALIC;
    TTF_Font *font = open_asset(face_asset[face], px, mono ? TTF_HINTING_NORMAL : text_hinting);
    TIMING_MARK("open font %s %.2fpx", face_name[face], px);
    if (!font) return NULL;

    /* One set of fallback faces per size, shared by all text faces of that
     * size. Symbols come before emoji so arrows and check marks stay plain
     * text glyphs (emoji_cluster() routes real emoji to the emoji face). */
    TTF_Font *math = NULL, *symbols = NULL, *nerd = NULL;
    bool owns = true;
    for (int i = 0; i < cache_count; ++i) {
        if (cache[i].px == px && cache[i].owns_fallbacks) {
            math = cache[i].math;
            symbols = cache[i].symbols;
            nerd = cache[i].nerd;
            owns = false;
            break;
        }
    }
    if (owns) {
        math = open_asset(ASSET_NOTO_MATH, px, text_hinting);
        TIMING_MARK("open fallback Noto Sans Math %.2fpx", px);
        symbols = open_asset(ASSET_NOTO_SYMBOLS2, px, text_hinting);
        TIMING_MARK("open fallback Noto Sans Symbols 2 %.2fpx", px);
        nerd = open_asset(ASSET_ROBOTO_MONO, px, text_hinting);
        TIMING_MARK("open fallback Roboto Mono (Nerd icons) %.2fpx", px);
    }
    if (sans) TTF_AddFallbackFont(font, sans);
    if (math) TTF_AddFallbackFont(font, math);
    if (symbols) TTF_AddFallbackFont(font, symbols);
    if (nerd && !mono) TTF_AddFallbackFont(font, nerd);
    /* The emoji face joins the chain only once it has been opened for this
     * size (fonts_get_emoji), then for every face of that size. */
    for (int i = 0; i < emoji_count; ++i) {
        if (emoji_cache[i].px == px && emoji_cache[i].font) TTF_AddFallbackFont(font, emoji_cache[i].font);
    }
    TIMING_MARK("attach fallbacks to %s %.2fpx", face_name[face], px);

    FontEntry *e = &cache[cache_count++];
    e->face = face;
    e->px = px;
    e->font = font;
    e->math = math;
    e->symbols = symbols;
    e->nerd = nerd;
    e->owns_fallbacks = owns;
    e->pinned = pin;
    e->used = doc_epoch;
    return font;
}

static const int serif_assets[] = {
    ASSET_SERIF_REGULAR, ASSET_SERIF_BOLD, ASSET_SERIF_ITALIC,
    ASSET_SERIF_MEDIUM, ASSET_SERIF_BOLD_ITALIC,
};

bool fonts_init(float warm_px, bool serif)
{
    if (!TTF_Init()) return false;
    const char *hint = SDL_getenv("MDV_FONT_HINTING");
    if (hint) {
        if (SDL_strcasecmp(hint, "normal") == 0) text_hinting = TTF_HINTING_NORMAL;
        else if (SDL_strcasecmp(hint, "none") == 0) text_hinting = TTF_HINTING_NONE;
        else if (SDL_strcasecmp(hint, "light") == 0) text_hinting = TTF_HINTING_LIGHT;
    }
    TIMING_MARK("TTF_Init (FreeType, HarfBuzz)");
    /* Warm the body font (and with it FreeType, HarfBuzz and the symbol
     * fallbacks) so the first frame only has to rasterise glyphs. */
    if (!create_entry(serif ? FONT_SERIF : FONT_REGULAR, warm_px, false)) return false;
    /* Unpack the other faces in the background, roughly in the order a
     * page asks for them, so the main thread finds them ready. The emoji
     * font is not among them: see fonts_prefetch_emoji(). Roboto Serif
     * only when it is the body font: otherwise it waits for F7. */
    static const int later[] = {
        ASSET_ROBOTO_BOLD, ASSET_ROBOTO_MEDIUM, ASSET_ROBOTO_ITALIC,
        ASSET_ROBOTO_MONO_BOLD, ASSET_ROBOTO_MONO_ITALIC, ASSET_ROBOTO_BOLD_ITALIC,
        ASSET_ROBOTO_MONO_BOLD_ITALIC, ASSET_ROBOTO_LIGHT,
    };
    static const int later_serif[] = {
        ASSET_SERIF_BOLD, ASSET_SERIF_ITALIC, ASSET_SERIF_MEDIUM,
        ASSET_ROBOTO_MONO_BOLD, ASSET_ROBOTO_MONO_ITALIC, ASSET_SERIF_BOLD_ITALIC,
        ASSET_ROBOTO_MONO_BOLD_ITALIC, ASSET_ROBOTO_REGULAR, ASSET_ROBOTO_MEDIUM,
        ASSET_ROBOTO_LIGHT, ASSET_ROBOTO_BOLD, ASSET_ROBOTO_ITALIC, ASSET_ROBOTO_BOLD_ITALIC,
    };
    if (serif) asset_prefetch(later_serif, (int)SDL_arraysize(later_serif));
    else asset_prefetch(later, (int)SDL_arraysize(later));
    TIMING_MARK("start unpacking the other faces");
    return true;
}

FontFace fonts_body_face(FontFace face, bool serif)
{
    if (!serif) return face;
    switch (face) {
    case FONT_REGULAR:     return FONT_SERIF;
    case FONT_ITALIC:      return FONT_SERIF_ITALIC;
    case FONT_MEDIUM:      return FONT_SERIF_MEDIUM;
    case FONT_BOLD:        return FONT_SERIF_BOLD;
    case FONT_BOLD_ITALIC: return FONT_SERIF_BOLD_ITALIC;
    default:               return face;
    }
}

void fonts_prefetch_serif(void)
{
    asset_prefetch(serif_assets, (int)SDL_arraysize(serif_assets));
}

void fonts_prefetch_emoji(void)
{
    static const int emoji[] = { ASSET_NOTO_EMOJI };
    asset_prefetch(emoji, 1);
}

static TTF_Font *get_font(FontFace face, float px, bool pin)
{
    px = SDL_roundf(px * 4.0f) / 4.0f; /* avoid near-duplicate sizes */
    for (int i = 0; i < cache_count; ++i) {
        FontEntry *e = &cache[i];
        if (e->face != face || e->px != px) continue;
        e->used = doc_epoch;
        if (pin) e->pinned = true;
        /* A serif face falls back to Roboto of its size: keep it too. */
        if (face >= FONT_SERIF && face <= FONT_SERIF_BOLD_ITALIC) get_font(FONT_REGULAR, px, pin);
        return e->font;
    }
    TTF_Font *font = create_entry(face, px, pin);
    if (!font && face != FONT_REGULAR) return get_font(FONT_REGULAR, px, pin);
    return font;
}

TTF_Font *fonts_get(FontFace face, float px)
{
    return get_font(face, px, true);
}

TTF_Font *fonts_doc(FontFace face, float px)
{
    return get_font(face, px, false);
}

static TTF_Font *get_emoji(float px, bool pin)
{
    px = SDL_roundf(px * 4.0f) / 4.0f;
    for (int i = 0; i < emoji_count; ++i) {
        if (emoji_cache[i].px == px) {
            emoji_cache[i].used = doc_epoch;
            if (pin) emoji_cache[i].pinned = true;
            return emoji_cache[i].font;
        }
    }
    if (!grow((void **)&emoji_cache, emoji_count, &emoji_cap, sizeof *emoji_cache)) return NULL;
    TIMING_MARK("(work before font open)");
    TTF_Font *emoji = open_asset(ASSET_NOTO_EMOJI, px, text_hinting);
    /* An event: emoji are often first needed after the first render. */
    TIMING_EVENT("open Noto Color Emoji %.2fpx (first emoji at this size)", px);
    /* Cached even when it failed, so a missing font is not retried for
     * every emoji. */
    emoji_cache[emoji_count] = (EmojiEntry){px, emoji, pin, doc_epoch};
    emoji_count++;
    /* Last in the fallback chain of every face of this size. */
    for (int i = 0; emoji && i < cache_count; ++i) {
        if (cache[i].px == px) TTF_AddFallbackFont(cache[i].font, emoji);
    }
    return emoji;
}

TTF_Font *fonts_get_emoji(float px)
{
    return get_emoji(px, true);
}

TTF_Font *fonts_doc_emoji(float px)
{
    return get_emoji(px, false);
}

void fonts_touch(TTF_Font *font)
{
    if (!font) return;
    for (int i = 0; i < cache_count; ++i) {
        if (cache[i].font == font) { get_font(cache[i].face, cache[i].px, false); return; }
    }
    for (int i = 0; i < emoji_count; ++i) {
        if (emoji_cache[i].font == font) { emoji_cache[i].used = doc_epoch; return; }
    }
}

void fonts_doc_keep(FontFace face, float px)
{
    px = SDL_roundf(px * 4.0f) / 4.0f;
    for (int i = 0; i < cache_count; ++i) {
        if (cache[i].face == face && cache[i].px == px) { fonts_touch(cache[i].font); return; }
    }
}

void fonts_doc_begin(void)
{
    doc_epoch++;
}

/* A size stays when any font of it (a face or the emoji font) is pinned or
 * was used in this epoch: fonts are freed a whole size at a time, so
 * deleting the last italic word while typing does not close and reopen
 * the italic face, but zooming drops every size of the old zoom. */
static bool size_live(float px)
{
    for (int i = 0; i < cache_count; ++i) {
        if (cache[i].px == px && (cache[i].pinned || cache[i].used == doc_epoch)) return true;
    }
    for (int i = 0; i < emoji_count; ++i) {
        if (emoji_cache[i].px == px && (emoji_cache[i].pinned || emoji_cache[i].used == doc_epoch)) return true;
    }
    return false;
}

int fonts_doc_collect(void)
{
    if (collected_epoch == doc_epoch) return 0;
    collected_epoch = doc_epoch;
    /* Every font that goes: faces, the size's fallbacks, its emoji font. */
    TTF_Font **dead = NULL;
    int dead_count = 0, dead_cap = 0;
    bool *drop = SDL_calloc((size_t)cache_count + 1, sizeof(bool));
    bool *drop_emoji = SDL_calloc((size_t)emoji_count + 1, sizeof(bool));
    if (!drop || !drop_emoji) { SDL_free(drop); SDL_free(drop_emoji); return 0; }
#define DEAD(f) do { if ((f) && grow((void **)&dead, dead_count, &dead_cap, sizeof *dead)) dead[dead_count++] = (f); } while (0)
    for (int i = 0; i < cache_count; ++i) {
        if (size_live(cache[i].px)) continue;
        drop[i] = true;
        DEAD(cache[i].font);
        if (cache[i].owns_fallbacks) {
            DEAD(cache[i].math);
            DEAD(cache[i].symbols);
            DEAD(cache[i].nerd);
        }
    }
    for (int i = 0; i < emoji_count; ++i) {
        if (size_live(emoji_cache[i].px)) continue;
        drop_emoji[i] = true;
        DEAD(emoji_cache[i].font);
    }
#undef DEAD
    int closed = 0;
    if (dead_count) {
        /* The text engine forgets their glyphs and subpixel faces first:
         * a new font could be allocated at a freed one's address. */
        mdv_text_forget_fonts(dead, dead_count);
        /* Closing a font also takes it out of every fallback chain and
         * leaves TTF_Text objects made with it without a font. */
        for (int i = 0; i < dead_count; ++i) TTF_CloseFont(dead[i]);
        closed = dead_count;
        int n = 0;
        for (int i = 0; i < cache_count; ++i) if (!drop[i]) cache[n++] = cache[i];
        cache_count = n;
        n = 0;
        for (int i = 0; i < emoji_count; ++i) if (!drop_emoji[i]) emoji_cache[n++] = emoji_cache[i];
        emoji_count = n;
        TIMING_EVENT("freed %d fonts of unused sizes (%d faces kept)", closed, cache_count);
    }
    SDL_free(dead);
    SDL_free(drop);
    SDL_free(drop_emoji);
    return closed;
}

void fonts_shutdown(void)
{
    for (int i = 0; i < cache_count; ++i) {
        TTF_CloseFont(cache[i].font);
    }
    for (int i = 0; i < emoji_count; ++i) {
        if (emoji_cache[i].font) TTF_CloseFont(emoji_cache[i].font);
    }
    emoji_count = 0;
    for (int i = 0; i < cache_count; ++i) {
        if (!cache[i].owns_fallbacks) continue;
        if (cache[i].math) TTF_CloseFont(cache[i].math);
        if (cache[i].symbols) TTF_CloseFont(cache[i].symbols);
        if (cache[i].nerd) TTF_CloseFont(cache[i].nerd);
    }
    cache_count = 0;
    TTF_Quit();
}
