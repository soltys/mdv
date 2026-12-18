/* Drawing the preview: paragraphs, tables, code block buttons, the scroll
 * bar, whole-document pictures; what is under the mouse. */
#include "view.h"
#include "view_internal.h"
#include "diagram.h"
#include "fonts.h"
#include "mermaid_render.h"
#include "text.h"
#include "texmath.h"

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
        float y0 = view_item_top(it);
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
    if (v->doc && !v->doc->error) view_layout_until(v, v->item_count, 0);
}

float view_natural_width(float scale)
{
    return (MAX_WIDTH + 2 * MARGIN) * scale;
}

SDL_Surface *view_render_surface(View *v, SDL_Renderer *r, const char **error)
{
    *error = NULL;
    if (!v->doc || v->doc->error || v->doc->block_count == 0) { *error = "Nothing to render"; return NULL; }
    view_layout_until(v, v->item_count, 0);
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
        if (dy < view_item_top(it)) break;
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
    view_relayout_anchored(v, 1.0f);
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
        float y0 = view_item_top(it);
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

