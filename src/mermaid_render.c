/* Mermaid diagrams in the preview: parse, lay out and draw with SDL; see
 * mermaid_render.h. Shapes and lines are triangles (SDL_RenderGeometry)
 * with a one-pixel feathered edge for anti-aliasing; text goes through
 * mdv's text engine like the rest of the preview. */
#include "mermaid_render.h"
#include "mermaid_parse.h"
#include "mermaid_layout.h"
#include "fonts.h"
#include "text.h"

struct MermaidDiagram {
    MermaidDoc *doc;
    MermaidScene scene;
    float scale;              /* of the scene; 0 = not laid out */
    bool laid_ok;
    TTF_Text **texts;         /* per prim, created on first draw */
    int text_count;
    /* Triangles of the scene at (0, 0), rebuilt when the colours change. */
    SDL_Vertex *verts;
    int *idx;
    int nverts, nidx, verts_cap, idx_cap;
    uint32_t built_for;       /* hash of the colours the triangles have */
    SDL_Vertex *moved;        /* verts offset to where they are drawn */
    int moved_cap;
};

bool mermaid_is_lang(const char *lang, size_t len)
{
    /* the first word of the info string: ```mermaid title="x" */
    size_t n = 0;
    while (n < len && lang[n] != ' ' && lang[n] != '\t' && lang[n] != '{') ++n;
    return n == 7 && SDL_strncasecmp(lang, "mermaid", 7) == 0;
}

MermaidDiagram *mermaid_diagram_create(const char *src, size_t len)
{
    MermaidDoc *doc = mermaid_parse(src, len);
    if (!doc) return NULL;
    MermaidDiagram *d = SDL_calloc(1, sizeof *d);
    if (!d) { mermaid_doc_free(doc); return NULL; }
    d->doc = doc;
    return d;
}

static void free_texts(MermaidDiagram *d)
{
    for (int i = 0; i < d->text_count; ++i) {
        if (d->texts[i]) TTF_DestroyText(d->texts[i]);
    }
    SDL_free(d->texts);
    d->texts = NULL;
    d->text_count = 0;
}

void mermaid_diagram_destroy(MermaidDiagram *d)
{
    if (!d) return;
    free_texts(d);
    mermaid_scene_free(&d->scene);
    mermaid_doc_free(d->doc);
    SDL_free(d->verts);
    SDL_free(d->idx);
    SDL_free(d->moved);
    SDL_free(d);
}

/* ------------------------------------------------------------- layout -- */

/* The diagram's text faces: regular, bold, italic and bold italic, each
 * at the body size and a smaller one for <small>. */
static FontFace face_of(uint8_t style)
{
    switch (style & (MERMAID_TXT_BOLD | MERMAID_TXT_ITALIC)) {
    case MERMAID_TXT_BOLD: return FONT_BOLD;
    case MERMAID_TXT_ITALIC: return FONT_ITALIC;
    case MERMAID_TXT_BOLD | MERMAID_TXT_ITALIC: return FONT_BOLD_ITALIC;
    default: return FONT_REGULAR;
    }
}

static float font_px(float scale)
{
    /* The body text size: those fonts are open already. */
    return SDL_roundf(16.0f * scale);
}

static float small_px(float px)
{
    return SDL_roundf(px * 0.82f);
}

static TTF_Font *style_font(TTF_Font **cache, uint8_t style, float px)
{
    const int k = style & 7;
    if (!cache[k]) cache[k] = fonts_doc(face_of(style), style & MERMAID_TXT_SMALL ? small_px(px) : px);
    if (!cache[k] && (style & 3)) return style_font(cache, (uint8_t)(style & MERMAID_TXT_SMALL), px);
    return cache[k];
}

typedef struct Fonts {
    TTF_Font *f[8];
    float px;
} Fonts;

static float measure(void *ctx, const char *s, size_t n, uint8_t style)
{
    Fonts *f = ctx;
    TTF_Font *font = style_font(f->f, style, f->px);
    int w = 0, h = 0;
    if (n && font) TTF_GetStringSize(font, s, n, &w, &h);
    return (float)w;
}

bool mermaid_diagram_layout(MermaidDiagram *d, float scale, float *w, float *h)
{
    if (d->scale != scale) {
        free_texts(d);
        mermaid_scene_free(&d->scene);
        d->built_for = 0;
        d->nverts = d->nidx = 0;
        const float px = font_px(scale);
        Fonts f;
        SDL_zero(f);
        f.px = px;
        TTF_Font *regular = style_font(f.f, 0, px), *small = style_font(f.f, MERMAID_TXT_SMALL, px);
        d->laid_ok = false;
        if (regular) {
            const float lh = (float)TTF_GetFontLineSkip(regular);
            MermaidMetrics m = {&f, measure, lh, small ? (float)TTF_GetFontLineSkip(small) : lh, px, scale};
            d->laid_ok = mermaid_layout(d->doc, &m, &d->scene) && d->scene.prims.n > 0;
        }
        d->scale = scale;
        if (d->laid_ok) {
            d->texts = SDL_calloc((size_t)d->scene.prims.n, sizeof(TTF_Text *));
            d->text_count = d->texts ? d->scene.prims.n : 0;
        }
    } else {
        /* Laid out before at this scale: its texts keep their fonts, so
         * mark them used (fonts.h, fonts_doc). A text whose font was freed
         * anyway is made again when drawn. */
        for (int i = 0; i < d->text_count; ++i) {
            if (!d->texts[i]) continue;
            TTF_Font *font = TTF_GetTextFont(d->texts[i]);
            if (font) {
                fonts_touch(font);
            } else {
                TTF_DestroyText(d->texts[i]);
                d->texts[i] = NULL;
            }
        }
    }
    *w = d->scene.w;
    *h = d->scene.h;
    return d->laid_ok;
}

/* ------------------------------------------------------------ colours -- */

static SDL_Color mix(SDL_Color a, SDL_Color b, float t)
{
    /* t of a, the rest b */
    return (SDL_Color){(Uint8)(a.r * t + b.r * (1 - t) + 0.5f), (Uint8)(a.g * t + b.g * (1 - t) + 0.5f),
                       (Uint8)(a.b * t + b.b * (1 - t) + 0.5f), 0xFF};
}

static SDL_Color resolve(const Theme *th, MermaidPaint p)
{
    const SDL_Color bg = th->block_bg;
    const SDL_Color blue = th->syntax[HL_FUNCTION], yellow = th->syntax[HL_TYPE];
    switch ((MermaidRole)p.role) {
    case MERMAID_CUSTOM:
        return (SDL_Color){(Uint8)(p.rgba >> 24), (Uint8)(p.rgba >> 16), (Uint8)(p.rgba >> 8), (Uint8)p.rgba};
    case MERMAID_NODE_FILL: return mix(blue, bg, 0.16f);
    case MERMAID_NODE_STROKE: return mix(blue, bg, 0.85f);
    case MERMAID_TEXT: return th->block_text;
    case MERMAID_LINE: return mix(th->block_text, bg, 0.7f);
    case MERMAID_CLUSTER_FILL: return mix(yellow, bg, 0.07f);
    case MERMAID_CLUSTER_STROKE: return mix(yellow, bg, 0.55f);
    case MERMAID_NOTE_FILL: return mix(yellow, bg, 0.2f);
    case MERMAID_NOTE_STROKE: return mix(yellow, bg, 0.7f);
    case MERMAID_LABEL_BG: { SDL_Color c = bg; c.a = 0xE6; return c; }
    case MERMAID_ACTIVATION_FILL: return th->block_button;
    case MERMAID_FRAME_STROKE: return th->block_label;
    case MERMAID_FRAME_LABEL: return th->block_button;
    case MERMAID_BG: return bg;
    case MERMAID_GRID: return mix(th->block_text, bg, 0.16f);
    case MERMAID_TASK_FILL: return mix(blue, bg, 0.45f);
    case MERMAID_TASK_STROKE: return mix(blue, bg, 0.9f);
    case MERMAID_DONE_FILL: return mix(th->block_text, bg, 0.22f);
    case MERMAID_DONE_STROKE: return mix(th->block_text, bg, 0.5f);
    case MERMAID_ACTIVE_FILL: return mix(blue, bg, 0.2f);
    case MERMAID_CRIT_FILL: return mix(th->syntax[HL_VARIABLE_BUILTIN], bg, 0.45f);
    case MERMAID_CRIT_STROKE: return mix(th->syntax[HL_VARIABLE_BUILTIN], bg, 0.9f);
    default: return (SDL_Color){0, 0, 0, 0};
    }
}

/* ---------------------------------------------------------- triangles -- */

typedef struct Geo {
    MermaidDiagram *d;
    float s;
    bool aa;                  /* feathered edges; off for the software renderer,
                                 whose triangles snap to half pixels */
    SDL_Color bg;             /* inside hollow arrow heads */
} Geo;

static int vert(Geo *g, float x, float y, SDL_FColor c)
{
    MermaidDiagram *d = g->d;
    d->verts = mermaid_grow(d->verts, &d->verts_cap, d->nverts + 1, sizeof(SDL_Vertex));
    d->verts[d->nverts] = (SDL_Vertex){{x, y}, c, {0, 0}};
    return d->nverts++;
}

static void tri(Geo *g, int a, int b, int c)
{
    MermaidDiagram *d = g->d;
    d->idx = mermaid_grow(d->idx, &d->idx_cap, d->nidx + 3, sizeof(int));
    d->idx[d->nidx++] = a;
    d->idx[d->nidx++] = b;
    d->idx[d->nidx++] = c;
}

static void quad(Geo *g, int a, int b, int c, int dd)
{
    tri(g, a, b, c);
    tri(g, a, c, dd);
}

static SDL_FColor fcolor(SDL_Color c, float alpha)
{
    return (SDL_FColor){c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f * alpha};
}

/* Drops points closer than a tenth of a pixel to the previous one. */
static int dedupe(float *p, int n, bool closed)
{
    int k = 0;
    for (int i = 0; i < n; ++i) {
        if (k > 0 && SDL_fabsf(p[2 * i] - p[2 * (k - 1)]) < 0.1f && SDL_fabsf(p[2 * i + 1] - p[2 * (k - 1) + 1]) < 0.1f) continue;
        p[2 * k] = p[2 * i], p[2 * k + 1] = p[2 * i + 1];
        ++k;
    }
    if (closed && k > 2 && SDL_fabsf(p[0] - p[2 * (k - 1)]) < 0.1f && SDL_fabsf(p[1] - p[2 * (k - 1) + 1]) < 0.1f) --k;
    return k;
}

/* Drops points that lie on the line between their neighbours (B-spline
 * samples on straight stretches): fewer, longer segments. */
static int simplify(float *p, int n)
{
    if (n < 3) return n;
    int k = 1;
    for (int i = 1; i < n - 1; ++i) {
        const float ax = p[2 * (k - 1)], ay = p[2 * (k - 1) + 1];
        const float bx = p[2 * (i + 1)], by = p[2 * (i + 1) + 1];
        const float px = p[2 * i], py = p[2 * i + 1];
        const float dx = bx - ax, dy = by - ay, len = SDL_sqrtf(dx * dx + dy * dy);
        const float dist = len > 1e-6f ? SDL_fabsf((px - ax) * dy - (py - ay) * dx) / len : 0;
        if (dist < 0.15f) continue;
        p[2 * k] = px, p[2 * k + 1] = py;
        ++k;
    }
    p[2 * k] = p[2 * (n - 1)], p[2 * k + 1] = p[2 * (n - 1) + 1];
    return k + 1;
}

/* Mitred normal at point i of a polyline (unit length times the mitre). */
static void normal_at(const float *p, int n, bool closed, int i, float *nx, float *ny)
{
    float dx0, dy0, dx1, dy1;
    int prev = i - 1, next = i + 1;
    if (closed) prev = (i + n - 1) % n, next = (i + 1) % n;
    if (prev >= 0) {
        dx0 = p[2 * i] - p[2 * prev], dy0 = p[2 * i + 1] - p[2 * prev + 1];
    } else {
        dx0 = p[2 * next] - p[2 * i], dy0 = p[2 * next + 1] - p[2 * i + 1];
    }
    if (next < n) {
        dx1 = p[2 * next] - p[2 * i], dy1 = p[2 * next + 1] - p[2 * i + 1];
    } else {
        dx1 = dx0, dy1 = dy0;
    }
    float l0 = SDL_sqrtf(dx0 * dx0 + dy0 * dy0), l1 = SDL_sqrtf(dx1 * dx1 + dy1 * dy1);
    if (l0 < 1e-6f) l0 = 1;
    if (l1 < 1e-6f) l1 = 1;
    dx0 /= l0, dy0 /= l0, dx1 /= l1, dy1 /= l1;
    float tx = dx0 + dx1, ty = dy0 + dy1;
    float tl = SDL_sqrtf(tx * tx + ty * ty);
    if (tl < 1e-6f) tx = dx1, ty = dy1, tl = 1;
    tx /= tl, ty /= tl;
    /* normal of the averaged direction, lengthened to keep the width */
    float mx = -ty, my = tx;
    float dot = mx * -dy0 + my * dx0;
    float scale = dot > 0.5f ? 1.0f / dot : 2.0f;
    *nx = mx * scale;
    *ny = my * scale;
}

static void stroke_poly(Geo *g, float *p, int n, bool closed, float width, SDL_Color color)
{
    n = dedupe(p, n, closed);
    if (!closed) n = simplify(p, n);
    if (n < 2 || color.a == 0) return;
    float alpha = 1;
    if (width < 1) alpha = width, width = 1;
    float hw = width * 0.5f - 0.5f, fe = hw + 1.0f;
    if (!g->aa) hw = fe = SDL_max(width * 0.5f, 0.5f);
    const SDL_FColor in = fcolor(color, alpha), out = fcolor(color, g->aa ? 0 : alpha);
    int base = g->d->nverts;
    for (int i = 0; i < n; ++i) {
        float nx, ny;
        normal_at(p, n, closed, i, &nx, &ny);
        const float x = p[2 * i], y = p[2 * i + 1];
        vert(g, x + nx * fe, y + ny * fe, out);
        vert(g, x + nx * hw, y + ny * hw, in);
        vert(g, x - nx * hw, y - ny * hw, in);
        vert(g, x - nx * fe, y - ny * fe, out);
    }
    const int segs = closed ? n : n - 1;
    for (int i = 0; i < segs; ++i) {
        int a = base + 4 * i, b = base + 4 * ((i + 1) % n);
        if (!g->aa) { quad(g, a, b, b + 3, a + 3); continue; }
        quad(g, a, b, b + 1, a + 1);
        if (hw > 0) quad(g, a + 1, b + 1, b + 2, a + 2);
        quad(g, a + 2, b + 2, b + 3, a + 3);
    }
}

/* Dashes along a polyline, each stroked on its own. */
static void stroke_dashed(Geo *g, const float *p, int n, bool closed, float width, SDL_Color color)
{
    const float dash = SDL_max(5 * g->s, 2 * width), gap = SDL_max(4 * g->s, 1.6f * width);
    float buf[2 * 64];
    int bn = 0;
    bool on = true;
    float left = dash;
    const int segs = closed ? n : n - 1;
    if (n > 0) buf[0] = p[0], buf[1] = p[1], bn = 1;
    for (int i = 0; i < segs; ++i) {
        float x0 = p[2 * i], y0 = p[2 * i + 1];
        const float x1 = p[2 * ((i + 1) % n)], y1 = p[2 * ((i + 1) % n) + 1];
        float len = SDL_sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
        while (len > 0) {
            float step = SDL_min(len, left);
            float t = len > 0 ? step / len : 0;
            float x = x0 + (x1 - x0) * t, y = y0 + (y1 - y0) * t;
            if (on && bn < 64) buf[2 * bn] = x, buf[2 * bn + 1] = y, ++bn;
            x0 = x, y0 = y;
            len -= step;
            left -= step;
            if (left <= 1e-4f) {
                if (on) { stroke_poly(g, buf, bn, false, width, color); bn = 0; }
                on = !on;
                left = on ? dash : gap;
                if (on) buf[0] = x, buf[1] = y, bn = 1;
            }
        }
    }
    if (on && bn > 1) stroke_poly(g, buf, bn, false, width, color);
}

static void stroke_any(Geo *g, float *p, int n, bool closed, bool dashed, float width, SDL_Color c)
{
    if (dashed) stroke_dashed(g, p, n, closed, width, c);
    else stroke_poly(g, p, n, closed, width, c);
}

/* A star-shaped polygon (every shape here is) with a feathered edge. */
static void fill_poly(Geo *g, float *p, int n, SDL_Color color)
{
    n = dedupe(p, n, true);
    if (n < 3 || color.a == 0) return;
    float cx = 0, cy = 0;
    for (int i = 0; i < n; ++i) cx += p[2 * i], cy += p[2 * i + 1];
    cx /= (float)n, cy /= (float)n;
    /* SDL's software renderer takes two triangles with an axis-aligned
     * right angle for a rectangle (a diamond's fan has them): nudge the
     * centre off the axes. */
    cx += 0.13f, cy += 0.07f;
    const SDL_FColor in = fcolor(color, 1), out = fcolor(color, 0);
    const int centre = vert(g, cx, cy, in);
    const int base = g->d->nverts;
    for (int i = 0; i < n; ++i) {
        float nx, ny;
        normal_at(p, n, true, i, &nx, &ny);
        const float x = p[2 * i], y = p[2 * i + 1];
        if (nx * (x - cx) + ny * (y - cy) < 0) nx = -nx, ny = -ny;
        const float f = g->aa ? 0.5f : 0.0f;
        vert(g, x - nx * f, y - ny * f, in);
        vert(g, x + nx * f, y + ny * f, g->aa ? out : in);
    }
    for (int i = 0; i < n; ++i) {
        int a = base + 2 * i, b = base + 2 * ((i + 1) % n);
        tri(g, centre, a, b);
        if (g->aa) quad(g, a, b, b + 1, a + 1);
    }
}

static void ellipse(float cx, float cy, float rx, float ry, float a0, float a1, int seg, float *out)
{
    for (int i = 0; i <= seg; ++i) {
        float a = a0 + (a1 - a0) * (float)i / (float)seg;
        out[2 * i] = cx + rx * SDL_cosf(a);
        out[2 * i + 1] = cy + ry * SDL_sinf(a);
    }
}

/* Arrow heads; returns how far the line should stop short of the tip. */
static float head(Geo *g, MermaidHead h, float tx, float ty, float dx, float dy, float width, SDL_Color c)
{
    const float s = g->s;
    const float px = -dy, py = dx;
    switch (h) {
    case MERMAID_HEAD_ARROW: {
        const float len = 9 * s + width, half = 4.5f * s + width * 0.5f;
        float tr[6] = {tx, ty, tx - dx * len + px * half, ty - dy * len + py * half,
                       tx - dx * len - px * half, ty - dy * len - py * half};
        fill_poly(g, tr, 3, c);
        return len * 0.8f;
    }
    case MERMAID_HEAD_OPEN: {
        const float len = 9 * s, half = 5 * s;
        float v[6] = {tx - dx * len + px * half, ty - dy * len + py * half, tx, ty,
                      tx - dx * len - px * half, ty - dy * len - py * half};
        stroke_poly(g, v, 3, false, width, c);
        return 0;
    }
    case MERMAID_HEAD_CIRCLE: {
        const float r = 4 * s;
        float v[2 * 24];
        ellipse(tx - dx * r, ty - dy * r, r, r, 0, 2 * SDL_PI_F * 23 / 24, 23, v);
        fill_poly(g, v, 24, c);
        return r;
    }
    case MERMAID_HEAD_TRIANGLE: {
        const float len = 13 * s, half = 7 * s;
        float tr[6] = {tx, ty, tx - dx * len + px * half, ty - dy * len + py * half,
                       tx - dx * len - px * half, ty - dy * len - py * half};
        fill_poly(g, tr, 3, g->bg);
        float o[6] = {tx, ty, tx - dx * len + px * half, ty - dy * len + py * half,
                      tx - dx * len - px * half, ty - dy * len - py * half};
        stroke_poly(g, o, 3, true, width, c);
        return len;
    }
    case MERMAID_HEAD_DIAMOND:
    case MERMAID_HEAD_DIAMOND_OPEN: {
        const float len = 16 * s, half = 5.5f * s;
        const float mx = tx - dx * len * 0.5f, my = ty - dy * len * 0.5f;
        float v[8] = {tx, ty, mx + px * half, my + py * half, tx - dx * len, ty - dy * len, mx - px * half, my - py * half};
        fill_poly(g, v, 4, h == MERMAID_HEAD_DIAMOND ? c : g->bg);
        float o[8];
        SDL_memcpy(o, v, sizeof o);
        if (h == MERMAID_HEAD_DIAMOND_OPEN) stroke_poly(g, o, 4, true, width, c);
        return len;
    }
    case MERMAID_HEAD_CROSS: {
        const float r = 4.5f * s, cx = tx - dx * r, cy = ty - dy * r;
        float a[4] = {cx - (dx + px) * r, cy - (dy + py) * r, cx + (dx + px) * r, cy + (dy + py) * r};
        float b[4] = {cx - (dx - px) * r, cy - (dy - py) * r, cx + (dx - px) * r, cy + (dy - py) * r};
        stroke_poly(g, a, 2, false, 1.5f * s, c);
        stroke_poly(g, b, 2, false, 1.5f * s, c);
        return r;
    }
    default:
        return 0;
    }
}

/* Direction into the end point of a path (looking back ~6 px). */
static void end_dir(const float *p, int n, bool at_start, float *dx, float *dy, float back)
{
    const int i0 = at_start ? 0 : n - 1, step = at_start ? 1 : -1;
    const float x = p[2 * i0], y = p[2 * i0 + 1];
    float ux = 0, uy = 1;
    for (int i = i0 + step; i >= 0 && i < n; i += step) {
        float ddx = x - p[2 * i], ddy = y - p[2 * i + 1];
        float l = SDL_sqrtf(ddx * ddx + ddy * ddy);
        if (l > 1e-3f) ux = ddx / l, uy = ddy / l;
        if (l >= back) break;
    }
    *dx = ux, *dy = uy;
}

/* Shortens a path's end by `cut` pixels. */
static int cut_end(float *p, int n, bool at_start, float cut)
{
    if (cut <= 0 || n < 2) return n;
    if (at_start) {
        /* reverse, cut the end, reverse back */
        for (int i = 0; i < n / 2; ++i) {
            float tx = p[2 * i], ty = p[2 * i + 1];
            p[2 * i] = p[2 * (n - 1 - i)], p[2 * i + 1] = p[2 * (n - 1 - i) + 1];
            p[2 * (n - 1 - i)] = tx, p[2 * (n - 1 - i) + 1] = ty;
        }
    }
    while (n >= 2) {
        float x0 = p[2 * (n - 2)], y0 = p[2 * (n - 2) + 1], x1 = p[2 * (n - 1)], y1 = p[2 * (n - 1) + 1];
        float l = SDL_sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
        if (l > cut || n == 2) {
            float t = l > 0 ? SDL_max(0.0f, (l - cut) / l) : 0;
            p[2 * (n - 1)] = x0 + (x1 - x0) * t;
            p[2 * (n - 1) + 1] = y0 + (y1 - y0) * t;
            break;
        }
        cut -= l;
        --n;
    }
    if (at_start) {
        for (int i = 0; i < n / 2; ++i) {
            float tx = p[2 * i], ty = p[2 * i + 1];
            p[2 * i] = p[2 * (n - 1 - i)], p[2 * i + 1] = p[2 * (n - 1 - i) + 1];
            p[2 * (n - 1 - i)] = tx, p[2 * (n - 1 - i) + 1] = ty;
        }
    }
    return n;
}

static void build(MermaidDiagram *d, const Theme *th, bool aa)
{
    Geo g = {d, d->scale, aa, th->block_bg};
    d->nverts = d->nidx = 0;
    const MermaidScene *sc = &d->scene;
    const float s = d->scale;
    float poly[2 * 160];
    for (int i = 0; i < sc->prims.n; ++i) {
        const MermaidPrim *p = &sc->prims.v[i];
        const SDL_Color fill = resolve(th, p->fill), stroke = resolve(th, p->stroke);
        if (p->kind == MERMAID_PRIM_SHAPE) {
            int n = mermaid_shape_outline((MermaidShape)p->shape, p->x, p->y, p->w, p->h, s, poly, 160);
            if (p->fill.role != MERMAID_NONE) fill_poly(&g, poly, n, fill);
            if (p->stroke.role == MERMAID_NONE) continue;
            n = mermaid_shape_outline((MermaidShape)p->shape, p->x, p->y, p->w, p->h, s, poly, 160);
            stroke_any(&g, poly, n, true, p->dashed, p->stroke_w, stroke);
            if (p->shape == MERMAID_SUBROUTINE) {
                const float in = 8 * s;
                float l[4] = {p->x + in, p->y, p->x + in, p->y + p->h};
                float r[4] = {p->x + p->w - in, p->y, p->x + p->w - in, p->y + p->h};
                stroke_poly(&g, l, 2, false, p->stroke_w, stroke);
                stroke_poly(&g, r, 2, false, p->stroke_w, stroke);
            } else if (p->shape == MERMAID_CYLINDER) {
                const float ry = SDL_clamp(p->w * 0.07f, 4 * s, SDL_min(10 * s, p->h * 0.2f));
                float arc[2 * 21];
                ellipse(p->x + p->w * 0.5f, p->y + ry, p->w * 0.5f, ry, 0, SDL_PI_F, 20, arc);
                stroke_poly(&g, arc, 21, false, p->stroke_w, stroke);
            } else if (p->shape == MERMAID_DCIRCLE) {
                const float in = 5 * s;
                n = mermaid_shape_outline(MERMAID_CIRCLE, p->x + in, p->y + in, p->w - 2 * in, p->h - 2 * in, s, poly, 160);
                stroke_poly(&g, poly, n, true, p->stroke_w, stroke);
            }
        } else if (p->kind == MERMAID_PRIM_PATH) {
            int n = SDL_min(p->npts, 160);
            if (n < 2) continue;
            SDL_memcpy(poly, sc->pts.v + 2 * p->first_pt, sizeof(float) * 2 * (size_t)n);
            n = dedupe(poly, n, p->closed);
            if (p->closed) {
                if (p->fill.role != MERMAID_NONE) fill_poly(&g, poly, n, fill);
                SDL_memcpy(poly, sc->pts.v + 2 * p->first_pt, sizeof(float) * 2 * (size_t)SDL_min(p->npts, 160));
                n = dedupe(poly, SDL_min(p->npts, 160), true);
                if (p->stroke.role != MERMAID_NONE) stroke_any(&g, poly, n, true, p->dashed, p->stroke_w, stroke);
                continue;
            }
            if (p->stroke.role == MERMAID_NONE || n < 2) continue;
            for (int end = 0; end < 2; ++end) {
                const MermaidHead h = (MermaidHead)(end ? p->head1 : p->head0);
                if (h == MERMAID_HEAD_NONE) continue;
                float dx = 0, dy = 1;
                end_dir(poly, n, end == 0, &dx, &dy, 6 * s);
                const int i0 = end ? n - 1 : 0;
                float cut = head(&g, h, poly[2 * i0], poly[2 * i0 + 1], dx, dy, p->stroke_w, stroke);
                n = cut_end(poly, n, end == 0, cut);
            }
            stroke_any(&g, poly, n, false, p->dashed, p->stroke_w, stroke);
        }
    }
}

static uint32_t theme_hash(const Theme *th)
{
    const SDL_Color c[] = {th->block_bg, th->block_text, th->block_label, th->block_button,
                           th->syntax[HL_FUNCTION], th->syntax[HL_TYPE]};
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < SDL_arraysize(c); ++i) {
        h = (h ^ c[i].r) * 16777619u;
        h = (h ^ c[i].g) * 16777619u;
        h = (h ^ c[i].b) * 16777619u;
        h = (h ^ c[i].a) * 16777619u;
    }
    return h | 1;
}

void mermaid_diagram_draw(MermaidDiagram *d, SDL_Renderer *r, TTF_TextEngine *engine, const Theme *th, float x, float y)
{
    if (!d || !d->laid_ok) return;
    x = SDL_roundf(x);
    y = SDL_roundf(y);
    const char *rname = SDL_GetRendererName(r);
    const bool aa = !rname || SDL_strcmp(rname, SDL_SOFTWARE_RENDERER) != 0;
    const uint32_t h = theme_hash(th) ^ (aa ? 0x5bd1e995u : 0);
    if (d->built_for != h) {
        build(d, th, aa);
        d->built_for = h;
    }
    if (d->nidx) {
        d->moved = mermaid_grow(d->moved, &d->moved_cap, d->nverts, sizeof(SDL_Vertex));
        for (int i = 0; i < d->nverts; ++i) {
            d->moved[i] = d->verts[i];
            d->moved[i].position.x += x;
            d->moved[i].position.y += y;
        }
        SDL_RenderGeometry(r, NULL, d->moved, d->nverts, d->idx, d->nidx);
    }
    /* Text on top. */
    const MermaidScene *sc = &d->scene;
    TTF_Font *fonts[8] = {0};
    for (int i = 0; i < sc->prims.n && i < d->text_count; ++i) {
        const MermaidPrim *p = &sc->prims.v[i];
        if (p->kind != MERMAID_PRIM_TEXT || !p->len) continue;
        if (!d->texts[i]) {
            TTF_Font *font = style_font(fonts, p->style, sc->font_px);
            if (!font) continue;
            d->texts[i] = TTF_CreateText(engine, font, p->text, p->len);
            if (!d->texts[i]) continue;
        }
        const SDL_Color c = resolve(th, p->fill);
        TTF_SetTextColor(d->texts[i], c.r, c.g, c.b, c.a);
        int tw = 0, tht = 0;
        TTF_GetTextSize(d->texts[i], &tw, &tht);
        const float tx = p->center ? p->x - (float)tw * 0.5f : p->x;
        mdv_text_draw(d->texts[i], SDL_roundf(x + tx), SDL_roundf(y + p->y));
    }
}
