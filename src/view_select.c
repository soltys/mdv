/* Selecting text in the preview, searching it, tinting the matches. */
#include "view.h"
#include "view_internal.h"
#include "fonts.h"
#include "text.h"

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
    view_layout_until(v, v->item_count, 0);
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

void view_sel_range(const View *v, SelPos *a, SelPos *b)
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

void view_draw_selection(View *v, SDL_Renderer *r)
{
    if (!view_has_selection(v)) return;
    SelPos a, b;
    view_sel_range(v, &a, &b);
    SDL_Color c = v->theme.accent;
    c.a = 0x48;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    set_color(r, c);
    draw_range(v, r, a, b);
}

/* What separates frag i from frag i-1 in copied / searched text: a newline
 * between blocks (and lines of code / tables), a space for soft wraps and
 * gaps, a tab between table cells, or nothing. */
char view_frag_sep(const View *v, int i)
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
    view_sel_range(v, &a, &b);
    size_t cap = 256, len = 0;
    char *out = SDL_malloc(cap);
    for (int i = a.frag; i <= b.frag && i < v->frag_count; ++i) {
        const Frag *f = &v->frags[i];
        uint32_t s = i == a.frag ? a.off : 0;
        uint32_t e = i == b.frag ? b.off : f->len;
        char sep = i > a.frag ? view_frag_sep(v, i) : 0;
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
        char sep = i > 0 ? view_frag_sep(v, i) : 0;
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
    view_layout_until(v, v->item_count, 0); /* search the whole document */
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
    view_sel_range(v, &a, &b);
    return a;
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

void view_draw_highlights(View *v, SDL_Renderer *r)
{
    if (!v->hl_query[0] || v->exporting || !v->doc) return;
    if (v->hl_frags != v->frag_count) find_highlights(v);
    if (v->hl_count == 0) return;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    set_color(r, v->theme.match);
    SelPos sa = {0, 0}, sb = {0, 0};
    const bool sel = view_has_selection(v);
    if (sel) view_sel_range(v, &sa, &sb);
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
