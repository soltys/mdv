/* The preview: lays out a Document into lines of styled text, tables,
 * code blocks, diagrams and math (drawing is view_draw.c, selection and
 * search view_select.c, copy as HTML view_copy.c). */
#include "view.h"
#include "view_internal.h"
#include "diagram.h"
#include "mermaid_render.h"
#include "text.h"
#include "emoji.h"
#include "fonts.h"
#include "texmath.h"

const float view_heading_scale[7] = {1.0f, 2.0f, 1.5f, 1.25f, 1.0f, 0.875f, 0.85f};

/* ------------------------------------------------------------ layout -- */

typedef struct TextStyle {
    FontFace face;            /* base face (FONT_REGULAR, FONT_BOLD for headings, FONT_MONO for code) */
    float px;
    SDL_Color color;
    bool pre;                 /* keep whitespace, break only at newlines */
    float line_factor;
    bool sans;                /* stays Open Sans in serif mode (code block labels) */
    bool center;              /* centre each line (align="center" HTML blocks) */
} TextStyle;

typedef struct Tok {
    uint32_t start, len;      /* relative to text */
    TTF_Font *font;
    uint16_t style;
    uint8_t color_class;
    uint8_t kind;             /* TOK_* */
    uint32_t url, url_len;
    uint32_t href, href_len;  /* image inside a link: the link's target */
    Image *img;
    struct MathBox *math;     /* TOK_MATH */
    float math_h, math_d;     /* TOK_MATH: the formula's height and depth */
    float w, h, ascent, lineskip; /* w includes pad_l / pad_r */
    float pad_l, pad_r;       /* inline code: room for its background */
    bool joined;              /* second half of a word broken to fit the line */
} Tok;

enum { TOK_WORD, TOK_SPACE, TOK_NEWLINE, TOK_IMAGE, TOK_MATH };

/* Longest word token; longer words are cut into pieces (see tokenize). */
#define MAX_WORD_BYTES 1024

static Tok *toks;
static int tok_count, tok_cap;
static int layout_item_index; /* item being laid out, stamped on fragments */

static FontFace styled_face(FontFace base, uint16_t style)
{
    if (style & (ST_CODE | ST_KBD)) return FONT_MONO;
    bool bold = (style & ST_BOLD) || base == FONT_BOLD || base == FONT_BOLD_ITALIC;
    bool italic = (style & ST_ITALIC) || base == FONT_ITALIC || base == FONT_BOLD_ITALIC;
    if (base == FONT_MONO || base == FONT_MONO_ITALIC || base == FONT_MONO_BOLD ||
        base == FONT_MONO_BOLD_ITALIC) {
        return bold ? (italic ? FONT_MONO_BOLD_ITALIC : FONT_MONO_BOLD)
                    : (italic ? FONT_MONO_ITALIC : FONT_MONO);
    }
    return bold ? (italic ? FONT_BOLD_ITALIC : FONT_BOLD) : (italic ? FONT_ITALIC : base);
}

static void push_tok(const Tok *t)
{
    if (tok_count == tok_cap) {
        tok_cap = tok_cap ? tok_cap * 2 : 1024;
        toks = SDL_realloc(toks, sizeof(Tok) * (size_t)tok_cap);
    }
    toks[tok_count++] = *t;
}

/* Word widths, cached by (font, text). Measuring shapes the text with
 * HarfBuzz; the same words come back on every relayout (each keystroke of
 * the live preview re-lays out the document, and so does a resize), so most
 * lookups hit. Main thread only; emptied when fonts are freed (collect_fonts). */
typedef struct WidthEntry { uint64_t hash; TTF_Font *font; uint32_t len; int w; } WidthEntry;
static WidthEntry *width_cache;
static uint32_t width_cap, width_count;

static uint64_t hash_bytes(const char *p, size_t n)
{
    uint64_t h = 1469598103934665603ull; /* FNV-1a */
    for (size_t i = 0; i < n; ++i) { h ^= (unsigned char)p[i]; h *= 1099511628211ull; }
    return h;
}

static int text_width(TTF_Font *font, const char *str, uint32_t len)
{
    if (len == 0) return 0;
    const uint64_t h = hash_bytes(str, len) ^ ((uint64_t)(uintptr_t)font * 0x9E3779B97F4A7C15ull);
    if (width_count * 2 >= width_cap) { /* grow, or start over when huge */
        uint32_t cap = width_cap ? width_cap * 2 : 1u << 14;
        if (cap > (1u << 21)) { cap = width_cap; width_count = 0; SDL_memset(width_cache, 0, sizeof(WidthEntry) * cap); }
        else {
            WidthEntry *old = width_cache;
            uint32_t old_cap = width_cap;
            width_cache = SDL_calloc(cap, sizeof(WidthEntry));
            width_cap = cap;
            for (uint32_t i = 0; i < old_cap; ++i) {
                if (!old[i].font) continue;
                uint32_t j = (uint32_t)old[i].hash & (cap - 1);
                while (width_cache[j].font) j = (j + 1) & (cap - 1);
                width_cache[j] = old[i];
            }
            SDL_free(old);
        }
    }
    uint32_t j = (uint32_t)h & (width_cap - 1);
    for (; width_cache[j].font; j = (j + 1) & (width_cap - 1)) {
        const WidthEntry *e = &width_cache[j];
        if (e->hash == h && e->font == font && e->len == len) return e->w;
    }
    int w = 0, hh = 0;
    TTF_GetStringSize(font, str, len, &w, &hh);
    width_cache[j] = (WidthEntry){h, font, len, w};
    width_count++;
    return w;
}

static void measure(Tok *t, const char *text)
{
    t->w = (float)text_width(t->font, text + t->start, t->len);
    t->ascent = (float)TTF_GetFontAscent(t->font);
    t->lineskip = (float)TTF_GetFontLineSkip(t->font);
    t->h = t->lineskip;
}

/* ------------------------------------------------------------- math -- */

typedef struct ViewMath {
    uint64_t hash;
    uint32_t len;
    float px;
    bool display, used;
    MathBox *box;
} ViewMath;

/* The typeset formula for src[0, n) at px, made once per view. */
static MathBox *view_math(View *v, const char *src, uint32_t n, bool display, float px)
{
    const uint64_t h = hash_bytes(src, n);
    for (int i = 0; i < v->math_count; ++i) {
        ViewMath *m = &v->math[i];
        if (m->hash == h && m->len == n && m->px == px && m->display == display) {
            m->used = true;
            return m->box;
        }
    }
    MathBox *box = math_layout(src, n, display, px);
    if (!box) return NULL;
    if (v->math_count == v->math_cap) {
        int cap = v->math_cap ? v->math_cap * 2 : 64;
        ViewMath *m = SDL_realloc(v->math, sizeof(ViewMath) * (size_t)cap);
        if (!m) { math_free(box); return NULL; }
        v->math = m;
        v->math_cap = cap;
    }
    v->math[v->math_count++] = (ViewMath){h, n, px, display, true, box};
    return box;
}

/* No frag points at a formula now: keep the ones the last layout used. */
static void math_collect(View *v, bool all)
{
    int k = 0;
    for (int i = 0; i < v->math_count; ++i) {
        ViewMath m = v->math[i];
        if (all || !m.used) { math_free(m.box); continue; }
        m.used = false;
        v->math[k++] = m;
    }
    v->math_count = k;
}

/* Splits a styled segment [a, b) into tokens. */
static void tokenize(View *v, const char *text, uint32_t a, uint32_t b, const Span *sp,
                     const TextStyle *ts, const char *doc_path)
{
    uint16_t style = sp ? sp->style : 0;
    float px = ts->px * ((style & ST_CODE) && !ts->pre ? 0.875f : 1.0f);
    if (style & ST_KBD) px = ts->px * 0.8f;
    if (style & (ST_SUB | ST_SUP)) px = SDL_roundf(px * 0.75f);
    /* <sup> / <sub>: raised / lowered by moving the baseline (ascent). */
    const float rise = style & ST_SUP ? ts->px * 0.35f : style & ST_SUB ? -ts->px * 0.2f : 0.0f;
    TTF_Font *font = fonts_doc(fonts_body_face(styled_face(ts->face, style), v->serif && !ts->sans), px);

    Tok base;
    SDL_zero(base);
    base.style = style;
    base.color_class = sp ? sp->color : 0;
    base.url = sp ? sp->url : 0;
    base.url_len = sp ? sp->url_len : 0;
    base.href = sp ? sp->href : 0;
    base.href_len = sp ? sp->href_len : 0;

    if ((style & ST_MATH) && sp && b > a) {
        /* The whole $..$ / $$..$$ is one box; "$$" means display style. */
        uint32_t d = 0;
        while (a + d < b && text[a + d] == '$') d++;
        const uint32_t inner = b - a > 2 * d ? b - a - 2 * d : 0;
        MathBox *box = view_math(v, text + a + d, inner, d >= 2, ts->px);
        if (box) {
            Tok t = base;
            t.kind = TOK_MATH;
            t.start = a;
            t.len = b - a;
            t.font = fonts_doc(fonts_body_face(ts->face, v->serif && !ts->sans), ts->px);
            t.math = box;
            float w, h, dd;
            math_box_size(box, &w, &h, &dd);
            t.w = SDL_ceilf(w);
            t.math_h = h;
            t.math_d = dd;
            t.ascent = (float)TTF_GetFontAscent(t.font);
            t.lineskip = (float)TTF_GetFontLineSkip(t.font);
            t.h = t.lineskip;
            push_tok(&t);
            return;
        }
    }
    if ((style & ST_IMAGE) && sp && sp->url_len) {
        Image *img = images_get(doc_path, document_str(v->doc, sp->url), sp->url_len);
        if (img->state == IMAGE_READY) {
            Tok t = base;
            t.kind = TOK_IMAGE;
            t.start = a;
            t.len = b - a;
            t.img = img;
            t.font = font;
            /* <img width height>: one given keeps the aspect ratio. */
            float iw = (float)img->w, ih = (float)img->h;
            if (sp->img_w && sp->img_h) iw = sp->img_w, ih = sp->img_h;
            else if (sp->img_w && img->w > 0) ih = ih * sp->img_w / (float)img->w, iw = sp->img_w;
            else if (sp->img_h && img->h > 0) iw = iw * sp->img_h / (float)img->h, ih = sp->img_h;
            t.w = SDL_roundf(iw * v->scale);
            t.h = SDL_roundf(ih * v->scale);
            t.ascent = t.h;
            t.lineskip = t.h;
            push_tok(&t);
            return;
        }
        /* Loading or failed: show the alt text. */
        base.style = (uint16_t)((style & ~ST_IMAGE) | ST_ITALIC);
        /* A linked image's alt text links where the image would. */
        if (sp->href_len) {
            base.url = sp->href;
            base.url_len = sp->href_len;
        }
        font = fonts_doc(fonts_body_face(styled_face(ts->face, base.style), v->serif && !ts->sans), px);
        base.img = img;
    }

    const int first_tok = tok_count;
    uint32_t i = a;
    bool word_continues = false; /* the last word was cut at MAX_WORD_BYTES */
    while (i < b) {
        Tok t = base;
        t.start = i;
        t.font = font;
        const bool joined = word_continues;
        word_continues = false;
        char c = text[i];
        if (c == '\n') {
            t.kind = TOK_NEWLINE;
            t.len = 1;
            t.font = font;
            t.w = 0;
            t.ascent = (float)TTF_GetFontAscent(font);
            t.lineskip = (float)TTF_GetFontLineSkip(font);
            t.h = t.lineskip;
            push_tok(&t);
            i++;
            continue;
        }
        size_t em = emoji_cluster(text + i, b - i);
        if (em) {
            uint32_t cp;
            utf8_decode(text + i, b - i, &cp);
            /* Opened here, on the first real emoji, not for every run. */
            TTF_Font *emoji_font = fonts_doc_emoji(px);
            if (emoji_font && TTF_FontHasGlyph(emoji_font, cp)) {
                t.kind = TOK_WORD;
                t.len = (uint32_t)em;
                t.font = emoji_font;
                measure(&t, text);
                push_tok(&t);
                i += (uint32_t)em;
                continue;
            }
        }
        if (!ts->pre && (c == ' ' || c == '\t')) {
            uint32_t j = i;
            while (j < b && (text[j] == ' ' || text[j] == '\t')) j++;
            t.kind = TOK_SPACE;
            t.len = j - i;
            measure(&t, text);
            push_tok(&t);
            i = j;
            continue;
        }
        /* Word: up to whitespace, newline or an emoji. In pre mode spaces
         * belong to the word. */
        uint32_t j = i;
        while (j < b) {
            char d = text[j];
            if (d == '\n') break;
            if (!ts->pre && (d == ' ' || d == '\t')) break;
            if ((unsigned char)d >= 0x80 && j > i && emoji_cluster(text + j, b - j)) break;
            j++;
        }
        if (j == i) j = i + 1;
        /* A very long word (a pasted blob, 100 KB of "[") is cut into
         * pieces that are measured, and later broken to fit lines, one at
         * a time: measuring and re-breaking the whole word for every line
         * took minutes. The pieces join without a gap, like a word broken
         * to fit a line. */
        if (j - i > MAX_WORD_BYTES) {
            j = i + MAX_WORD_BYTES;
            while (j > i + 1 && ((unsigned char)text[j] & 0xC0) == 0x80) j--;
            word_continues = true;
        }
        t.kind = TOK_WORD;
        t.len = j - i;
        t.joined = joined;
        measure(&t, text);
        t.ascent += rise;
        push_tok(&t);
        i = j;
    }
    /* Inline code: its background reaches CODE_SPAN_PAD past the text on
     * both sides; keep that room in the layout so the box never touches or
     * covers the neighbouring text (a comma, the space after it). */
    if ((style & (ST_CODE | ST_KBD)) && !ts->pre && tok_count > first_tok) {
        const float pad = SDL_roundf((style & ST_KBD ? KBD_PAD : CODE_SPAN_PAD) * v->scale);
        toks[first_tok].pad_l = pad;
        toks[first_tok].w += pad;
        toks[tok_count - 1].pad_r = pad;
        toks[tok_count - 1].w += pad;
    }
}

/* Splits toks[k], a word wider than `room`, after the longest prefix that
 * fits (at least one character), so overlong words (paths, identifiers in
 * narrow table columns) wrap instead of running out of their box. Returns
 * false if the word cannot be split. */
static bool split_tok(int k, const char *text, float room)
{
    Tok *t = &toks[k];
    if (t->kind != TOK_WORD || t->len < 2) return false;
    const char *str = text + t->start;
    size_t bytes = 0;
    int mw = 0;
    float avail = room - t->pad_l;
    TTF_MeasureString(t->font, str, t->len, avail > 0 ? (int)avail : 0, &mw, &bytes);
    if (bytes == 0) { /* not even one character fits: take one anyway */
        bytes = 1;
        while (bytes < t->len && ((unsigned char)str[bytes] & 0xC0) == 0x80) bytes++;
    }
    while (bytes > 0 && bytes < t->len && ((unsigned char)str[bytes] & 0xC0) == 0x80) bytes--;
    if (bytes == 0 || bytes >= t->len) return false;

    Tok rest = *t;
    push_tok(&rest); /* grow by one (may move toks) */
    t = &toks[k];
    SDL_memmove(&toks[k + 2], &toks[k + 1], sizeof(Tok) * (size_t)(tok_count - k - 2));
    Tok *head = &toks[k], *tail = &toks[k + 1];
    *tail = *head;
    head->len = (uint32_t)bytes;
    head->pad_r = 0;
    head->w = (float)text_width(head->font, str, head->len) + head->pad_l;
    tail->start += (uint32_t)bytes;
    tail->len -= (uint32_t)bytes;
    tail->pad_l = 0;
    tail->joined = true;
    tail->w = (float)text_width(tail->font, text + tail->start, tail->len) + tail->pad_r;
    return true;
}

/* The widest run that layout_text() cannot break (tokens between spaces),
 * i.e. the narrowest the text can be laid out without breaking words. Uses
 * the tokens of the last layout_text() call. */
static float min_text_width(void)
{
    float best = 0, run = 0;
    for (int i = 0; i < tok_count; ++i) {
        if (toks[i].kind == TOK_SPACE || toks[i].kind == TOK_NEWLINE) run = 0;
        else run += toks[i].w;
        best = SDL_max(best, run);
    }
    return best;
}

/* <span style="color:..">: the author's colour, unless it would vanish
 * into the background (black text on the dark theme, white on the light
 * one): then the normal text colour. */
static SDL_Color author_color(const View *v, uint32_t rgba, SDL_Color fallback)
{
    SDL_Color c = {(Uint8)(rgba >> 24), (Uint8)(rgba >> 16), (Uint8)(rgba >> 8), 255};
    const SDL_Color bg = v->theme.bg;
    const int lum = (c.r * 299 + c.g * 587 + c.b * 114) / 1000;
    const int bg_lum = (bg.r * 299 + bg.g * 587 + bg.b * 114) / 1000;
    return SDL_abs(lum - bg_lum) < 60 ? fallback : c;
}

static SDL_Color tok_color(View *v, const Tok *t, const TextStyle *ts)
{
    if ((t->style & ST_COLOR) && t->color_class && t->color_class <= v->doc->color_count)
        return author_color(v, v->doc->colors[t->color_class - 1], ts->color);
    if (t->color_class && t->color_class < HL_COUNT) return v->theme.syntax[t->color_class];
    if (t->style & ST_LINK) return v->theme.accent;
    if (t->img) return v->theme.muted;
    return ts->color;
}

static void push_frag(View *v, const Frag *f)
{
    if (v->frag_count == v->frag_cap) {
        v->frag_cap = v->frag_cap ? v->frag_cap * 2 : 4096;
        v->frags = SDL_realloc(v->frags, sizeof(Frag) * (size_t)v->frag_cap);
    }
    v->frags[v->frag_count++] = *f;
}

/* Lays out styled text into `width`. With out == NULL only measures and
 * returns the widest line (used for table column widths). */
static float layout_text(View *v, Para *out, uint32_t text_off, uint32_t len,
                         const Span *spans, uint32_t span_count, float width,
                         const TextStyle *ts)
{
    const char *text = v->doc->strings + text_off;
    const char *doc_path = v->doc->path;
    tok_count = 0;

    /* Segments: gaps between spans use the default style. */
    uint32_t pos = 0;
    for (uint32_t i = 0; i < span_count; ++i) {
        const Span *sp = &spans[i];
        if (sp->len == 0) continue;
        if (sp->start > pos) tokenize(v, text, pos, sp->start, NULL, ts, doc_path);
        tokenize(v, text, sp->start, sp->start + sp->len, sp, ts, doc_path);
        pos = sp->start + sp->len;
    }
    if (pos < len) tokenize(v, text, pos, len, NULL, ts, doc_path);

    if (out) {
        out->first = v->frag_count;
        out->count = 0;
        out->w = out->h = 0;
    }

    float max_w = 0;
    float y = 0;
    int i = 0;
    if (tok_count == 0 && out) {
        TTF_Font *f = fonts_doc(fonts_body_face(ts->face, v->serif && !ts->sans), ts->px);
        out->h = SDL_roundf((float)TTF_GetFontLineSkip(f) * ts->line_factor);
        return 0;
    }
    while (i < tok_count) {
        /* Collect one line: tokens [i, end). */
        float x = 0;
        int end = i;
        while (end < tok_count && toks[end].kind == TOK_SPACE && !ts->pre) end++; /* skip leading spaces */
        int line_start = end;
        int last_break = -1;
        while (end < tok_count) {
            Tok *t = &toks[end];
            if (t->kind == TOK_NEWLINE) break;
            if (t->kind == TOK_SPACE) last_break = end;
            /* A word wider than the whole line: break it (otherwise it would
             * stick out of its column or the page). */
            if (out && !ts->pre && end == line_start && t->w > width) {
                split_tok(end, text, width);
                t = &toks[end]; /* split_tok may have moved toks (realloc) */
            }
            if (!ts->pre && x + t->w > width && end > line_start && t->kind != TOK_SPACE) {
                /* wrap: at the last space if there is one on this line */
                if (last_break > line_start) end = last_break;
                break;
            }
            x += t->w;
            end++;
        }
        /* Metrics of the line. */
        float asc = 0, skip = 0, math_h = 0, math_d = 0;
        for (int k = line_start; k < end; ++k) {
            if (toks[k].kind == TOK_IMAGE) {
                asc = SDL_max(asc, toks[k].h);
                skip = SDL_max(skip, toks[k].h);
            } else {
                asc = SDL_max(asc, toks[k].ascent);
                skip = SDL_max(skip, toks[k].lineskip);
            }
            if (toks[k].kind == TOK_MATH) {
                math_h = SDL_max(math_h, toks[k].math_h);
                math_d = SDL_max(math_d, toks[k].math_d);
            }
        }
        if (skip == 0) { /* empty line */
            Tok *t = &toks[SDL_min(end, tok_count - 1)];
            asc = t->ascent;
            skip = t->lineskip;
        }
        bool has_image = false;
        for (int k = line_start; k < end; ++k) if (toks[k].kind == TOK_IMAGE) has_image = true;
        float line_h = has_image ? skip : SDL_roundf(skip * ts->line_factor);
        float base = has_image ? asc : SDL_roundf((line_h - skip) * 0.5f + asc);
        if (math_h > 0 || math_d > 0) {
            /* Tall formulas (fractions, sums) open the line up. */
            const float gap = SDL_roundf(ts->px * 0.15f);
            const float top = SDL_ceilf(math_h + gap - base);
            if (top > 0) { base += top; line_h += top; }
            const float bottom = SDL_ceilf(math_d + gap - (line_h - base));
            if (bottom > 0) line_h += bottom;
        }

        /* Place fragments. */
        x = 0;
        Frag *cur = NULL;
        const int line_first_frag = out ? v->frag_count : 0;
        for (int k = line_start; k < end; ++k) {
            Tok *t = &toks[k];
            if (out) {
                float ty = y + base - (t->kind == TOK_IMAGE ? t->h : t->kind == TOK_MATH ? t->math_h : t->ascent);
                SDL_Color c = tok_color(v, t, ts);
                bool mergeable = cur && t->kind != TOK_IMAGE && t->kind != TOK_MATH && !cur->img && !cur->math &&
                                 t->pad_l == 0 && cur->pad_r == 0 && !t->joined &&
                                 cur->font == t->font && cur->style == t->style &&
                                 cur->url == t->url && cur->str + cur->len == text_off + t->start &&
                                 SDL_memcmp(&cur->color, &c, sizeof(c)) == 0;
                if (mergeable) {
                    cur->len += t->len;
                    cur->w = x + t->w - cur->x;
                    cur->pad_r = t->pad_r;
                } else if (!(t->kind == TOK_SPACE && !(t->style & (ST_CODE | ST_KBD | ST_LINK | ST_STRIKE)))) {
                    Frag f;
                    SDL_zero(f);
                    f.x = x;
                    f.y = ty;
                    f.w = t->w;
                    f.pad_l = t->pad_l;
                    f.pad_r = t->pad_r;
                    f.joined = t->joined;
                    f.h = t->kind == TOK_IMAGE ? t->h : t->kind == TOK_MATH ? t->math_h + t->math_d : t->lineskip;
                    f.str = text_off + t->start;
                    f.len = t->len;
                    f.font = t->font;
                    f.color = c;
                    f.style = t->style;
                    f.url = t->url;
                    f.url_len = t->url_len;
                    f.href = t->href;
                    f.href_len = t->href_len;
                    f.img = t->kind == TOK_IMAGE ? t->img : NULL;
                    f.math = t->kind == TOK_MATH ? t->math : NULL;
                    f.item = layout_item_index;
                    push_frag(v, &f);
                    cur = &v->frags[v->frag_count - 1];
                } else {
                    cur = NULL; /* plain spaces are not drawn */
                }
            }
            x += t->w;
        }
        if (out) {
            /* A merged fragment is drawn as one string, which is a pixel or
             * two wider than the sum of its tokens: each token's width is
             * rounded down, and without full hinting advances are
             * fractional. Use the drawn width, so the next fragment does
             * not overlap this one (spaces vanished before "italic"). */
            float shift = 0;
            for (int k = line_first_frag; k < v->frag_count; ++k) {
                Frag *f = &v->frags[k];
                f->x += shift;
                if (f->img || f->math || f->len == 0) continue;
                const float real = (float)text_width(f->font, v->doc->strings + f->str, f->len) +
                                   f->pad_l + f->pad_r;
                shift += real - f->w;
                f->w = real;
            }
            x += shift;
        }
        /* Do not count trailing spaces in the width. */
        float w = x;
        for (int k = end - 1; k >= line_start && toks[k].kind == TOK_SPACE; --k) w -= toks[k].w;
        max_w = SDL_max(max_w, w);
        if (out && ts->center && width < 1e8f && w < width) {
            const float dx = SDL_floorf((width - w) * 0.5f);
            for (int k = line_first_frag; k < v->frag_count; ++k) v->frags[k].x += dx;
        }
        y += line_h;

        i = end;
        if (i < tok_count && toks[i].kind == TOK_NEWLINE) i++;
        else if (i < tok_count && toks[i].kind == TOK_SPACE) i++;
    }
    if (out) {
        out->count = v->frag_count - out->first;
        out->w = max_w;
        out->h = y;
    }
    return max_w;
}

static Para layout_para(View *v, uint32_t text, uint32_t len, uint32_t span_first,
                        uint32_t span_count, float width, const TextStyle *ts)
{
    Para p;
    SDL_zero(p);
    layout_text(v, &p, text, len, v->doc->spans + span_first, span_count, width, ts);
    return p;
}

static TextStyle body_style(const View *v, const Block *b)
{
    TextStyle ts;
    ts.face = FONT_REGULAR;
    ts.px = v->body_px * v->scale;
    /* Quotes are muted; an alert's own text is not (as on GitHub). */
    ts.color = b->quote_depth > (b->alert ? 1 : 0) ? v->theme.muted : v->theme.text;
    ts.pre = false;
    ts.line_factor = LINE_FACTOR;
    ts.sans = false;
    ts.center = b->center != 0;
    if (b->kind == BLOCK_HEADING) {
        ts.face = b->level <= 4 ? FONT_BOLD : FONT_MEDIUM;
        ts.px = v->body_px * v->scale * view_heading_scale[b->level <= 6 ? b->level : 6];
        ts.color = v->theme.heading;
        ts.line_factor = 1.08f; /* ~1.47 em */
    } else if (b->kind == BLOCK_CODE || b->kind == BLOCK_HTML) {
        ts.face = FONT_MONO;
        ts.px = v->body_px * 0.875f * v->scale;
        ts.color = v->theme.block_text;
        ts.pre = true;
        ts.line_factor = 1.35f;
    }
    return ts;
}

static void layout_table(View *v, ViewItem *it, float width)
{
    const Block *b = it->block;
    const Document *doc = v->doc;
    const float s = v->scale;
    int cols = b->cols, rows = b->rows;
    if (cols == 0 || rows == 0) { it->h = 0; return; }

    SDL_free(it->cells);
    SDL_free(it->col_w);
    SDL_free(it->row_h);
    it->cells = SDL_calloc(b->cell_count ? b->cell_count : 1, sizeof(ViewCell));
    it->col_w = SDL_calloc((size_t)cols, sizeof(float));
    it->row_h = SDL_calloc((size_t)rows, sizeof(float));
    float *natural = SDL_calloc((size_t)cols, sizeof(float));
    float *minimum = SDL_calloc((size_t)cols, sizeof(float));

    TextStyle ts = body_style(v, b);
    TextStyle hs = ts;
    hs.face = FONT_BOLD;
    ts.line_factor = hs.line_factor = 1.12f; /* ~1.53 em */
    const float pad_x = CELL_PAD_X * s, pad_y = CELL_PAD_Y * s;

    for (uint32_t i = 0; i < b->cell_count; ++i) {
        const TableCell *c = &doc->cells[b->cell_first + i];
        float w = layout_text(v, NULL, c->text, c->text_len, doc->spans + c->span_first,
                              c->span_count, 1e9f, c->row == 0 ? &hs : &ts);
        natural[c->col] = SDL_max(natural[c->col], SDL_ceilf(w) + 2 * pad_x);
        minimum[c->col] = SDL_max(minimum[c->col], SDL_ceilf(min_text_width()) + 2 * pad_x);
    }
    /* Like an HTML table: natural widths if they fit; otherwise every column
     * keeps its longest unbreakable word and the rest of the room goes to
     * the columns in proportion to what they still want. Only when even the
     * longest words do not fit do columns shrink below them (and the words
     * are broken). */
    float total = 0, total_min = 0;
    for (int c = 0; c < cols; ++c) {
        natural[c] = SDL_max(natural[c], 3 * pad_x);
        minimum[c] = SDL_min(SDL_max(minimum[c], 3 * pad_x), natural[c]);
        total += natural[c];
        total_min += minimum[c];
    }
    for (int c = 0; c < cols; ++c) {
        float cw;
        if (total <= width) cw = natural[c];
        else if (total_min >= width) cw = minimum[c] * width / total_min;
        else cw = minimum[c] + (natural[c] - minimum[c]) * (width - total_min) / (total - total_min);
        it->col_w[c] = SDL_max(SDL_floorf(cw), 2 * pad_x + 8 * s);
    }

    for (uint32_t i = 0; i < b->cell_count; ++i) {
        const TableCell *c = &doc->cells[b->cell_first + i];
        ViewCell *vc = &it->cells[i];
        vc->para = layout_para(v, c->text, c->text_len, c->span_first, c->span_count,
                               it->col_w[c->col] - 2 * pad_x, c->row == 0 ? &hs : &ts);
        it->row_h[c->row] = SDL_max(it->row_h[c->row], vc->para.h + 2 * pad_y);
    }
    float y = 0;
    float *row_y = SDL_calloc((size_t)rows, sizeof(float));
    for (int r = 0; r < rows; ++r) {
        if (it->row_h[r] == 0) it->row_h[r] = 2 * pad_y + v->body_px * s;
        row_y[r] = y;
        y += it->row_h[r];
    }
    for (uint32_t i = 0; i < b->cell_count; ++i) {
        const TableCell *c = &doc->cells[b->cell_first + i];
        ViewCell *vc = &it->cells[i];
        float x = 0;
        for (int k = 0; k < c->col && k < cols; ++k) x += it->col_w[k];
        float inner = it->col_w[c->col] - 2 * pad_x;
        int align = table_align(b, c->col);
        float dx = align == ALIGN_RIGHT ? inner - vc->para.w : align == ALIGN_CENTER ? (inner - vc->para.w) * 0.5f : 0;
        vc->x = x + pad_x + SDL_max(0.0f, SDL_floorf(dx));
        vc->y = row_y[c->row] + pad_y;
    }
    float tw = 0;
    for (int c = 0; c < cols; ++c) tw += it->col_w[c];
    it->w = tw;
    it->h = y;
    SDL_free(row_y);
    SDL_free(natural);
    SDL_free(minimum);
}

static float content_x0(const View *v, float *content_w)
{
    const float s = v->scale;
    float cw = SDL_min(MAX_WIDTH * s, v->width - 2 * MARGIN * s);
    if (cw < 100 * s) cw = SDL_max(v->width - 16 * s, 50.0f);
    *content_w = cw;
    return SDL_floorf((v->width - cw) * 0.5f);
}

static void anchor_para(View *v, const Para *p, float ox, float oy)
{
    for (int i = p->first; i < p->first + p->count; ++i) {
        v->frags[i].ax = ox + v->frags[i].x;
        v->frags[i].ay = oy + v->frags[i].y;
    }
}

static void layout_item(View *v, int idx)
{
    ViewItem *it = &v->items[idx];
    layout_item_index = idx;
    const Block *b = it->block;
    const Document *doc = v->doc;
    const float s = v->scale;
    float content_w;
    const float x0 = content_x0(v, &content_w);
    float y = v->next_y;

    float indent = b->list_depth * LIST_INDENT * s + b->quote_depth * QUOTE_INDENT * s +
                   b->details * DETAILS_INDENT * s;
    float x = x0 + indent;
    float w = content_w - indent;
    if (b->kind == BLOCK_CODE || b->kind == BLOCK_HTML) {
        x += CODE_PAD * s;
        w -= 2 * CODE_PAD * s;
    }
    if (idx > 0 && b->kind == BLOCK_HEADING) y += 10 * s;

    TextStyle ts = body_style(v, b);
    it->para.count = it->marker.count = it->lang.count = it->icon.count = 0;

    if (b->marker_len && b->task == TASK_NONE) {
        TextStyle ms = body_style(v, b);
        ms.color = v->theme.muted;
        if (b->kind != BLOCK_PARAGRAPH) { ms.face = FONT_REGULAR; ms.px = v->body_px * s; }
        it->marker = layout_para(v, b->marker, b->marker_len, 0, 0, 1e9f, &ms);
    }
    if (b->lang_len > 5 && b->alert_title) {
        /* "<icon>  Note" above the text. The Nerd Font Mono shrinks its
         * icons to one cell, so the icon is laid out bigger on its own. */
        TextStyle ls = {FONT_MEDIUM, v->body_px * s, v->theme.alert[b->alert], false, LINE_FACTOR, false, false};
        it->lang = layout_para(v, b->lang + 5, b->lang_len - 5, 0, 0, 1e9f, &ls);
        ls.face = FONT_REGULAR;
        ls.px = SDL_roundf(v->body_px * 1.5f * s);
        ls.line_factor = 1.0f;
        it->icon = layout_para(v, b->lang, 3, 0, 0, 1e9f, &ls);
    } else if (b->lang_len) {
        TextStyle ls = {FONT_MEDIUM, v->body_px * 0.75f * s, v->theme.block_label, false, 1.0f, true, false};
        it->lang = layout_para(v, b->lang, b->lang_len, 0, 0, 1e9f, &ls);
    }

    float text_x = x, text_w = w;
    if (b->task != TASK_NONE) {
        text_x += 22 * s;
        text_w -= 22 * s;
    }

    it->x = text_x;
    it->w = text_w;

    switch (b->kind) {
    case BLOCK_RULE:
        y += 8 * s;
        it->y = y;
        it->h = SDL_max(2 * s, 1.0f);
        y += it->h + 24 * s;
        break;
    case BLOCK_CODE:
    case BLOCK_HTML: {
        /* Mermaid blocks are drawn as diagrams when mdv knows the diagram
         * type; parsed here, the first time the block is laid out. */
        if (!it->mermaid_tried && b->kind == BLOCK_CODE && !b->autolink && b->lang_len &&
            mermaid_is_lang(doc->strings + b->lang, b->lang_len)) {
            it->mermaid_tried = true;
            it->mermaid = mermaid_diagram_create(doc->strings + b->text, b->text_len);
        }
        if (item_diagram(it) && !mermaid_diagram_layout(it->mermaid, s, &it->diagram_w, &it->diagram_h)) {
            mermaid_diagram_destroy(it->mermaid);
            it->mermaid = NULL;
        }
        if (item_diagram(it) && it->diagram_w > w && w > 0) {
            /* Too wide: smaller, down to 11 px text (whole pixel sizes, so
             * resizing the window opens few new font sizes); what still
             * does not fit scrolls sideways. */
            const float px = SDL_max(SDL_floorf(v->body_px * s * w / it->diagram_w), SDL_roundf(11 * s));
            const float fit = px / v->body_px;
            if (fit < s && !mermaid_diagram_layout(it->mermaid, fit, &it->diagram_w, &it->diagram_h)) {
                mermaid_diagram_destroy(it->mermaid);
                it->mermaid = NULL;
            }
        }
        if (!item_diagram(it)) it->para = layout_para(v, b->text, b->text_len, b->span_first, b->span_count, 1e9f, &ts);
        float label_h = it->lang.count ? it->lang.h + 4 * s : 0;
        it->box_y = y;
        it->y = y + CODE_PAD * s + label_h;
        it->h = item_diagram(it) ? it->diagram_h + 6 * s : it->para.h;
        it->box_h = it->h + 2 * CODE_PAD * s + label_h;
        it->hscroll = SDL_clamp(it->hscroll, 0.0f, SDL_max(0.0f, item_content_w(it) - it->w));
        y += it->box_h + 16 * s;
        break;
    }
    case BLOCK_TABLE:
        it->x = x;
        layout_table(v, it, w);
        it->box_y = y;
        it->y = y;
        it->box_h = it->h;
        y += it->h + 16 * s;
        break;
    case BLOCK_HEADING:
        it->para = layout_para(v, b->text, b->text_len, b->span_first, b->span_count, text_w, &ts);
        it->y = y;
        it->h = it->para.h;
        y += it->h + (b->level <= 2 ? 22 * s : 10 * s);
        break;
    default: {
        it->para = layout_para(v, b->text, b->text_len, b->span_first, b->span_count, text_w, &ts);
        if (b->alert_title) {
            it->box_y = y;
            if (it->lang.count) y += it->lang.h + (it->para.count ? 6 * s : 0);
        }
        it->y = y;
        it->h = SDL_max(it->para.h, it->marker.h);
        if (b->alert_title) it->box_h = it->y + it->h - it->box_y;
        bool tight = b->list_depth > 0 && idx + 1 < v->item_count &&
                     v->items[idx + 1].block->list_depth > 0;
        y += it->h + (tight ? 4 * s : 14 * s);
        break;
    }
    }
    (void)doc;
    /* Absolute positions for hit testing / selection. */
    anchor_para(v, &it->para, it->x - it->hscroll, it->y);
    anchor_para(v, &it->marker, it->x - it->marker.w - 8 * s, it->y);
    if (b->kind == BLOCK_TABLE) {
        for (uint32_t c = 0; c < b->cell_count; ++c) {
            anchor_para(v, &it->cells[c].para, it->x + it->cells[c].x, it->y + it->cells[c].y);
        }
    }
    if (alert_ends(v, idx)) y += 10 * s; /* apart from what follows */
    v->next_y = y;
    v->content_height = y + MARGIN * s;
}

static void destroy_texts(View *v)
{
    /* A layout from scratch follows: the document fonts it asks for are
     * the ones in use (see collect_fonts). */
    fonts_doc_begin();
    v->has_sel = false;
    v->hl_frags = -1;
    for (int i = 0; i < v->frag_count; ++i) {
        if (v->frags[i].text) TTF_DestroyText(v->frags[i].text);
    }
    v->frag_count = 0;
    math_collect(v, false);
}

static void free_items(View *v)
{
    destroy_texts(v);
    for (int i = 0; i < v->item_count; ++i) {
        SDL_free(v->items[i].cells);
        SDL_free(v->items[i].col_w);
        SDL_free(v->items[i].row_h);
        mermaid_diagram_destroy(v->items[i].mermaid);
    }
    SDL_free(v->items);
    v->items = NULL;
    v->item_count = 0;
    v->laid = 0;
}

float view_item_top(const ViewItem *it)
{
    return is_boxed(it->block) ? it->box_y : it->y;
}

/* Once the whole document is laid out, every frag holds a font asked for
 * since destroy_texts(): the sizes nothing asked for (the old zoom, a
 * heading that was deleted) are freed. */
static void collect_fonts(View *v)
{
    if (v->laid < v->item_count) return;
    /* Drawn, not laid out: the code block buttons' icon font. */
    fonts_doc_keep(FONT_MONO, SDL_roundf(18 * v->scale));
    if (fonts_doc_collect() && width_cache) {
        /* Keyed by font pointer: a new font may reuse a freed address. */
        SDL_memset(width_cache, 0, sizeof(WidthEntry) * width_cap);
        width_count = 0;
    }
}

void view_layout_until(View *v, int idx, float y_limit)
{
    while (v->laid < v->item_count && (v->laid <= idx || v->next_y < y_limit)) {
        layout_item(v, v->laid++);
    }
    collect_fonts(v);
}

/* Re-lays out from scratch, keeping the first visible block in place.
 * ratio is new scale / old scale (zoom, a move to another monitor): the
 * current positions are still in the old scale. */
void view_relayout_anchored(View *v, float ratio)
{
    int anchor = -1;
    float offset = 0;
    for (int i = 0; i < v->laid; ++i) {
        const ViewItem *it = &v->items[i];
        float bottom = is_boxed(it->block) ? it->box_y + it->box_h : it->y + it->h;
        if (bottom > v->scroll) {
            anchor = i;
            offset = (v->scroll - view_item_top(it)) * ratio;
            break;
        }
    }
    destroy_texts(v);
    v->laid = 0;
    v->next_y = MARGIN * v->scale;
    v->content_height = v->next_y;
    if (anchor >= 0) {
        view_layout_until(v, anchor, 0);
        v->scroll = view_item_top(&v->items[anchor]) + offset;
    } else {
        v->scroll = 0;
    }
    view_layout_until(v, -1, v->scroll + 2 * v->height);
    view_scroll_by(v, 0);
}

void view_init(View *v, TTF_TextEngine *engine, const Theme *theme)
{
    SDL_zerop(v);
    v->engine = engine;
    v->theme = *theme;
    v->scale = 1.0f;
    v->body_px = BODY_PX;
    v->hover_code = v->copied_item = -1;
}

void view_destroy(View *v)
{
    SDL_free(width_cache);
    width_cache = NULL;
    width_cap = width_count = 0;
    free_items(v);
    math_collect(v, true);
    SDL_free(v->math);
    v->math = NULL;
    v->math_cap = 0;
    SDL_free(v->frags);
    v->frags = NULL;
    SDL_free(v->hl);
    v->hl = NULL;
    v->hl_count = v->hl_cap = 0;
    document_free(v->doc);
    if (v->msg_title) TTF_DestroyText(v->msg_title);
    if (v->msg_body) TTF_DestroyText(v->msg_body);
    if (v->icon_copy) TTF_DestroyText(v->icon_copy);
    if (v->icon_check) TTF_DestroyText(v->icon_check);
    if (v->icon_diagram) TTF_DestroyText(v->icon_diagram);
    if (v->icon_code) TTF_DestroyText(v->icon_code);
    if (v->icon_graph) TTF_DestroyText(v->icon_graph);
    v->icon_copy = v->icon_check = v->icon_diagram = v->icon_code = v->icon_graph = NULL;
    v->doc = NULL;
}

void view_set_document(View *v, Document *doc, bool keep_scroll)
{
    float old_scroll = v->scroll;
    /* Live preview: keep code blocks scrolled sideways where they were
     * (matched by block index; clamped again by the layout). */
    int old_count = keep_scroll ? v->item_count : 0;
    float *old_h = old_count ? SDL_malloc(sizeof(float) * (size_t)old_count) : NULL;
    bool *old_code = old_count ? SDL_malloc(sizeof(bool) * (size_t)old_count) : NULL;
    if (!old_h || !old_code) old_count = 0;
    for (int i = 0; i < old_count; ++i) {
        old_h[i] = v->items[i].hscroll;
        old_code[i] = v->items[i].show_code;
    }
    free_items(v);
    document_free(v->doc);
    v->doc = doc;
    v->scroll = 0;
    v->next_y = MARGIN * v->scale;
    v->content_height = v->next_y;
    /* Live preview keeps the button on the same block while it is still
     * a code block; otherwise the next mouse move finds it again. */
    if (!keep_scroll || !doc || doc->error) v->hover_code = v->copied_item = -1;
    if (doc && !doc->error) {
        if (v->hover_code >= doc->block_count || (v->hover_code >= 0 && doc->blocks[v->hover_code].kind != BLOCK_CODE))
            v->hover_code = -1;
        if (v->copied_item >= doc->block_count || (v->copied_item >= 0 && doc->blocks[v->copied_item].kind != BLOCK_CODE))
            v->copied_item = -1;
    }
    if (v->hover_code < 0) v->hover_button = v->hover_diagram = v->hover_toggle = false;
    if (!doc || doc->error) { SDL_free(old_h); SDL_free(old_code); return; }

    v->items = SDL_calloc((size_t)(doc->block_count ? doc->block_count : 1), sizeof(ViewItem));
    v->item_count = doc->block_count;
    for (int i = 0; i < doc->block_count; ++i) {
        v->items[i].block = &doc->blocks[i];
        if (i < old_count) {
            v->items[i].hscroll = old_h[i];
            v->items[i].show_code = old_code[i];
        }
    }
    SDL_free(old_h);
    SDL_free(old_code);

    float target = keep_scroll ? old_scroll : 0;
    view_layout_until(v, -1, target + 2 * v->height);
    v->scroll = target;
    view_scroll_by(v, 0);
}

void view_layout(View *v, float width, float height, float scale)
{
    bool changed = width != v->width || scale != v->scale;
    float ratio = v->scale > 0 ? scale / v->scale : 1.0f;
    v->width = width;
    v->height = height;
    v->scale = scale;
    if (changed && v->doc && !v->doc->error) view_relayout_anchored(v, ratio);
    else if (v->doc) {
        view_layout_until(v, -1, v->scroll + 2 * v->height);
        view_scroll_by(v, 0);
    }
}

void view_relayout(View *v)
{
    if (v->doc && !v->doc->error) view_relayout_anchored(v, 1.0f);
}

bool view_layout_pending(const View *v)
{
    return v->doc && v->laid < v->item_count;
}

bool view_layout_more(View *v, Uint64 budget_ms)
{
    Uint64 start = SDL_GetTicks();
    while (v->laid < v->item_count) {
        layout_item(v, v->laid++);
        if (SDL_GetTicks() - start >= budget_ms) break;
    }
    collect_fonts(v);
    return v->laid < v->item_count;
}

float view_line_height(const View *v)
{
    return v->body_px * 1.5f * v->scale;
}

void view_scroll_to(View *v, float y)
{
    /* Make sure what is about to be shown is laid out. */
    view_layout_until(v, -1, y + 2 * v->height);
    float max_scroll = SDL_max(0.0f, v->content_height - v->height);
    v->scroll = SDL_clamp(y, 0.0f, max_scroll);
}

void view_scroll_by(View *v, float dy)
{
    view_scroll_to(v, v->scroll + dy);
}

bool view_hscroll_at(View *v, float x, float y, float dx)
{
    if (!v->doc) return false;
    const float dy = y + v->scroll, pad = CODE_PAD * v->scale;
    for (int i = 0; i < v->laid; ++i) {
        ViewItem *it = &v->items[i];
        if (it->block->kind != BLOCK_CODE && it->block->kind != BLOCK_HTML) continue;
        if (dy < it->box_y || dy >= it->box_y + it->box_h) continue;
        if (x < it->x - pad || x >= it->x + it->w + pad) return false;
        float max = SDL_max(0.0f, item_content_w(it) - it->w);
        if (max <= 0) return false;
        float h = SDL_clamp(SDL_roundf(it->hscroll + dx), 0.0f, max);
        float delta = h - it->hscroll;
        it->hscroll = h;
        for (int k = it->para.first; k < it->para.first + it->para.count; ++k) v->frags[k].ax -= delta;
        return true;
    }
    return false;
}

bool view_at_end(const View *v)
{
    return v->doc && v->laid == v->item_count && v->scroll > 0 &&
           v->scroll >= v->content_height - v->height - 1.0f;
}

void view_scroll_to_end(View *v)
{
    view_layout_until(v, v->item_count, 0);
    view_scroll_to(v, v->content_height);
}

/* Source lines a block spans (at least 1). */
static int block_lines(const Document *doc, const Block *b)
{
    int n = 0;
    if (doc->source && b->src_end <= doc->source_len) {
        for (uint32_t i = b->src_start; i < b->src_end; ++i) n += doc->source[i] == '\n';
        /* A trailing newline ends the last line rather than starting one. */
        if (b->src_end > b->src_start && doc->source[b->src_end - 1] == '\n') --n;
    }
    return n + 1;
}

static float item_height(const ViewItem *it)
{
    return is_boxed(it->block) ? it->box_h : it->h;
}

/* Lines map to blocks; inside a block the position is interpolated, so long
 * code blocks and paragraphs scroll smoothly both ways. */
void view_scroll_to_line(View *v, int line)
{
    if (!v->doc || v->item_count == 0) return;
    int best = 0;
    for (int i = 0; i < v->item_count; ++i) {
        if ((int)v->items[i].block->src_line <= line) best = i;
        else break;
    }
    view_layout_until(v, best, 0);
    const ViewItem *it = &v->items[best];
    int lines = block_lines(v->doc, it->block);
    int into = line - (int)it->block->src_line;
    float frac = into <= 0 ? 0 : into >= lines ? 1 : (float)into / (float)lines;
    view_scroll_to(v, view_item_top(it) + frac * item_height(it) - MARGIN * v->scale);
}

/* Scrolls so item `idx` (a heading, for #anchors and the outline) starts at
 * the top, with the usual margin above it. */
void view_scroll_to_item(View *v, int idx)
{
    if (!v->doc || idx < 0 || idx >= v->item_count) return;
    view_layout_until(v, idx, 0);
    view_scroll_to(v, view_item_top(&v->items[idx]) - MARGIN * v->scale);
}

int view_top_line(const View *v)
{
    if (!v->doc || v->laid == 0) return 1;
    float y = v->scroll + MARGIN * v->scale;
    const ViewItem *it = &v->items[0];
    for (int i = 0; i < v->laid; ++i) {
        if (view_item_top(&v->items[i]) <= y + 0.5f) it = &v->items[i];
        else break;
    }
    float h = item_height(it);
    int lines = block_lines(v->doc, it->block);
    float frac = h > 0 ? (y - view_item_top(it)) / h : 0;
    int into = frac <= 0 ? 0 : (int)(frac * (float)lines + 0.01f); /* round-trips view_scroll_to_line */
    if (into >= lines) into = lines; /* the gap after the block: next line */
    return (int)it->block->src_line + into;
}

