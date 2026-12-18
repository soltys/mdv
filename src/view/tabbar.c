#include "tabbar.h"
#include "fonts.h"
#include "text.h"

/* Sizes in logical pixels (times the display scale). */
#define STRIP_H 32.0f
#define TAB_MIN_W 72.0f    /* tabs shrink to this before the row scrolls */
#define TAB_MAX_W 220.0f
#define TAB_NAT_MIN_W 96.0f
#define PAD_L 12.0f
#define PAD_R 6.0f
#define CLOSE_W 22.0f
#define CLOSE_GAP 4.0f
#define PLUS_W 34.0f
#define ACCENT_H 2.0f

/* Codicons from the Nerd Font, like the title bar's buttons. */
#define GLYPH_CLOSE "\xEE\xA9\xB6" /* U+EA76 close */
#define GLYPH_PLUS  "\xEE\xA9\xA0" /* U+EA60 add */

float tabbar_height(float scale)
{
    return SDL_roundf(STRIP_H * scale);
}

static bool in_frect(const SDL_FRect *rc, float x, float y)
{
    return rc->w > 0 && x >= rc->x && x < rc->x + rc->w && y >= rc->y && y < rc->y + rc->h;
}

void tabbar_drop_texts(TabBar *tb)
{
    for (int i = 0; i < tb->label_cap; ++i) {
        if (tb->labels[i].text) TTF_DestroyText(tb->labels[i].text);
        SDL_free(tb->labels[i].str);
        tb->labels[i].text = NULL;
        tb->labels[i].str = NULL;
    }
}

void tabbar_free(TabBar *tb)
{
    tabbar_drop_texts(tb);
    SDL_free(tb->labels);
    SDL_free(tb->rects);
    SDL_free(tb->close);
    if (tb->close_glyph) TTF_DestroyText(tb->close_glyph);
    if (tb->plus_glyph) TTF_DestroyText(tb->plus_glyph);
    SDL_zerop(tb);
}

static bool reserve(TabBar *tb, int count)
{
    if (count > tb->cap) {
        int cap = SDL_max(8, count * 2);
        SDL_FRect *r = SDL_realloc(tb->rects, sizeof(SDL_FRect) * (size_t)cap);
        if (!r) return false;
        tb->rects = r;
        SDL_FRect *c = SDL_realloc(tb->close, sizeof(SDL_FRect) * (size_t)cap);
        if (!c) return false;
        tb->close = c;
        tb->cap = cap;
    }
    if (count > tb->label_cap) {
        int cap = SDL_max(8, count * 2);
        TabLabel *l = SDL_realloc(tb->labels, sizeof(TabLabel) * (size_t)cap);
        if (!l) return false;
        SDL_memset(l + tb->label_cap, 0, sizeof(TabLabel) * (size_t)(cap - tb->label_cap));
        tb->labels = l;
        tb->label_cap = cap;
    }
    return true;
}

/* name cut to fit room pixels, with "…" at the end. SDL_free it. */
static char *ellipsize(TTF_Font *font, const char *name, float room)
{
    int w = 0, h = 0;
    if (TTF_GetStringSize(font, name, 0, &w, &h) && (float)w <= room) return SDL_strdup(name);
    int ew = 0;
    TTF_GetStringSize(font, "\xE2\x80\xA6", 0, &ew, &h);
    int fit_w = 0;
    size_t fit_len = 0;
    if (room - (float)ew <= 0 ||
        !TTF_MeasureString(font, name, 0, (int)(room - (float)ew), &fit_w, &fit_len)) {
        return SDL_strdup("\xE2\x80\xA6");
    }
    char *out = NULL;
    SDL_asprintf(&out, "%.*s\xE2\x80\xA6", (int)fit_len, name);
    return out;
}

static TTF_Text *label(TabBar *tb, int i, TTF_TextEngine *engine, const char *str)
{
    TabLabel *l = &tb->labels[i];
    if (l->text && l->str && SDL_strcmp(l->str, str) == 0) return l->text;
    if (l->text) TTF_DestroyText(l->text);
    SDL_free(l->str);
    l->text = TTF_CreateText(engine, tb->font, str, 0);
    l->str = SDL_strdup(str);
    return l->text;
}

static void draw_centered(TTF_Text *t, SDL_Color c, const SDL_FRect *box)
{
    if (!t) return;
    int w = 0, h = 0;
    TTF_GetTextSize(t, &w, &h);
    TTF_SetTextColor(t, c.r, c.g, c.b, c.a);
    mdv_text_draw(t, box->x + SDL_floorf((box->w - (float)w) * 0.5f),
                 box->y + SDL_floorf((box->h - (float)h) * 0.5f));
}

static void fill(SDL_Renderer *r, SDL_Color c, Uint8 a, const SDL_FRect *rc)
{
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, a);
    SDL_RenderFillRect(r, rc);
}

void tabbar_draw(TabBar *tb, SDL_Renderer *r, TTF_TextEngine *engine, const SDL_FRect *rect,
                 const Theme *th, const char *const *names, int count, int active,
                 bool window_active, float scale)
{
    tb->area = *rect;
    tb->tabs_end = rect->x + rect->w;
    tb->count = 0;
    tb->plus = (SDL_FRect){0, 0, 0, 0};
    if (rect->h <= 0 || !reserve(tb, count)) return;
    const float s = scale;
    const float line_h = SDL_max(1.0f, SDL_floorf(s));

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    fill(r, th->code_bg, 0xFF, rect);
    SDL_FRect rule = {rect->x, rect->y + rect->h - line_h, rect->w, line_h};
    fill(r, th->rule, 0xFF, &rule);
    if (!engine) return;

    TTF_Font *font = fonts_get(FONT_REGULAR, SDL_roundf(13.0f * s));
    TTF_Font *glyphs = fonts_get(FONT_REGULAR, SDL_roundf(14.0f * s));
    if (!font || !glyphs) return;
    if (font != tb->font) {
        tabbar_drop_texts(tb);
        tb->font = font;
    }
    if (glyphs != tb->glyph_font) {
        if (tb->close_glyph) TTF_DestroyText(tb->close_glyph);
        if (tb->plus_glyph) TTF_DestroyText(tb->plus_glyph);
        tb->close_glyph = TTF_CreateText(engine, glyphs, GLYPH_CLOSE, 0);
        tb->plus_glyph = TTF_CreateText(engine, glyphs, GLYPH_PLUS, 0);
        tb->glyph_font = glyphs;
    }

    /* Widths: each tab as wide as its name (within limits); when they do
     * not all fit, all the same width down to a minimum, then scrolling. */
    const float plus_w = SDL_roundf(PLUS_W * s);
    const float avail = SDL_max(0.0f, rect->w - plus_w);
    const float chrome_w = (PAD_L + CLOSE_GAP + CLOSE_W + PAD_R) * s;
    float total = 0;
    for (int i = 0; i < count; ++i) {
        int w = 0, h = 0;
        TTF_GetStringSize(font, names[i], 0, &w, &h);
        float tw = SDL_clamp((float)w + chrome_w, TAB_NAT_MIN_W * s, TAB_MAX_W * s);
        tb->rects[i].w = SDL_roundf(tw);
        total += tb->rects[i].w;
    }
    if (total > avail && count > 0) {
        float each = SDL_floorf(SDL_max(TAB_MIN_W * s, avail / (float)count));
        total = 0;
        for (int i = 0; i < count; ++i) {
            if (tb->rects[i].w > each) tb->rects[i].w = each;
            total += tb->rects[i].w;
        }
    }
    float max_scroll = SDL_max(0.0f, total - avail);
    if (active != tb->shown_active && active >= 0 && active < count) {
        /* Bring a newly active tab into view. */
        float x0 = 0;
        for (int i = 0; i < active; ++i) x0 += tb->rects[i].w;
        float x1 = x0 + tb->rects[active].w;
        if (x0 < tb->scroll) tb->scroll = x0;
        if (x1 > tb->scroll + avail) tb->scroll = x1 - avail;
        tb->shown_active = active;
    }
    tb->scroll = SDL_clamp(tb->scroll, 0.0f, max_scroll);
    tb->tabs_end = rect->x + avail;

    const float tab_h = rect->h - line_h;
    float x = rect->x - tb->scroll;
    for (int i = 0; i < count; ++i) {
        tb->rects[i] = (SDL_FRect){x, rect->y, tb->rects[i].w, tab_h};
        x += tb->rects[i].w;
    }
    tb->count = count;

    SDL_Rect clip = {(int)rect->x, (int)rect->y, (int)avail, (int)rect->h};
    SDL_SetRenderClipRect(r, &clip);
    const SDL_Color dim = th->muted;
    for (int i = 0; i < count; ++i) {
        SDL_FRect box = tb->rects[i];
        if (box.x + box.w < rect->x || box.x > rect->x + avail) {
            tb->close[i] = (SDL_FRect){0, 0, 0, 0};
            continue;
        }
        const bool is_active = i == active;
        const bool hot = i == tb->hover;
        if (is_active) {
            /* The active tab joins the page below it: page colour, no
             * rule under it, an accent line on top. */
            SDL_FRect bg = {box.x, box.y, box.w, rect->h};
            fill(r, th->bg, 0xFF, &bg);
            SDL_FRect acc = {box.x, box.y, box.w, SDL_max(1.0f, SDL_roundf(ACCENT_H * s))};
            fill(r, window_active ? th->accent : th->muted, 0xFF, &acc);
        } else {
            if (hot) fill(r, th->text, 0x12, &box);
            /* A thin divider, except next to the active tab. */
            if (i + 1 != active) {
                SDL_FRect div = {box.x + box.w - line_h, box.y + SDL_roundf(8 * s), line_h,
                                 box.h - SDL_roundf(16 * s)};
                fill(r, th->rule, 0xFF, &div);
            }
        }
        const float close_w = SDL_roundf(CLOSE_W * s);
        SDL_FRect cb = {box.x + box.w - SDL_roundf(PAD_R * s) - close_w,
                        box.y + SDL_floorf((box.h - close_w) * 0.5f), close_w, close_w};
        tb->close[i] = cb;
        const float room = cb.x - SDL_roundf(CLOSE_GAP * s) - (box.x + SDL_roundf(PAD_L * s));
        char *str = ellipsize(font, names[i], room);
        TTF_Text *t = str ? label(tb, i, engine, str) : NULL;
        SDL_free(str);
        if (t) {
            int tw = 0, tht = 0;
            TTF_GetTextSize(t, &tw, &tht);
            SDL_Color c = is_active && window_active ? th->text : dim;
            if (hot && !is_active) c = th->text;
            TTF_SetTextColor(t, c.r, c.g, c.b, 0xFF);
            mdv_text_draw(t, box.x + SDL_roundf(PAD_L * s), box.y + SDL_floorf((box.h - (float)tht) * 0.5f));
        }
        /* The close button shows on the active tab and the hovered one. */
        if (is_active || hot) {
            const bool close_hot = hot && tb->hover_part == TABPART_CLOSE;
            if (close_hot) fill(r, th->text, 0x24, &cb);
            draw_centered(tb->close_glyph, close_hot ? th->text : dim, &cb);
        }
    }
    SDL_SetRenderClipRect(r, NULL);

    /* "+" right after the last tab (or at the end when the row scrolls). */
    const float end = SDL_min(rect->x + total - tb->scroll, rect->x + avail);
    const float pb = SDL_roundf(26 * s);
    tb->plus = (SDL_FRect){end + SDL_floorf((plus_w - pb) * 0.5f), rect->y + SDL_floorf((tab_h - pb) * 0.5f), pb, pb};
    if (tb->hover_part == TABPART_PLUS) fill(r, th->text, 0x18, &tb->plus);
    draw_centered(tb->plus_glyph, tb->hover_part == TABPART_PLUS ? th->text : dim, &tb->plus);
}

int tabbar_hit(const TabBar *tb, float x, float y, int *tab)
{
    *tab = -1;
    if (!in_frect(&tb->area, x, y)) return TABPART_NONE;
    if (in_frect(&tb->plus, x, y)) return TABPART_PLUS;
    if (x >= tb->tabs_end) return TABPART_NONE; /* under the "+" column */
    for (int i = 0; i < tb->count; ++i) {
        const SDL_FRect *rc = &tb->rects[i];
        if (x >= rc->x && x < rc->x + rc->w && y >= rc->y && y < tb->area.y + tb->area.h) {
            *tab = i;
            return in_frect(&tb->close[i], x, y) ? TABPART_CLOSE : TABPART_TAB;
        }
    }
    return TABPART_NONE;
}

int tabbar_slot_at(const TabBar *tb, float x)
{
    if (tb->count == 0) return -1;
    if (x < tb->rects[0].x) return 0;
    for (int i = 0; i < tb->count; ++i) {
        if (x < tb->rects[i].x + tb->rects[i].w) return i;
    }
    return tb->count - 1;
}

bool tabbar_set_hover(TabBar *tb, int tab, int part)
{
    if (part == TABPART_NONE || part == TABPART_PLUS) tab = -1;
    if (tab == tb->hover && part == tb->hover_part) return false;
    tb->hover = tab;
    tb->hover_part = part;
    return true;
}

void tabbar_scroll_by(TabBar *tb, float dx)
{
    tb->scroll += dx; /* clamped at the next draw */
    if (tb->scroll < 0) tb->scroll = 0;
}
