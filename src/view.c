#include "view.h"
#include "diagram.h"
#include "mermaid_render.h"
#include "text.h"
#include "emoji.h"
#include "fonts.h"
#include "texmath.h"

#define BODY_PX       16.0f /* default body text size (View.body_px) */
#define MAX_WIDTH     920.0f
#define MARGIN        32.0f
#define LIST_INDENT   26.0f
#define QUOTE_INDENT  18.0f
#define DETAILS_INDENT 18.0f /* content of <details>: under the summary text, past its ▼ */
#define CODE_PAD      14.0f
#define CELL_PAD_X    12.0f
#define CELL_PAD_Y    7.0f
/* Line height of body text, as a multiple of the font's line skip. Open Sans
 * and Source Serif 4 have a line skip of ~1.37 em, so 1.25 gives lines
 * ~1.7 em apart (as 1.45 did with Roboto's 1.17 em). */
#define LINE_FACTOR   1.25f
#define CODE_SPAN_PAD 3.0f   /* inline code background beyond the glyphs */
#define KBD_PAD 5.0f         /* <kbd> key cap beyond the glyphs */

static const float heading_scale[7] = {1.0f, 2.0f, 1.5f, 1.25f, 1.0f, 0.875f, 0.85f};

static void set_color(SDL_Renderer *r, SDL_Color c)
{
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

/* Blocks whose box_y / box_h hold their full extent: code, tables, and
 * the first paragraph of a GitHub alert (its title is above it->y). */
static bool is_boxed(const Block *b)
{
    return b->kind == BLOCK_CODE || b->kind == BLOCK_HTML || b->kind == BLOCK_TABLE || b->alert_title;
}

static void view_draw_selection(View *v, SDL_Renderer *r);
static void view_draw_highlights(View *v, SDL_Renderer *r);

/* The last block of a GitHub alert: the next one is not in it (another
 * alert starts, or none). The bar stops there and a gap follows. */
static bool alert_ends(const View *v, int idx)
{
    if (!v->items[idx].block->alert) return false;
    if (idx + 1 >= v->item_count) return true;
    const Block *n = v->items[idx + 1].block;
    return !n->alert || n->alert_title;
}

/* The diagram a code block draws now: NULL when it has none or its
 * toggle button chose the code. */
static struct MermaidDiagram *item_diagram(const ViewItem *it)
{
    return it->show_code ? NULL : it->mermaid;
}

/* Width of what a code block shows: its longest line, or its diagram. */
static float item_content_w(const ViewItem *it)
{
    return item_diagram(it) ? it->diagram_w : it->para.w;
}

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
        ts.px = v->body_px * v->scale * heading_scale[b->level <= 6 ? b->level : 6];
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

static float item_top(const ViewItem *it)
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

static void layout_until(View *v, int idx, float y_limit)
{
    while (v->laid < v->item_count && (v->laid <= idx || v->next_y < y_limit)) {
        layout_item(v, v->laid++);
    }
    collect_fonts(v);
}

/* Re-lays out from scratch, keeping the first visible block in place.
 * ratio is new scale / old scale (zoom, a move to another monitor): the
 * current positions are still in the old scale. */
static void relayout_anchored(View *v, float ratio)
{
    int anchor = -1;
    float offset = 0;
    for (int i = 0; i < v->laid; ++i) {
        const ViewItem *it = &v->items[i];
        float bottom = is_boxed(it->block) ? it->box_y + it->box_h : it->y + it->h;
        if (bottom > v->scroll) {
            anchor = i;
            offset = (v->scroll - item_top(it)) * ratio;
            break;
        }
    }
    destroy_texts(v);
    v->laid = 0;
    v->next_y = MARGIN * v->scale;
    v->content_height = v->next_y;
    if (anchor >= 0) {
        layout_until(v, anchor, 0);
        v->scroll = item_top(&v->items[anchor]) + offset;
    } else {
        v->scroll = 0;
    }
    layout_until(v, -1, v->scroll + 2 * v->height);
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
    layout_until(v, -1, target + 2 * v->height);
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
    if (changed && v->doc && !v->doc->error) relayout_anchored(v, ratio);
    else if (v->doc) {
        layout_until(v, -1, v->scroll + 2 * v->height);
        view_scroll_by(v, 0);
    }
}

void view_relayout(View *v)
{
    if (v->doc && !v->doc->error) relayout_anchored(v, 1.0f);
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
    layout_until(v, -1, y + 2 * v->height);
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
    layout_until(v, v->item_count, 0);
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
    layout_until(v, best, 0);
    const ViewItem *it = &v->items[best];
    int lines = block_lines(v->doc, it->block);
    int into = line - (int)it->block->src_line;
    float frac = into <= 0 ? 0 : into >= lines ? 1 : (float)into / (float)lines;
    view_scroll_to(v, item_top(it) + frac * item_height(it) - MARGIN * v->scale);
}

/* Scrolls so item `idx` (a heading, for #anchors and the outline) starts at
 * the top, with the usual margin above it. */
void view_scroll_to_item(View *v, int idx)
{
    if (!v->doc || idx < 0 || idx >= v->item_count) return;
    layout_until(v, idx, 0);
    view_scroll_to(v, item_top(&v->items[idx]) - MARGIN * v->scale);
}

int view_top_line(const View *v)
{
    if (!v->doc || v->laid == 0) return 1;
    float y = v->scroll + MARGIN * v->scale;
    const ViewItem *it = &v->items[0];
    for (int i = 0; i < v->laid; ++i) {
        if (item_top(&v->items[i]) <= y + 0.5f) it = &v->items[i];
        else break;
    }
    float h = item_height(it);
    int lines = block_lines(v->doc, it->block);
    float frac = h > 0 ? (y - item_top(it)) / h : 0;
    int into = frac <= 0 ? 0 : (int)(frac * (float)lines + 0.01f); /* round-trips view_scroll_to_line */
    if (into >= lines) into = lines; /* the gap after the block: next line */
    return (int)it->block->src_line + into;
}

/* -------------------------------------------------------------- draw -- */

static void draw_para(View *v, SDL_Renderer *r, const Para *p, float ox, float oy)
{
    const float s = v->scale;
    for (int i = p->first; i < p->first + p->count; ++i) {
        Frag *f = &v->frags[i];
        float x = ox + f->x, y = oy + f->y;
        if (f->img && f->img->state == IMAGE_READY) {
            SDL_FRect dst = {x, y, f->w, f->h};
            SDL_RenderTexture(r, f->img->texture, NULL, &dst);
            continue;
        }
        if (f->math) {
            float asc = 0;
            math_box_size(f->math, NULL, &asc, NULL);
            math_draw(f->math, v->engine, r, SDL_roundf(x), SDL_roundf(y + asc), f->color);
            continue;
        }
        if (f->style & ST_KBD) {
            /* A key cap: rounded-looking box with a heavier bottom edge. */
            /* KBD_PAD is kept free beside the glyphs; the cap fills all
             * but 2 px of it, so neighbours (Ctrl+S) never touch it. */
            const float pad = SDL_roundf((KBD_PAD - 2.0f) * s), b = SDL_max(1.0f, SDL_floorf(s));
            SDL_FRect box = {SDL_roundf(x + f->pad_l - pad), SDL_roundf(y), SDL_roundf(f->w - f->pad_l - f->pad_r + 2 * pad),
                             SDL_roundf(f->h)};
            set_color(r, v->theme.code_bg);
            SDL_RenderFillRect(r, &box);
            set_color(r, v->theme.rule);
            SDL_FRect edge[4] = {{box.x + b, box.y, box.w - 2 * b, b},
                                 {box.x + b, box.y + box.h - 2 * b, box.w - 2 * b, 2 * b},
                                 {box.x, box.y + b, b, box.h - 2 * b},
                                 {box.x + box.w - b, box.y + b, b, box.h - 2 * b}};
            SDL_RenderFillRects(r, edge, 4);
        }
        if (f->style & ST_CODE) {
            /* Only the ends of a span carry padding; a piece continued from
             * or onto another line still gets the same margin around its
             * text, so wrapped spans look like the unwrapped ones. */
            const float pad = SDL_roundf(CODE_SPAN_PAD * s);
            SDL_FRect bg = {SDL_roundf(x + f->pad_l - pad), SDL_roundf(y),
                            SDL_roundf(f->w - f->pad_l - f->pad_r + 2 * pad), SDL_roundf(f->h)};
            set_color(r, v->theme.code_span_bg);
            SDL_RenderFillRect(r, &bg);
        }
        if (!f->text) {
            f->text = TTF_CreateText(v->engine, f->font, v->doc->strings + f->str, f->len);
            if (f->text) TTF_SetTextColor(f->text, f->color.r, f->color.g, f->color.b, f->color.a);
        }
        /* Whole pixels only: the glyph atlas is sampled with nearest
         * filtering and packed without gaps, so at fractional positions
         * (display scales like 125% / 150%, table cells) the GPU can pick
         * texels of the neighbouring glyph (stray marks above letters) or
         * drop a row (the dot of an i). */
        if (f->text) mdv_text_draw(f->text, SDL_roundf(x + f->pad_l), SDL_roundf(y));
        if (f->style & ST_STRIKE) {
            float asc = (float)TTF_GetFontAscent(f->font);
            SDL_FRect line = {x, y + asc * 0.68f, f->w, SDL_max(1.0f, SDL_floorf(s))};
            set_color(r, f->color);
            SDL_RenderFillRect(r, &line);
        }
        if (f->style & ST_LINK) {
            float asc = (float)TTF_GetFontAscent(f->font);
            SDL_FRect line = {x, y + asc + 2 * s, f->w, SDL_max(1.0f, SDL_floorf(s))};
            SDL_Color c = f->color;
            c.a = 0x60;
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            set_color(r, c);
            SDL_RenderFillRect(r, &line);
        }
    }
}

static void draw_checkbox(SDL_Renderer *r, const Theme *th, float x, float y, float size,
                          bool checked, float s)
{
    SDL_FRect box = {x, y, size, size};
    if (checked) {
        set_color(r, th->accent);
        SDL_RenderFillRect(r, &box);
        set_color(r, th->bg);
        for (float t = 0; t < 1.5f * s; t += 0.5f) {
            SDL_RenderLine(r, x + size * 0.22f, y + size * 0.52f + t, x + size * 0.42f, y + size * 0.72f + t);
            SDL_RenderLine(r, x + size * 0.42f, y + size * 0.72f + t, x + size * 0.78f, y + size * 0.30f + t);
        }
    } else {
        set_color(r, th->muted);
        SDL_RenderRect(r, &box);
    }
}

static void draw_table(View *v, SDL_Renderer *r, ViewItem *it, float dy)
{
    const Block *b = it->block;
    const Theme *th = &v->theme;
    const float s = v->scale;
    float x0 = it->x, y0 = it->y + dy;
    float line = SDL_max(1.0f, SDL_floorf(s));

    /* Row backgrounds. */
    float y = y0;
    for (int row = 0; row < b->rows; ++row) {
        if (row == 0 || row % 2 == 0) {
            SDL_FRect bg = {x0, y, it->w, it->row_h[row]};
            set_color(r, th->code_bg);
            if (row != 0 || true) SDL_RenderFillRect(r, &bg);
        }
        y += it->row_h[row];
    }
    /* Grid lines. */
    set_color(r, th->rule);
    y = y0;
    for (int row = 0; row <= b->rows; ++row) {
        SDL_FRect l = {x0, y, it->w, line};
        SDL_RenderFillRect(r, &l);
        if (row < b->rows) y += it->row_h[row];
    }
    float x = x0;
    for (int c = 0; c <= b->cols; ++c) {
        SDL_FRect l = {x, y0, line, it->h};
        SDL_RenderFillRect(r, &l);
        if (c < b->cols) x += it->col_w[c];
    }
    for (uint32_t i = 0; i < b->cell_count; ++i) {
        ViewCell *vc = &it->cells[i];
        draw_para(v, r, &vc->para, x0 + vc->x, y0 + vc->y);
    }
}

/* The copy button in the top-right corner of a code block, in document
 * coordinates. */
static SDL_FRect copy_button_rect(const View *v, const ViewItem *it)
{
    const float s = v->scale;
    const float size = SDL_roundf(28 * s), margin = SDL_roundf(6 * s);
    const float right = it->x + it->w + CODE_PAD * s;
    return (SDL_FRect){SDL_roundf(right - margin - size), SDL_roundf(it->box_y + margin), size, size};
}

/* The "open diagram" button, left of the copy button. */
static SDL_FRect diagram_button_rect(const View *v, const ViewItem *it)
{
    SDL_FRect r = copy_button_rect(v, it);
    r.x -= r.w + SDL_roundf(4 * v->scale);
    return r;
}

/* The diagram / code toggle, left of the "open diagram" button. */
static SDL_FRect toggle_button_rect(const View *v, const ViewItem *it)
{
    SDL_FRect r = diagram_button_rect(v, it);
    r.x -= r.w + SDL_roundf(4 * v->scale);
    return r;
}

/* Only blocks mdv can draw have it (mermaid parsed and laid out once). */
static bool item_has_toggle(const ViewItem *it)
{
    return it->mermaid != NULL;
}

static const char *item_diagram_site(const View *v, const ViewItem *it)
{
    const Block *b = it->block;
    if (b->kind != BLOCK_CODE || !b->lang_len || b->autolink) return NULL;
    return diagram_site(v->doc->strings + b->lang, b->lang_len);
}

int view_hovered_button_rect(const View *v, SDL_FRect *out)
{
    if (v->hover_code < 0 || v->hover_code >= v->laid) return 0;
    if (v->hover_button) *out = copy_button_rect(v, &v->items[v->hover_code]);
    else if (v->hover_diagram) *out = diagram_button_rect(v, &v->items[v->hover_code]);
    else if (v->hover_toggle) *out = toggle_button_rect(v, &v->items[v->hover_code]);
    else return 0;
    out->y -= v->scroll;
    return v->hover_button ? 1 : v->hover_diagram ? 2 : 3;
}

static void draw_diagram_button(View *v, SDL_Renderer *r, const ViewItem *it, float dy, int idx)
{
    const Theme *th = &v->theme;
    SDL_FRect bt = diagram_button_rect(v, it);
    bt.y += dy;
    const bool hot = v->hover_diagram && idx == v->hover_code;
    set_color(r, hot ? th->block_button_hover : th->block_button);
    SDL_RenderFillRect(r, &bt);
    /* Nerd Font codicon link-external (U+EB14). */
    TTF_Font *font = fonts_doc(FONT_MONO, SDL_roundf(18 * v->scale));
    if (!font) return;
    if (!v->icon_diagram) v->icon_diagram = TTF_CreateText(v->engine, font, "\xEE\xAC\x94", 0);
    else if (TTF_GetTextFont(v->icon_diagram) != font) TTF_SetTextFont(v->icon_diagram, font);
    if (!v->icon_diagram) return;
    SDL_Color c = hot ? th->block_text : th->block_label;
    TTF_SetTextColor(v->icon_diagram, c.r, c.g, c.b, 0xFF);
    int tw = 0, tht = 0;
    TTF_GetTextSize(v->icon_diagram, &tw, &tht);
    mdv_text_draw(v->icon_diagram, SDL_roundf(bt.x + (bt.w - (float)tw) * 0.5f),
                 SDL_roundf(bt.y + (bt.h - (float)tht) * 0.5f));
}

/* Shows what a click switches to: the code (codicon code, U+EAC4) under
 * a diagram, the diagram (codicon type-hierarchy, U+EBB9) under code. */
static void draw_toggle_button(View *v, SDL_Renderer *r, const ViewItem *it, float dy, int idx)
{
    const Theme *th = &v->theme;
    SDL_FRect bt = toggle_button_rect(v, it);
    bt.y += dy;
    const bool hot = v->hover_toggle && idx == v->hover_code;
    set_color(r, hot ? th->block_button_hover : th->block_button);
    SDL_RenderFillRect(r, &bt);
    TTF_Font *font = fonts_doc(FONT_MONO, SDL_roundf(18 * v->scale));
    if (!font) return;
    TTF_Text **icon = it->show_code ? &v->icon_graph : &v->icon_code;
    if (!*icon) *icon = TTF_CreateText(v->engine, font, it->show_code ? "\xEE\xAE\xB9" : "\xEE\xAB\x84", 0);
    else if (TTF_GetTextFont(*icon) != font) TTF_SetTextFont(*icon, font);
    if (!*icon) return;
    SDL_Color c = hot ? th->block_text : th->block_label;
    TTF_SetTextColor(*icon, c.r, c.g, c.b, 0xFF);
    int tw = 0, tht = 0;
    TTF_GetTextSize(*icon, &tw, &tht);
    mdv_text_draw(*icon, SDL_roundf(bt.x + (bt.w - (float)tw) * 0.5f), SDL_roundf(bt.y + (bt.h - (float)tht) * 0.5f));
}

static void draw_copy_button(View *v, SDL_Renderer *r, const ViewItem *it, int idx, float dy)
{
    const Theme *th = &v->theme;
    SDL_FRect bt = copy_button_rect(v, it);
    bt.y += dy;
    const bool done = idx == v->copied_item;
    const bool hot = idx == v->hover_code && v->hover_button;
    set_color(r, hot ? th->block_button_hover : th->block_button);
    SDL_RenderFillRect(r, &bt);

    /* Nerd Font codicons: copy (U+EBCC) and check (U+EAB2). */
    TTF_Font *font = fonts_doc(FONT_MONO, SDL_roundf(18 * v->scale));
    if (!font) return;
    TTF_Text **slot = done ? &v->icon_check : &v->icon_copy;
    if (!*slot) *slot = TTF_CreateText(v->engine, font, done ? "\xEE\xAA\xB2" : "\xEE\xAF\x8C", 0);
    else if (TTF_GetTextFont(*slot) != font) TTF_SetTextFont(*slot, font);
    if (!*slot) return;
    SDL_Color c = done ? th->block_ok : hot ? th->block_text : th->block_label;
    TTF_SetTextColor(*slot, c.r, c.g, c.b, 0xFF);
    int tw = 0, tht = 0;
    TTF_GetTextSize(*slot, &tw, &tht);
    mdv_text_draw(*slot, SDL_roundf(bt.x + (bt.w - (float)tw) * 0.5f),
                         SDL_roundf(bt.y + (bt.h - (float)tht) * 0.5f));
}

static void view_reload_fonts(View *v);

bool view_set_serif(View *v, bool serif)
{
    if (serif == v->serif) return false;
    v->serif = serif;
    if (serif) fonts_prefetch_serif();
    view_reload_fonts(v);
    return true;
}

bool view_set_body_px(View *v, float px)
{
    px = SDL_clamp(SDL_roundf(px), VIEW_BODY_PX_MIN, VIEW_BODY_PX_MAX);
    if (px == v->body_px) return false;
    v->body_px = px;
    view_reload_fonts(v);
    return true;
}

static void view_reload_fonts(View *v)
{
    /* Fonts are baked into the laid-out texts: lay the document out again.
     * Serif text is taller and wider, so keep the source line at the top
     * rather than the pixel offset. */
    const int line = v->doc && !v->doc->error && v->scroll > 0 ? view_top_line(v) : 0;
    Document *doc = v->doc;
    v->doc = NULL;
    view_set_document(v, doc, true);
    if (line > 0) view_scroll_to_line(v, line);
}

/* ------------------------------------------------------- scroll bar -- */

#define SB_HOT_W 14.0f   /* the strip on the right edge that reacts */
#define SB_THIN 3.0f     /* thumb width at rest */
#define SB_WIDE 8.0f     /* ... and with the mouse on it */
#define SB_MARGIN 2.0f
#define SB_MIN_THUMB 32.0f

/* The whole document's height. While the rest is still being laid out in
 * the background, extrapolated from the part that is. */
static float total_height(const View *v)
{
    if (v->laid <= 0) return 0;
    if (v->laid >= v->item_count) return v->content_height;
    return v->content_height * (float)v->item_count / (float)v->laid;
}

static bool scrollbar_shown(const View *v)
{
    return !v->exporting && v->doc && !v->doc->error && v->doc->block_count > 0 &&
           total_height(v) > v->height + 1.0f;
}

/* Track and thumb, viewport pixels, at the given thumb width. */
static void scrollbar_rects(const View *v, float w, SDL_FRect *track, SDL_FRect *thumb)
{
    const float s = v->scale, m = SDL_roundf(SB_MARGIN * s);
    const float total = total_height(v);
    *track = (SDL_FRect){v->width - w - m, m, w, v->height - 2 * m};
    float th = SDL_max(SDL_roundf(SB_MIN_THUMB * s), track->h * v->height / total);
    th = SDL_min(th, track->h);
    const float range = SDL_max(1.0f, total - v->height);
    const float t = SDL_clamp(v->scroll / range, 0.0f, 1.0f);
    *thumb = (SDL_FRect){track->x, track->y + SDL_roundf((track->h - th) * t), w, SDL_roundf(th)};
}

static bool view_scrollbar_at(View *v, float x, float y)
{
    return scrollbar_shown(v) && y >= 0 && y < v->height && x >= v->width - SB_HOT_W * v->scale &&
           x < v->width;
}

bool view_scrollbar_press(View *v, float x, float y)
{
    if (!view_scrollbar_at(v, x, y)) return false;
    SDL_FRect track, thumb;
    scrollbar_rects(v, SB_WIDE * v->scale, &track, &thumb);
    if (y >= thumb.y && y < thumb.y + thumb.h) {
        v->scrollbar_drag = true;
        v->scrollbar_grab = y - thumb.y;
    } else {
        /* A page towards the mouse, like the Windows scroll bars. */
        const float page = SDL_max(v->height - 3 * view_line_height(v), v->height * 0.5f);
        view_scroll_by(v, y < thumb.y ? -page : page);
    }
    return true;
}

void view_scrollbar_drag(View *v, float y)
{
    if (!v->scrollbar_drag) return;
    SDL_FRect track, thumb;
    scrollbar_rects(v, SB_WIDE * v->scale, &track, &thumb);
    const float room = track.h - thumb.h;
    if (room <= 0) return;
    const float t = SDL_clamp((y - v->scrollbar_grab - track.y) / room, 0.0f, 1.0f);
    view_scroll_to(v, t * (total_height(v) - v->height));
}

void view_scrollbar_release(View *v)
{
    v->scrollbar_drag = false;
}

/* A rectangle with fully rounded ends (a pill), vertical. */
static void fill_pill(SDL_Renderer *r, const SDL_FRect *rc, SDL_Color c)
{
    enum { SEG = 8 };
    const float rad = rc->w * 0.5f;
    const SDL_FColor fc = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    SDL_Vertex vx[4 + 2 * (SEG + 2)];
    int idx[6 + 2 * 3 * SEG], nv = 0, ni = 0;
    const float x0 = rc->x, x1 = rc->x + rc->w, y0 = rc->y + rad, y1 = rc->y + rc->h - rad;
    const float quad[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    for (int i = 0; i < 4; ++i) vx[nv++] = (SDL_Vertex){{quad[i][0], quad[i][1]}, fc, {0, 0}};
    const int q[6] = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 6; ++i) idx[ni++] = q[i];
    for (int end = 0; end < 2; ++end) {
        const float cy = end ? y1 : y0, cx = x0 + rad;
        const int centre = nv;
        vx[nv++] = (SDL_Vertex){{cx, cy}, fc, {0, 0}};
        for (int k = 0; k <= SEG; ++k) {
            const float a = SDL_PI_F * (float)k / SEG + (end ? 0.0f : SDL_PI_F);
            vx[nv++] = (SDL_Vertex){{cx + rad * SDL_cosf(a), cy + rad * SDL_sinf(a)}, fc, {0, 0}};
        }
        for (int k = 0; k < SEG; ++k) {
            idx[ni++] = centre;
            idx[ni++] = centre + 1 + k;
            idx[ni++] = centre + 2 + k;
        }
    }
    SDL_RenderGeometry(r, NULL, vx, nv, idx, ni);
}

static void draw_scrollbar(View *v, SDL_Renderer *r)
{
    if (!scrollbar_shown(v)) return;
    const Theme *th = &v->theme;
    const bool wide = v->hover_scrollbar || v->scrollbar_drag;
    SDL_FRect track, thumb;
    scrollbar_rects(v, SDL_roundf((wide ? SB_WIDE : SB_THIN) * v->scale), &track, &thumb);
    if (wide) {
        SDL_Color bg = th->text;
        bg.a = 0x0F;
        fill_pill(r, &track, bg);
    }
    SDL_Color c = th->muted;
    c.a = v->scrollbar_drag ? 0xE6 : wide ? 0xB3 : 0x80;
    fill_pill(r, &thumb, c);
}

void view_draw(View *v, SDL_Renderer *r)
{
    const Theme *th = &v->theme;
    const float s = v->scale;
    const float top = v->scroll;
    const float bottom = v->scroll + v->height;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    for (int i = 0; i < v->laid; ++i) {
        ViewItem *it = &v->items[i];
        const Block *b = it->block;
        float y0 = item_top(it);
        float y1 = is_boxed(b) ? it->box_y + it->box_h : it->y + it->h;
        if (y1 < top) continue;
        if (y0 > bottom) break;
        float dy = -v->scroll;

        for (int q = 0; q < b->quote_depth; ++q) {
            /* An alert is never inside a list: lists in it are inside its bar. */
            const bool alert = q == 0 && b->alert;
            float qx = SDL_floorf((v->width - SDL_min(MAX_WIDTH * s, v->width - 2 * MARGIN * s)) * 0.5f)
                       + (alert ? 0.0f : (float)b->list_depth * LIST_INDENT * s) + (float)q * QUOTE_INDENT * s
                       + (float)b->details * DETAILS_INDENT * s;
            const float tail = alert && alert_ends(v, i) ? 0.0f : 10 * s;
            SDL_FRect bar = {qx, y0 + dy - 4 * s, 4 * s, (y1 - y0) + 8 * s + tail};
            set_color(r, alert ? th->alert[b->alert] : th->quote_bar);
            SDL_RenderFillRect(r, &bar);
        }

        switch (b->kind) {
        case BLOCK_RULE: {
            SDL_FRect l = {it->x, it->y + dy, it->w, it->h};
            set_color(r, th->rule);
            SDL_RenderFillRect(r, &l);
            break;
        }
        case BLOCK_CODE:
        case BLOCK_HTML: {
            float pad = CODE_PAD * s;
            SDL_FRect box = {it->x - pad, it->box_y + dy, it->w + 2 * pad, it->box_h};
            set_color(r, th->block_bg);
            SDL_RenderFillRect(r, &box);
            if (it->lang.count) draw_para(v, r, &it->lang, it->x, it->box_y + dy + pad * 0.6f);
            /* Long lines are clipped to the box (no wrapping in code). */
            SDL_Rect clip = {(int)box.x, (int)box.y, (int)box.w, (int)box.h};
            SDL_SetRenderClipRect(r, &clip);
            if (item_diagram(it)) {
                /* Centred; wider ones scroll sideways like long code lines. */
                const float dx = SDL_max(0.0f, SDL_floorf((it->w - it->diagram_w) * 0.5f));
                mermaid_diagram_draw(it->mermaid, r, v->engine, th, it->x + dx - it->hscroll, it->y + dy);
            } else {
                draw_para(v, r, &it->para, it->x - it->hscroll, it->y + dy);
            }
            SDL_SetRenderClipRect(r, NULL);
            /* Lines wider than the box scroll sideways (Shift+wheel or a
             * horizontal wheel / touchpad); a thin bar shows where. */
            if (item_content_w(it) > it->w) {
                float track = box.w - 2 * pad;
                float thumb = SDL_max(track * it->w / item_content_w(it), 24 * s);
                float pos = (track - thumb) * it->hscroll / (item_content_w(it) - it->w);
                float bh = SDL_max(1.0f, SDL_roundf(3 * s));
                SDL_FRect bar = {SDL_roundf(box.x + pad + pos), SDL_roundf(box.y + box.h - bh - 4 * s),
                                 SDL_roundf(thumb), bh};
                SDL_Color c = th->muted;
                c.a = 0x70;
                set_color(r, c);
                SDL_RenderFillRect(r, &bar);
            }
            if (b->kind == BLOCK_CODE && (i == v->hover_code || i == v->copied_item)) {
                draw_copy_button(v, r, it, i, dy);
            }
            /* Like the copy button, only while the mouse is on the block. */
            if (!v->exporting && i == v->hover_code) {
                if (item_diagram_site(v, it)) draw_diagram_button(v, r, it, dy, i);
                if (item_has_toggle(it)) draw_toggle_button(v, r, it, dy, i);
            }
            continue;
        }
        case BLOCK_TABLE:
            draw_table(v, r, it, dy);
            continue;
        case BLOCK_HEADING:
            if (b->level <= 2) {
                SDL_FRect l = {it->x, it->y + it->h + dy + 8 * s, it->w, SDL_max(1.0f, s)};
                set_color(r, th->rule);
                SDL_RenderFillRect(r, &l);
            }
            break;
        default:
            break;
        }

        if (it->marker.count) {
            draw_para(v, r, &it->marker, it->x - it->marker.w - 8 * s, it->y + dy);
        }
        if (b->alert_title && it->lang.count) {
            const float gap = it->icon.count ? it->icon.w + 6 * s : 0;
            draw_para(v, r, &it->icon, it->x, it->box_y + dy + SDL_floorf((it->lang.h - it->icon.h) * 0.5f));
            draw_para(v, r, &it->lang, it->x + gap, it->box_y + dy);
        }
        if (b->task != TASK_NONE) {
            float size = SDL_roundf(14 * s * v->body_px / BODY_PX);
            float line_h = v->body_px * s * 1.45f;
            draw_checkbox(r, th, it->x - 22 * s, it->y + dy + (line_h - size) * 0.5f, size,
                          b->task == TASK_CHECKED, s);
        }
        draw_para(v, r, &it->para, it->x, it->y + dy);
    }
    view_draw_highlights(v, r);
    view_draw_selection(v, r);
    draw_scrollbar(v, r);
}

/* F12: the whole document as one image, at the viewer's width and scale.
 * Drawn in strips through a target texture so long documents fit the
 * renderer's texture size limit; the strips are copied into one surface. */
void view_layout_all(View *v)
{
    if (v->doc && !v->doc->error) layout_until(v, v->item_count, 0);
}

float view_natural_width(float scale)
{
    return (MAX_WIDTH + 2 * MARGIN) * scale;
}

SDL_Surface *view_render_surface(View *v, SDL_Renderer *r, const char **error)
{
    *error = NULL;
    if (!v->doc || v->doc->error || v->doc->block_count == 0) { *error = "Nothing to render"; return NULL; }
    layout_until(v, v->item_count, 0);
    const int w = (int)SDL_ceilf(v->width);
    int h = (int)SDL_ceilf(v->content_height);
    if (w <= 0 || h <= 0) { *error = "Nothing to render"; return NULL; }
    const int max_h = 100000; /* ~400 MB at 1000 px wide: plenty, still sane */
    if (h > max_h) h = max_h;

    int tile = (int)SDL_GetNumberProperty(SDL_GetRendererProperties(r),
                                          SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 4096);
    if (tile <= 0 || tile > 4096) tile = 4096;
    if (w > tile) { *error = "The window is too wide to render"; return NULL; }
    tile = SDL_min(tile, h);

    SDL_Surface *out = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32);
    SDL_Texture *tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, tile);
    if (!out || !tex) {
        SDL_DestroySurface(out);
        SDL_DestroyTexture(tex);
        *error = "Not enough memory for the image";
        return NULL;
    }

    SDL_Texture *old_target = SDL_GetRenderTarget(r);
    SDL_Rect old_vp;
    SDL_GetRenderViewport(r, &old_vp);
    const float old_scroll = v->scroll, old_height = v->height;
    const bool old_sel = v->has_sel;
    const int old_hover = v->hover_code, old_copied = v->copied_item;
    v->has_sel = false; /* no selection highlight in the picture */
    v->hover_code = v->copied_item = -1; /* nor copy buttons */
    v->exporting = true;      /* nor the scroll bar */

    SDL_SetRenderTarget(r, tex);
    SDL_SetRenderViewport(r, NULL);
    /* Subpixel text is tuned to the screen's pixels; a picture gets
     * grayscale anti-aliasing, which looks right anywhere. */
    mdv_text_force_grayscale(v->engine, true);
    for (int y = 0; y < h && !*error; y += tile) {
        const int th = SDL_min(tile, h - y);
        set_color(r, v->theme.bg);
        SDL_RenderClear(r);
        v->scroll = (float)y;
        v->height = (float)th;
        view_draw(v, r);
        SDL_Rect strip = {0, 0, w, th};
        SDL_Surface *px = SDL_RenderReadPixels(r, &strip);
        SDL_Rect dst = {0, y, w, th};
        if (!px || !SDL_BlitSurface(px, NULL, out, &dst)) *error = SDL_GetError();
        SDL_DestroySurface(px);
    }
    mdv_text_force_grayscale(v->engine, false);
    SDL_SetRenderTarget(r, old_target);
    SDL_SetRenderViewport(r, &old_vp);
    v->scroll = old_scroll;
    v->height = old_height;
    v->has_sel = old_sel;
    v->hover_code = old_hover;
    v->copied_item = old_copied;
    v->exporting = false;
    SDL_DestroyTexture(tex);
    if (*error) {
        SDL_DestroySurface(out);
        return NULL;
    }
    return out;
}

/* The laid-out code block at viewport position (x, y), -1 if none. */
static int code_block_at(View *v, float x, float y)
{
    if (!v->doc || v->doc->error || x < 0) return -1;
    const float dy = y + v->scroll, pad = CODE_PAD * v->scale;
    for (int i = 0; i < v->laid; ++i) {
        const ViewItem *it = &v->items[i];
        if (dy < item_top(it)) break;
        if (it->block->kind != BLOCK_CODE) continue;
        if (dy < it->box_y || dy >= it->box_y + it->box_h) continue;
        if (x < it->x - pad || x >= it->x + it->w + pad) return -1;
        return i;
    }
    return -1;
}

int view_copy_button_at(View *v, float x, float y)
{
    int i = code_block_at(v, x, y);
    if (i < 0) return -1;
    SDL_FRect bt = copy_button_rect(v, &v->items[i]);
    const float dy = y + v->scroll;
    return x >= bt.x && x < bt.x + bt.w && dy >= bt.y && dy < bt.y + bt.h ? i : -1;
}

int view_diagram_button_at(View *v, float x, float y)
{
    int i = code_block_at(v, x, y);
    if (i < 0 || !item_diagram_site(v, &v->items[i])) return -1;
    SDL_FRect bt = diagram_button_rect(v, &v->items[i]);
    const float dy = y + v->scroll;
    return x >= bt.x && x < bt.x + bt.w && dy >= bt.y && dy < bt.y + bt.h ? i : -1;
}

int view_toggle_button_at(View *v, float x, float y)
{
    int i = code_block_at(v, x, y);
    if (i < 0 || !item_has_toggle(&v->items[i])) return -1;
    SDL_FRect bt = toggle_button_rect(v, &v->items[i]);
    const float dy = y + v->scroll;
    return x >= bt.x && x < bt.x + bt.w && dy >= bt.y && dy < bt.y + bt.h ? i : -1;
}

static bool view_has_toggle(const View *v, int item)
{
    return v->doc && item >= 0 && item < v->laid && item_has_toggle(&v->items[item]);
}

bool view_shows_code(const View *v, int item)
{
    return view_has_toggle(v, item) && v->items[item].show_code;
}

void view_toggle_code(View *v, int item)
{
    if (!view_has_toggle(v, item)) return;
    ViewItem *it = &v->items[item];
    it->show_code = !it->show_code;
    it->hscroll = 0;
    if (v->has_sel) view_select_clear(v);
    relayout_anchored(v, 1.0f);
}

const char *view_diagram_site(View *v, int item)
{
    if (!v->doc || item < 0 || item >= v->laid) return NULL;
    return item_diagram_site(v, &v->items[item]);
}

char *view_diagram_url(View *v, int item)
{
    if (!view_diagram_site(v, item)) return NULL;
    const Block *b = v->items[item].block;
    return diagram_url(v->doc->strings + b->lang, b->lang_len, v->doc->strings + b->text, b->text_len);
}

bool view_hover(View *v, float x, float y)
{
    const bool inside = x >= 0;
    const bool bar = inside && view_scrollbar_at(v, x, y);
    int i = bar ? -1 : code_block_at(v, x, y);
    bool button = i >= 0 && view_copy_button_at(v, x, y) == i;
    bool diagram = i >= 0 && !button && view_diagram_button_at(v, x, y) == i;
    bool toggle = i >= 0 && !button && !diagram && view_toggle_button_at(v, x, y) == i;
    bool changed = i != v->hover_code || button != v->hover_button || diagram != v->hover_diagram ||
                   toggle != v->hover_toggle ||
                   inside != v->mouse_inside || bar != v->hover_scrollbar;
    v->hover_scrollbar = bar;
    v->hover_code = i;
    v->hover_button = button;
    v->hover_diagram = diagram;
    v->hover_toggle = toggle;
    v->mouse_inside = inside;
    return changed;
}

char *view_code_text(View *v, int item)
{
    if (!v->doc || item < 0 || item >= v->item_count) return NULL;
    const Block *b = v->items[item].block;
    if (b->kind != BLOCK_CODE) return NULL;
    return SDL_strndup(v->doc->strings + b->text, b->text_len);
}

void view_set_copied(View *v, int item)
{
    v->copied_item = item;
}

static bool para_link_at(View *v, const Para *p, float ox, float oy, float x, float y,
                         const char **url, size_t *len)
{
    for (int i = p->first; i < p->first + p->count; ++i) {
        const Frag *f = &v->frags[i];
        if (!(f->style & ST_LINK)) continue;
        /* An image's url is its source; a linked image goes to href. */
        const bool image = f->img || (f->style & ST_IMAGE);
        const uint32_t u = image ? f->href : f->url, ul = image ? f->href_len : f->url_len;
        if (!ul) continue;
        if (x >= ox + f->x && x < ox + f->x + f->w && y >= oy + f->y && y < oy + f->y + f->h) {
            *url = v->doc->strings + u;
            *len = ul;
            return true;
        }
    }
    return false;
}

bool view_link_at(View *v, float x, float y, const char **url, size_t *len)
{
    float dy = y + v->scroll;
    for (int i = 0; i < v->laid; ++i) {
        ViewItem *it = &v->items[i];
        float y0 = item_top(it);
        float y1 = is_boxed(it->block) ? it->box_y + it->box_h : it->y + it->h;
        if (dy < y0 || dy > y1) continue;
        if (it->block->kind == BLOCK_TABLE) {
            for (uint32_t c = 0; c < it->block->cell_count; ++c) {
                ViewCell *vc = &it->cells[c];
                if (para_link_at(v, &vc->para, it->x + vc->x, it->y + vc->y, x, dy, url, len)) return true;
            }
            return false;
        }
        if (it->block->kind == BLOCK_CODE) {
            /* Front matter links; the text scrolls sideways in its box. */
            if (x < it->x || x >= it->x + it->w) return false;
            return para_link_at(v, &it->para, it->x - it->hscroll, it->y, x, dy, url, len);
        }
        return para_link_at(v, &it->para, it->x, it->y, x, dy, url, len);
    }
    return false;
}

void view_draw_message(View *v, SDL_Renderer *r, const char *title, const char *body)
{
    (void)r; /* drawn through the text engine, which knows the renderer */
    const float s = v->scale;
    TTF_Font *tf = fonts_get(FONT_LIGHT, 30 * s);
    TTF_Font *bf = fonts_get(FONT_REGULAR, 15 * s);
    if (!v->msg_title) {
        v->msg_title = TTF_CreateText(v->engine, tf, title, 0);
        v->msg_body = TTF_CreateText(v->engine, bf, body, 0);
    } else {
        TTF_SetTextFont(v->msg_title, tf);
        TTF_SetTextFont(v->msg_body, bf);
        TTF_SetTextString(v->msg_title, title, 0);
        TTF_SetTextString(v->msg_body, body, 0);
    }
    TTF_SetTextColor(v->msg_title, v->theme.text.r, v->theme.text.g, v->theme.text.b, 0xFF);
    TTF_SetTextColor(v->msg_body, v->theme.muted.r, v->theme.muted.g, v->theme.muted.b, 0xFF);
    TTF_SetTextWrapWidth(v->msg_body, (int)SDL_max(v->width - 64 * s, 1.0f));

    int tw, th, bw, bh;
    TTF_GetTextSize(v->msg_title, &tw, &th);
    TTF_GetTextSize(v->msg_body, &bw, &bh);
    float y = SDL_floorf((v->height - (float)(th + bh) - 12 * s) * 0.5f);
    mdv_text_draw(v->msg_title, SDL_floorf((v->width - (float)tw) * 0.5f), y);
    mdv_text_draw(v->msg_body, SDL_floorf((v->width - (float)bw) * 0.5f), y + (float)th + 12 * s);
}

/* ---------------------------------------------------------- selection -- */

static int pos_cmp(SelPos a, SelPos b)
{
    if (a.frag != b.frag) return a.frag < b.frag ? -1 : 1;
    return a.off < b.off ? -1 : a.off > b.off ? 1 : 0;
}

static bool hit(View *v, float x, float y, SelPos *out)
{
    if (!v->doc || v->frag_count == 0) return false;
    float dx = x, dy = y + v->scroll;
    int best = -1;
    float best_d = 1e30f;
    for (int i = 0; i < v->frag_count; ++i) {
        const Frag *f = &v->frags[i];
        float vy = dy < f->ay ? f->ay - dy : dy > f->ay + f->h ? dy - (f->ay + f->h) : 0;
        float vx = dx < f->ax ? f->ax - dx : dx > f->ax + f->w ? dx - (f->ax + f->w) : 0;
        float d = vy * 1000.0f + vx;
        if (d < best_d) { best_d = d; best = i; }
    }
    if (best < 0) return false;
    const Frag *f = &v->frags[best];
    out->frag = best;
    if (dx <= f->ax || f->img || f->math) out->off = (dx > f->ax + f->w * 0.5f && (f->img || f->math)) ? f->len : 0;
    else if (dx >= f->ax + f->w) out->off = f->len;
    else {
        size_t bytes = 0;
        int mw = 0;
        float tx = dx - f->ax - f->pad_l;
        TTF_MeasureString(f->font, v->doc->strings + f->str, f->len, tx > 0 ? (int)tx : 0, &mw, &bytes);
        out->off = (uint32_t)bytes;
    }
    if (dy > f->ay + f->h && best_d >= 1000.0f) out->off = f->len; /* below the line: to its end */
    return true;
}

void view_select_start(View *v, float x, float y)
{
    SelPos p;
    if (!hit(v, x, y, &p)) { v->has_sel = false; return; }
    v->sel_anchor = v->sel_focus = p;
    v->has_sel = true;
}

void view_select_extend(View *v, float x, float y)
{
    SelPos p;
    if (!v->has_sel || !hit(v, x, y, &p)) return;
    v->sel_focus = p;
}

void view_select_all(View *v)
{
    if (!v->doc) return;
    layout_until(v, v->item_count, 0);
    if (v->frag_count == 0) return;
    v->sel_anchor.frag = 0;
    v->sel_anchor.off = 0;
    v->sel_focus.frag = v->frag_count - 1;
    v->sel_focus.off = v->frags[v->frag_count - 1].len;
    v->has_sel = true;
}

void view_select_clear(View *v) { v->has_sel = false; }

bool view_has_selection(const View *v)
{
    return v->has_sel && pos_cmp(v->sel_anchor, v->sel_focus) != 0;
}

static void sel_range(const View *v, SelPos *a, SelPos *b)
{
    if (pos_cmp(v->sel_anchor, v->sel_focus) <= 0) { *a = v->sel_anchor; *b = v->sel_focus; }
    else { *a = v->sel_focus; *b = v->sel_anchor; }
}

static float measure_prefix(const Frag *f, const char *str, uint32_t off)
{
    if (off == 0) return 0;
    if (off >= f->len || f->img || f->math) return f->w;
    int w = 0, h = 0;
    TTF_GetStringSize(f->font, str, off, &w, &h);
    return f->pad_l + (float)w;
}

/* Fills the text from a to b (frag positions, a <= b) with the current
 * draw colour, on screen only. */
static void draw_range(View *v, SDL_Renderer *r, SelPos a, SelPos b)
{
    const float top = v->scroll, bottom = v->scroll + v->height;
    for (int i = a.frag; i <= b.frag && i < v->frag_count; ++i) {
        const Frag *f = &v->frags[i];
        if (f->ay + f->h < top) continue;
        if (f->ay > bottom) break;
        const char *str = v->doc->strings + f->str;
        float x0 = i == a.frag ? measure_prefix(f, str, a.off) : 0;
        float x1 = i == b.frag ? measure_prefix(f, str, b.off) : f->w;
        /* Bridge the gap (spaces) to the next selected fragment on this line. */
        if (i < b.frag && i + 1 < v->frag_count) {
            const Frag *n = &v->frags[i + 1];
            if (SDL_fabsf(n->ay - f->ay) < 1.0f && n->ax > f->ax) x1 = n->ax - f->ax;
        }
        if (x1 <= x0) continue;
        SDL_FRect rect = {f->ax + x0, f->ay - v->scroll, x1 - x0, f->h};
        const ViewItem *it = &v->items[f->item];
        if (it->block->kind == BLOCK_CODE || it->block->kind == BLOCK_HTML) {
            /* Scrolled code: only the part inside the box. */
            float l = it->x - CODE_PAD * v->scale, rr = it->x + it->w + CODE_PAD * v->scale;
            float a0 = SDL_max(rect.x, l), a1 = SDL_min(rect.x + rect.w, rr);
            if (a1 <= a0) continue;
            rect.x = a0;
            rect.w = a1 - a0;
        }
        SDL_RenderFillRect(r, &rect);
    }
}

static void view_draw_selection(View *v, SDL_Renderer *r)
{
    if (!view_has_selection(v)) return;
    SelPos a, b;
    sel_range(v, &a, &b);
    SDL_Color c = v->theme.accent;
    c.a = 0x48;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    set_color(r, c);
    draw_range(v, r, a, b);
}

/* What separates frag i from frag i-1 in copied / searched text: a newline
 * between blocks (and lines of code / tables), a space for soft wraps and
 * gaps, a tab between table cells, or nothing. */
static char frag_sep(const View *v, int i)
{
    const Frag *p = &v->frags[i - 1], *f = &v->frags[i];
    BlockKind kind = v->items[f->item].block->kind;
    if (p->item != f->item) return '\n';
    if (f->joined) return 0; /* a word broken across lines */
    if (SDL_fabsf(p->ay - f->ay) >= 1.0f) {
        return kind == BLOCK_CODE || kind == BLOCK_HTML || kind == BLOCK_TABLE ? '\n' : ' ';
    }
    if (f->ax > p->ax + p->w + 0.5f) return kind == BLOCK_TABLE ? '\t' : ' ';
    return 0;
}

char *view_selection_text(View *v)
{
    if (!view_has_selection(v)) return NULL;
    SelPos a, b;
    sel_range(v, &a, &b);
    size_t cap = 256, len = 0;
    char *out = SDL_malloc(cap);
    for (int i = a.frag; i <= b.frag && i < v->frag_count; ++i) {
        const Frag *f = &v->frags[i];
        uint32_t s = i == a.frag ? a.off : 0;
        uint32_t e = i == b.frag ? b.off : f->len;
        char sep = i > a.frag ? frag_sep(v, i) : 0;
        if (sep) {
            if (len + 2 > cap) { cap *= 2; out = SDL_realloc(out, cap); }
            out[len++] = sep;
        }
        if (f->img || e <= s) continue;
        size_t n = e - s;
        if (len + n + 2 > cap) { while (len + n + 2 > cap) cap *= 2; out = SDL_realloc(out, cap); }
        SDL_memcpy(out + len, v->doc->strings + f->str + s, n);
        len += n;
    }
    out[len] = 0;
    return out;
}

/* ------------------------------------------------------------ search -- */

SelPos view_top_pos(View *v)
{
    SelPos p = {0, 0};
    for (int i = 0; i < v->frag_count; ++i) {
        if (v->frags[i].ay + v->frags[i].h > v->scroll) { p.frag = i; break; }
    }
    return p;
}

static bool has_upper(const char *q)
{
    for (; *q; ++q) if (*q >= 'A' && *q <= 'Z') return true;
    return false;
}

static char fold(char c, bool exact)
{
    return !exact && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

/* The document's text as copy would produce it, with each frag's start
 * (SDL_free both). */
static char *search_text(const View *v, size_t **start_out, size_t *len_out)
{
    size_t *start = SDL_malloc(sizeof(size_t) * (size_t)SDL_max(v->frag_count, 1));
    size_t cap = 4096, len = 0;
    char *text = SDL_malloc(cap);
    for (int i = 0; i < v->frag_count; ++i) {
        const Frag *f = &v->frags[i];
        size_t n = f->img ? 0 : f->len;
        if (len + n + 2 > cap) { while (len + n + 2 > cap) cap *= 2; text = SDL_realloc(text, cap); }
        char sep = i > 0 ? frag_sep(v, i) : 0;
        if (sep) text[len++] = sep;
        start[i] = len;
        SDL_memcpy(text + len, v->doc->strings + f->str, n);
        len += n;
    }
    *start_out = start;
    *len_out = len;
    return text;
}

/* Text offsets found..found+qlen as frag positions. start is ascending,
 * so binary searches find the frags. */
static void match_range(const View *v, const size_t *start, size_t found, size_t qlen,
                        SelPos *a_out, SelPos *b_out)
{
    const size_t e = found + qlen;
    int lo = 0, hi = v->frag_count - 1; /* last frag starting at or before found */
    while (lo < hi) { int m = (lo + hi + 1) / 2; if (start[m] <= found) lo = m; else hi = m - 1; }
    const int fa = lo;
    lo = fa; hi = v->frag_count - 1;     /* last frag starting before e */
    while (lo < hi) { int m = (lo + hi + 1) / 2; if (start[m] < e) lo = m; else hi = m - 1; }
    const int fb = lo;
    SelPos a = {fa, (uint32_t)(found - start[fa])};
    if (a.off > v->frags[fa].len && fa + 1 < v->frag_count) { a.frag = fa + 1; a.off = 0; }
    SelPos b = {fb, (uint32_t)SDL_min(e - start[fb], (size_t)v->frags[fb].len)};
    *a_out = a;
    *b_out = b;
}

bool view_search(View *v, const char *q, SelPos from, bool forward, bool *wrapped, int *index, int *total)
{
    if (wrapped) *wrapped = false;
    if (index) *index = 0;
    if (total) *total = 0;
    size_t qlen = SDL_strlen(q);
    if (!v->doc || qlen == 0) return false;
    layout_until(v, v->item_count, 0); /* search the whole document */
    if (v->frag_count == 0) return false;

    size_t *start, len;
    char *text = search_text(v, &start, &len);

    const bool exact = has_upper(q);
    size_t origin = from.frag < v->frag_count ? start[from.frag] + from.off : len;
    size_t found = SIZE_MAX;
    /* Two passes: from the origin to the end (or start), then wrapped. */
    for (int pass = 0; pass < 2 && found == SIZE_MAX; ++pass) {
        if (forward) {
            size_t a = pass == 0 ? origin : 0, b = pass == 0 ? len : SDL_min(origin + qlen, len);
            for (size_t i = a; i + qlen <= b; ++i) {
                size_t k = 0;
                while (k < qlen && fold(text[i + k], exact) == fold(q[k], exact)) ++k;
                if (k == qlen) { found = i; break; }
            }
        } else {
            size_t hi = pass == 0 ? origin : len; /* matches starting before hi */
            size_t lo = pass == 0 ? 0 : origin;
            for (size_t i = hi; i-- > lo;) {
                if (i + qlen > len) continue;
                size_t k = 0;
                while (k < qlen && fold(text[i + k], exact) == fold(q[k], exact)) ++k;
                if (k == qlen) { found = i; break; }
            }
        }
        if (found != SIZE_MAX && pass == 1 && wrapped) *wrapped = true;
    }

    if (found != SIZE_MAX && (index || total)) {
        /* Every match (overlapping ones too, like Vim), for "3 of 12". */
        int n = 0, at = 0;
        for (size_t i = 0; i + qlen <= len; ++i) {
            if (fold(text[i], exact) != fold(q[0], exact)) continue;
            size_t k = 1;
            while (k < qlen && fold(text[i + k], exact) == fold(q[k], exact)) ++k;
            if (k < qlen) continue;
            n++;
            if (i == found) at = n;
        }
        if (index) *index = at;
        if (total) *total = n;
    }
    if (found != SIZE_MAX) {
        SelPos a, b;
        match_range(v, start, found, qlen, &a, &b);
        v->sel_anchor = a;
        v->sel_focus = b;
        v->has_sel = true;
        const Frag *f = &v->frags[a.frag];
        if (f->ay < v->scroll || f->ay + f->h > v->scroll + v->height) {
            view_scroll_to(v, f->ay - SDL_floorf(v->height / 3));
        }
    }
    SDL_free(text);
    SDL_free(start);
    return found != SIZE_MAX;
}

SelPos view_selection_start(const View *v)
{
    SelPos a, b;
    sel_range(v, &a, &b);
    return a;
}

/* ---------------------------------------------------------- rich copy -- */

typedef struct Str { char *p; size_t len, cap; } Str;

static void str_put(Str *s, const char *t, size_t n)
{
    if (s->len + n + 1 > s->cap) {
        while (s->len + n + 1 > s->cap) s->cap = s->cap ? s->cap * 2 : 1024;
        s->p = SDL_realloc(s->p, s->cap);
    }
    SDL_memcpy(s->p + s->len, t, n);
    s->len += n;
    s->p[s->len] = 0;
}

static void str_cat(Str *s, const char *t) { str_put(s, t, SDL_strlen(t)); }

static void str_esc(Str *s, const char *t, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        switch (t[i]) {
        case '<': str_cat(s, "&lt;"); break;
        case '>': str_cat(s, "&gt;"); break;
        case '&': str_cat(s, "&amp;"); break;
        case '"': str_cat(s, "&quot;"); break;
        default: str_put(s, t + i, 1); break;
        }
    }
}

static bool in_para(const Para *p, int i) { return i >= p->first && i < p->first + p->count; }

/* Which table cell (index into the item's cells) holds frag i, or -1. */
static int frag_cell(const ViewItem *it, int i)
{
    if (!it->cells) return -1;
    for (uint32_t c = 0; c < it->block->cell_count; ++c) {
        if (in_para(&it->cells[c].para, i)) return (int)c;
    }
    return -1;
}

typedef struct HtmlState {
    Str s;
    const View *v;
    int quote;              /* open <blockquote>s */
    int lists;              /* open <ul>/<ol>s */
    char list_kind[16];     /* 'u' or 'o' per depth */
    bool li_open[16];
    const char *block_close;
    int cell, row;          /* tables */
} HtmlState;

static void html_close_block(HtmlState *h)
{
    if (h->cell >= 0) {
        str_cat(&h->s, h->row == 0 ? "</th></tr>" : "</td></tr>");
        h->cell = -1;
    }
    if (h->block_close) str_cat(&h->s, h->block_close);
    h->block_close = NULL;
}

static void html_close_lists(HtmlState *h, int depth)
{
    while (h->lists > depth) {
        if (h->li_open[h->lists]) str_cat(&h->s, "</li>");
        h->li_open[h->lists] = false;
        str_cat(&h->s, h->list_kind[h->lists] == 'o' ? "</ol>" : "</ul>");
        --h->lists;
    }
}

static void html_open_block(HtmlState *h, const ViewItem *it, bool first_in_selection)
{
    const Block *b = it->block;
    const Document *doc = h->v->doc;
    int depth = SDL_min((int)b->list_depth, 15);
    int quote = b->quote_depth;
    bool marker = b->marker_len > 0;

    if (quote != h->quote) html_close_lists(h, 0);
    while (h->quote > quote) { str_cat(&h->s, "</blockquote>"); --h->quote; }
    while (h->quote < quote) { str_cat(&h->s, "<blockquote>"); ++h->quote; }

    html_close_lists(h, depth);
    if (depth > 0 && (marker || h->lists < depth || first_in_selection)) {
        const char *m = doc->strings + b->marker;
        char kind = marker && b->marker_len > 0 &&
                    (m[b->marker_len - 1] == '.' || m[b->marker_len - 1] == ')') ? 'o' : 'u';
        if (h->lists == depth && h->list_kind[depth] != kind) html_close_lists(h, depth - 1);
        if (h->lists == depth && h->li_open[depth]) { str_cat(&h->s, "</li>"); h->li_open[depth] = false; }
        while (h->lists < depth) {
            ++h->lists;
            h->list_kind[h->lists] = kind;
            h->li_open[h->lists] = false;
            str_cat(&h->s, kind == 'o' ? "<ol>" : "<ul>");
        }
        str_cat(&h->s, "<li>");
        h->li_open[depth] = true;
        if (b->task == TASK_CHECKED) str_cat(&h->s, "\xE2\x98\x91 ");      /* ☑ */
        else if (b->task == TASK_UNCHECKED) str_cat(&h->s, "\xE2\x98\x90 "); /* ☐ */
        if (b->kind == BLOCK_PARAGRAPH) return; /* the item's text goes straight in */
    }

    switch (b->kind) {
    case BLOCK_HEADING: {
        char tag[8];
        SDL_snprintf(tag, sizeof tag, "<h%d>", SDL_clamp((int)b->level, 1, 6));
        str_cat(&h->s, tag);
        h->block_close = b->level == 1 ? "</h1>" : b->level == 2 ? "</h2>" : b->level == 3 ? "</h3>"
                       : b->level == 4 ? "</h4>" : b->level == 5 ? "</h5>" : "</h6>";
        break;
    }
    case BLOCK_CODE:
    case BLOCK_HTML:
    {
        /* The colours of the current theme, so highlighted code stays readable. */
        char pre[96];
        const Theme *th = &h->v->theme;
        SDL_snprintf(pre, sizeof pre, "<pre style=\"background:#%02x%02x%02x;color:#%02x%02x%02x;padding:8px\"><code>",
                     th->block_bg.r, th->block_bg.g, th->block_bg.b, th->block_text.r, th->block_text.g, th->block_text.b);
        str_cat(&h->s, pre);
    }
        h->block_close = "</code></pre>";
        break;
    case BLOCK_TABLE:
        str_cat(&h->s, "<table border=\"1\" cellspacing=\"0\" cellpadding=\"4\">");
        h->block_close = "</table>";
        h->cell = -1;
        h->row = -1;
        break;
    case BLOCK_RULE:
        str_cat(&h->s, "<hr>");
        break;
    default:
        if (b->alert_title && b->lang_len > 5) { /* "<icon>  Note": the word */
            str_cat(&h->s, "<p><strong>");
            str_esc(&h->s, doc->strings + b->lang + 5, b->lang_len - 5);
            str_cat(&h->s, "</strong></p>");
        }
        str_cat(&h->s, "<p>");
        h->block_close = "</p>";
        break;
    }
}

static void html_frag(HtmlState *h, const Frag *f, uint32_t s, uint32_t e, bool pre)
{
    const Document *doc = h->v->doc;
    if (f->img || (f->style & ST_IMAGE)) {
        if (f->href_len) {
            str_cat(&h->s, "<a href=\"");
            str_esc(&h->s, doc->strings + f->href, f->href_len);
            str_cat(&h->s, "\">");
        }
        str_cat(&h->s, "<img alt=\"");
        str_esc(&h->s, doc->strings + f->str, f->len);
        str_cat(&h->s, "\" src=\"");
        str_esc(&h->s, doc->strings + f->url, f->url_len);
        str_cat(&h->s, "\">");
        if (f->href_len) str_cat(&h->s, "</a>");
        return;
    }
    if (e <= s) return;
    const char *t = doc->strings + f->str + s;
    size_t n = e - s;
    if (pre) {
        char span[48];
        SDL_snprintf(span, sizeof span, "<span style=\"color:#%02x%02x%02x\">",
                     f->color.r, f->color.g, f->color.b);
        str_cat(&h->s, span);
        str_esc(&h->s, t, n);
        str_cat(&h->s, "</span>");
        return;
    }
    if (f->url_len) {
        str_cat(&h->s, "<a href=\"");
        str_esc(&h->s, doc->strings + f->url, f->url_len);
        str_cat(&h->s, "\">");
    }
    if (f->style & ST_BOLD) str_cat(&h->s, "<strong>");
    if (f->style & ST_ITALIC) str_cat(&h->s, "<em>");
    if (f->style & ST_STRIKE) str_cat(&h->s, "<del>");
    if (f->style & ST_CODE) str_cat(&h->s, "<code>");
    if (f->style & ST_KBD) str_cat(&h->s, "<kbd>");
    if (f->style & ST_SUB) str_cat(&h->s, "<sub>");
    if (f->style & ST_SUP) str_cat(&h->s, "<sup>");
    str_esc(&h->s, t, n);
    if (f->style & ST_SUP) str_cat(&h->s, "</sup>");
    if (f->style & ST_SUB) str_cat(&h->s, "</sub>");
    if (f->style & ST_KBD) str_cat(&h->s, "</kbd>");
    if (f->style & ST_CODE) str_cat(&h->s, "</code>");
    if (f->style & ST_STRIKE) str_cat(&h->s, "</del>");
    if (f->style & ST_ITALIC) str_cat(&h->s, "</em>");
    if (f->style & ST_BOLD) str_cat(&h->s, "</strong>");
    if (f->url_len) str_cat(&h->s, "</a>");
}

char *view_selection_html(View *v)
{
    if (!view_has_selection(v)) return NULL;
    SelPos a, b;
    sel_range(v, &a, &b);
    HtmlState h;
    SDL_zero(h);
    h.v = v;
    h.cell = -1;
    int cur = -1;
    for (int i = a.frag; i <= b.frag && i < v->frag_count; ++i) {
        const Frag *f = &v->frags[i];
        const ViewItem *it = &v->items[f->item];
        if (in_para(&it->marker, i) || in_para(&it->lang, i) || in_para(&it->icon, i)) continue; /* tags say it */
        const bool pre = it->block->kind == BLOCK_CODE || it->block->kind == BLOCK_HTML;
        if (f->item != cur) {
            if (cur >= 0) html_close_block(&h);
            html_open_block(&h, it, cur < 0);
            cur = f->item;
        } else {
            char sep = frag_sep(v, i);
            if (it->block->kind != BLOCK_TABLE && sep) str_cat(&h.s, pre && sep == '\n' ? "\n" : " ");
        }
        if (it->block->kind == BLOCK_TABLE) {
            int c = frag_cell(it, i);
            if (c >= 0 && c != h.cell) {
                const TableCell *tc = &v->doc->cells[it->block->cell_first + (uint32_t)c];
                bool new_row = h.cell < 0 || tc->row != h.row;
                if (h.cell >= 0) str_cat(&h.s, h.row == 0 ? "</th>" : "</td>");
                if (new_row) {
                    if (h.cell >= 0) str_cat(&h.s, "</tr>");
                    str_cat(&h.s, "<tr>");
                }
                str_cat(&h.s, tc->row == 0 ? "<th>" : "<td>");
                h.cell = c;
                h.row = tc->row;
            } else if (c == h.cell && i > a.frag && frag_sep(v, i)) {
                str_cat(&h.s, " ");
            }
        }
        uint32_t s = i == a.frag ? a.off : 0;
        uint32_t e = i == b.frag ? b.off : f->len;
        html_frag(&h, f, s, e, pre);
    }
    if (cur >= 0) html_close_block(&h);
    html_close_lists(&h, 0);
    while (h.quote > 0) { str_cat(&h.s, "</blockquote>"); --h.quote; }
    return h.s.p;
}

void view_set_highlight(View *v, const char *q)
{
    SDL_strlcpy(v->hl_query, q ? q : "", sizeof v->hl_query);
    v->hl_frags = -1;
    v->hl_count = 0;
}

/* Finds every match of hl_query in the laid-out frags (overlapping ones
 * too, like the count in view_search). */
static void find_highlights(View *v)
{
    v->hl_count = 0;
    v->hl_frags = v->frag_count;
    const char *q = v->hl_query;
    const size_t qlen = SDL_strlen(q);
    if (!v->doc || qlen == 0 || v->frag_count == 0) return;
    size_t *start, len;
    char *text = search_text(v, &start, &len);
    const bool exact = has_upper(q);
    for (size_t i = 0; i + qlen <= len; ++i) {
        if (fold(text[i], exact) != fold(q[0], exact)) continue;
        size_t k = 1;
        while (k < qlen && fold(text[i + k], exact) == fold(q[k], exact)) ++k;
        if (k < qlen) continue;
        if (v->hl_count + 2 > v->hl_cap) {
            int cap = v->hl_cap ? v->hl_cap * 2 : 64;
            SelPos *n = SDL_realloc(v->hl, sizeof(SelPos) * (size_t)cap);
            if (!n) break;
            v->hl = n;
            v->hl_cap = cap;
        }
        match_range(v, start, i, qlen, &v->hl[v->hl_count], &v->hl[v->hl_count + 1]);
        v->hl_count += 2;
    }
    SDL_free(text);
    SDL_free(start);
}

static void view_draw_highlights(View *v, SDL_Renderer *r)
{
    if (!v->hl_query[0] || v->exporting || !v->doc) return;
    if (v->hl_frags != v->frag_count) find_highlights(v);
    if (v->hl_count == 0) return;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    set_color(r, v->theme.match);
    SelPos sa = {0, 0}, sb = {0, 0};
    const bool sel = view_has_selection(v);
    if (sel) sel_range(v, &sa, &sb);
    const float top = v->scroll, bottom = v->scroll + v->height;
    for (int m = 0; m < v->hl_count; m += 2) {
        const SelPos a = v->hl[m], b = v->hl[m + 1];
        /* The current match is the selection: drawn in its own colour. */
        if (sel && pos_cmp(a, sa) == 0 && pos_cmp(b, sb) == 0) continue;
        if (v->frags[b.frag].ay + v->frags[b.frag].h < top) continue;
        if (v->frags[a.frag].ay > bottom) continue;
        draw_range(v, r, a, b);
    }
}
