/* Mermaid layout: MermaidDoc -> MermaidScene; see mermaid_layout.h.
 *
 * Flowcharts use the classic layered (Sugiyama) steps, like dagre which
 * Mermaid itself uses: break cycles, assign ranks (every edge spans two
 * ranks so its label gets a rank of its own), add dummy nodes along long
 * edges, order each rank by barycenters to cut crossings, place nodes with
 * an isotonic regression per rank (as close to their neighbours as the
 * spacing allows), then route edges through the dummies as B-splines. */
#include "mermaid_layout.h"

#include <SDL3/SDL_stdinc.h>

void mermaid_scene_free(MermaidScene *s)
{
    SDL_free(s->prims.v);
    SDL_free(s->pts.v);
    SDL_zerop(s);
}

/* -------------------------------------------------------------- shapes -- */

static int ellipse_pts(float cx, float cy, float rx, float ry, float a0, float a1, int seg, float *pts, int n, int max)
{
    for (int i = 0; i <= seg && n < max; ++i) {
        float a = a0 + (a1 - a0) * (float)i / (float)seg;
        pts[2 * n] = cx + rx * SDL_cosf(a);
        pts[2 * n + 1] = cy + ry * SDL_sinf(a);
        ++n;
    }
    return n;
}

static float cyl_ry(float w, float h, float s)
{
    return SDL_clamp(w * 0.07f, 4 * s, SDL_min(10 * s, h * 0.2f));
}

int mermaid_shape_outline(MermaidShape shape, float x, float y, float w, float h, float s, float *pts, int max)
{
    const float pi = SDL_PI_F;
    int n = 0;
#define PT(px, py) do { if (n < max) { pts[2 * n] = (px); pts[2 * n + 1] = (py); ++n; } } while (0)
    switch (shape) {
    case MERMAID_ROUND: {
        float r = SDL_min(6 * s, SDL_min(w, h) * 0.3f);
        n = ellipse_pts(x + w - r, y + r, r, r, -pi * 0.5f, 0, 6, pts, n, max);
        n = ellipse_pts(x + w - r, y + h - r, r, r, 0, pi * 0.5f, 6, pts, n, max);
        n = ellipse_pts(x + r, y + h - r, r, r, pi * 0.5f, pi, 6, pts, n, max);
        n = ellipse_pts(x + r, y + r, r, r, pi, pi * 1.5f, 6, pts, n, max);
        break;
    }
    case MERMAID_STADIUM: {
        float r = h * 0.5f;
        n = ellipse_pts(x + w - r, y + r, r, r, -pi * 0.5f, pi * 0.5f, 16, pts, n, max);
        n = ellipse_pts(x + r, y + r, r, r, pi * 0.5f, pi * 1.5f, 16, pts, n, max);
        break;
    }
    case MERMAID_CYLINDER: {
        float ry = cyl_ry(w, h, s), rx = w * 0.5f;
        n = ellipse_pts(x + rx, y + ry, rx, ry, pi, 2 * pi, 20, pts, n, max);
        n = ellipse_pts(x + rx, y + h - ry, rx, ry, 0, pi, 20, pts, n, max);
        break;
    }
    case MERMAID_CIRCLE:
    case MERMAID_DCIRCLE:
    case MERMAID_ELLIPSE:
        n = ellipse_pts(x + w * 0.5f, y + h * 0.5f, w * 0.5f, h * 0.5f, 0, 2 * pi * 47 / 48, 47, pts, n, max);
        break;
    case MERMAID_ASYM:
        PT(x, y); PT(x + w, y); PT(x + w, y + h); PT(x, y + h); PT(x + h * 0.25f, y + h * 0.5f);
        break;
    case MERMAID_DIAMOND:
        PT(x + w * 0.5f, y); PT(x + w, y + h * 0.5f); PT(x + w * 0.5f, y + h); PT(x, y + h * 0.5f);
        break;
    case MERMAID_HEXAGON: {
        float m = h * 0.25f;
        PT(x + m, y); PT(x + w - m, y); PT(x + w, y + h * 0.5f); PT(x + w - m, y + h); PT(x + m, y + h); PT(x, y + h * 0.5f);
        break;
    }
    case MERMAID_LEAN_R: {
        float o = h * 0.3f;
        PT(x + o, y); PT(x + w, y); PT(x + w - o, y + h); PT(x, y + h);
        break;
    }
    case MERMAID_LEAN_L: {
        float o = h * 0.3f;
        PT(x, y); PT(x + w - o, y); PT(x + w, y + h); PT(x + o, y + h);
        break;
    }
    case MERMAID_TRAP: {
        float o = h * 0.3f;
        PT(x + o, y); PT(x + w - o, y); PT(x + w, y + h); PT(x, y + h);
        break;
    }
    case MERMAID_TRAP_ALT: {
        float o = h * 0.3f;
        PT(x, y); PT(x + w, y); PT(x + w - o, y + h); PT(x + o, y + h);
        break;
    }
    default:
        PT(x, y); PT(x + w, y); PT(x + w, y + h); PT(x, y + h);
        break;
    }
#undef PT
    return n;
}

/* ------------------------------------------------------------- builder -- */

enum { LAYER_BACK, LAYER_EDGES, LAYER_NODES, LAYER_FRONT, LAYER_COUNT };

typedef struct Builder {
    const MermaidMetrics *m;
    MermaidScene *sc;
    MERMAID_VEC(MermaidPrim) layer[LAYER_COUNT];
    float s;
} Builder;

static MermaidPrim *add_prim(Builder *b, int layer, MermaidPrimKind kind)
{
    MermaidPrim *p = MERMAID_PUSH(b->layer[layer]);
    SDL_zerop(p);
    p->kind = (uint8_t)kind;
    p->stroke_w = b->s;
    return p;
}

static int add_pt(Builder *b, float x, float y)
{
    *MERMAID_PUSH(b->sc->pts) = x;
    *MERMAID_PUSH(b->sc->pts) = y;
    return b->sc->pts.n / 2 - 1;
}

static MermaidPaint role(MermaidRole r) { return (MermaidPaint){(uint8_t)r, 0}; }
static MermaidPaint custom(uint32_t rgba) { return (MermaidPaint){MERMAID_CUSTOM, rgba}; }

static MermaidPrim *add_rect(Builder *b, int layer, float x, float y, float w, float h, MermaidRole fill, MermaidRole stroke)
{
    MermaidPrim *p = add_prim(b, layer, MERMAID_PRIM_SHAPE);
    p->shape = MERMAID_RECT;
    p->x = x, p->y = y, p->w = w, p->h = h;
    p->fill = role(fill);
    p->stroke = role(stroke);
    return p;
}

static MermaidPrim *add_line(Builder *b, int layer, float x0, float y0, float x1, float y1, MermaidRole stroke)
{
    MermaidPrim *p = add_prim(b, layer, MERMAID_PRIM_PATH);
    p->first_pt = add_pt(b, x0, y0);
    add_pt(b, x1, y1);
    p->npts = 2;
    p->stroke = role(stroke);
    return p;
}

static void finish(Builder *b)
{
    MermaidScene *sc = b->sc;
    for (int l = 0; l < LAYER_COUNT; ++l) {
        for (int i = 0; i < b->layer[l].n; ++i) *MERMAID_PUSH(sc->prims) = b->layer[l].v[i];
        SDL_free(b->layer[l].v);
    }
}

/* Moves everything by (dx, dy). */
static void translate(MermaidScene *sc, float dx, float dy)
{
    for (int i = 0; i < sc->prims.n; ++i) {
        MermaidPrim *p = &sc->prims.v[i];
        if (p->kind != MERMAID_PRIM_PATH) p->x += dx, p->y += dy;
    }
    for (int i = 0; i + 1 < sc->pts.n; i += 2) sc->pts.v[i] += dx, sc->pts.v[i + 1] += dy;
}

/* Bounding box of everything drawn. */
static void bounds(const MermaidScene *sc, const MermaidMetrics *m, float *x0, float *y0, float *x1, float *y1)
{
    *x0 = *y0 = 1e30f;
    *x1 = *y1 = -1e30f;
    for (int i = 0; i < sc->prims.n; ++i) {
        const MermaidPrim *p = &sc->prims.v[i];
        float a = 0, b = 0, c = 0, d = 0;
        if (p->kind == MERMAID_PRIM_PATH) {
            for (int k = 0; k < p->npts; ++k) {
                float px = sc->pts.v[2 * (p->first_pt + k)], py = sc->pts.v[2 * (p->first_pt + k) + 1];
                float pad = p->stroke_w + (p->head0 || p->head1 ? 9 * m->scale : 0);
                *x0 = SDL_min(*x0, px - pad), *x1 = SDL_max(*x1, px + pad);
                *y0 = SDL_min(*y0, py - pad), *y1 = SDL_max(*y1, py + pad);
            }
            continue;
        }
        if (p->kind == MERMAID_PRIM_TEXT) {
            float w = p->w;
            a = p->center ? p->x - w * 0.5f : p->x;
            b = p->y, c = a + w, d = p->y + m->line_h;
        } else {
            a = p->x - p->stroke_w, b = p->y - p->stroke_w, c = p->x + p->w + p->stroke_w, d = p->y + p->h + p->stroke_w;
        }
        *x0 = SDL_min(*x0, a), *y0 = SDL_min(*y0, b), *x1 = SDL_max(*x1, c), *y1 = SDL_max(*y1, d);
    }
    if (*x0 > *x1) *x0 = *y0 = *x1 = *y1 = 0;
}

/* ---------------------------------------------------------------- text -- */

/* A label is laid out as runs: pieces of one line in one style. */
typedef struct Run {
    const char *p;
    uint32_t n;
    float x, w;               /* x from the line's left end */
    uint8_t style;            /* MERMAID_TXT_* */
    uint8_t line;
} Run;

typedef struct TextBox {
    Run runs[40];
    int nruns;
    float line_w[24], line_y[24]; /* line_y: top of the line from the box's top */
    int count;                /* lines */
    float w, h;
} TextBox;

static float line_h_of(const MermaidMetrics *m, uint8_t style)
{
    return style & MERMAID_TXT_SMALL && m->small_line_h > 0 ? m->small_line_h : m->line_h;
}

static bool is_style_byte(unsigned char c)
{
    return c > MERMAID_TXT_ON && c <= MERMAID_TXT_OFF + 7 && c != MERMAID_TXT_OFF;
}

/* Applies a style byte to *style. */
static void apply_style_byte(unsigned char c, uint8_t *style)
{
    if (c > MERMAID_TXT_OFF) *style &= (uint8_t)~(c - MERMAID_TXT_OFF);
    else *style |= (uint8_t)(c - MERMAID_TXT_ON);
}

/* Starts a new line of height h; false when the box is full. */
static bool new_line(TextBox *t, float h)
{
    if (t->count >= (int)SDL_arraysize(t->line_w)) return false;
    t->line_w[t->count] = 0;
    t->line_y[t->count] = t->h;
    t->h += h;
    t->count++;
    return true;
}

static void push_run(TextBox *t, const char *p, size_t n, float w, uint8_t style)
{
    if (!t->count || t->nruns >= (int)SDL_arraysize(t->runs)) return;
    const int li = t->count - 1;
    if (n) t->runs[t->nruns++] = (Run){p, (uint32_t)n, t->line_w[li], w, style, (uint8_t)li};
    t->line_w[li] += w;
    t->w = SDL_max(t->w, t->line_w[li]);
}

/* Lines of a label, words wrapped at max_w (0 = no wrapping; lines that
 * mix styles are not wrapped). `style` is the starting style; the label's
 * own style bytes change it. */
static void measure_text(const MermaidMetrics *m, const char *text, float max_w, uint8_t style, TextBox *t)
{
    SDL_zerop(t);
    if (!text) return;
    const char *p = text;
    for (;;) {
        const char *e = SDL_strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : SDL_strlen(p);
        /* Pieces of this line between style bytes. */
        struct { const char *p; size_t n; uint8_t style; } seg[16];
        int ns = 0;
        bool all_small = true, mixed = false;
        size_t s0 = 0;
        for (size_t i = 0; i <= n; ++i) {
            if (i < n && !is_style_byte((unsigned char)p[i])) continue;
            if (i > s0 && ns < 16) {
                seg[ns].p = p + s0, seg[ns].n = i - s0, seg[ns].style = style;
                if (ns && seg[ns - 1].style != style) mixed = true;
                all_small = all_small && (style & MERMAID_TXT_SMALL);
                ++ns;
            }
            if (i < n) apply_style_byte((unsigned char)p[i], &style);
            s0 = i + 1;
        }
        const float lh = ns && all_small ? line_h_of(m, MERMAID_TXT_SMALL) : m->line_h;
        if (ns == 0) {
            if (!new_line(t, lh)) break;
        } else if (mixed || max_w <= 0) {
            if (!new_line(t, lh)) break;
            for (int k = 0; k < ns; ++k) push_run(t, seg[k].p, seg[k].n, m->text_w(m->ctx, seg[k].p, seg[k].n, seg[k].style), seg[k].style);
        } else {
            /* One style (maybe split by redundant bytes): wrap each piece. */
            for (int k = 0; k < ns; ++k) {
                const char *q = seg[k].p;
                const size_t qn = seg[k].n;
                const uint8_t st = seg[k].style;
                float w = m->text_w(m->ctx, q, qn, st);
                if (k > 0 && t->count && t->line_w[t->count - 1] + w <= max_w) { push_run(t, q, qn, w, st); continue; }
                if (w <= max_w) {
                    if (!new_line(t, lh)) break;
                    push_run(t, q, qn, w, st);
                    continue;
                }
                /* Greedy word wrap. */
                size_t start = 0;
                bool first = true;
                while (start < qn) {
                    size_t best = 0, i = start;
                    float best_w = 0;
                    while (i <= qn) {
                        if (i == qn || q[i] == ' ') {
                            float ww = m->text_w(m->ctx, q + start, i - start, st);
                            if (ww > max_w && best) break;
                            best = i, best_w = ww;
                            if (ww > max_w) break;
                        }
                        ++i;
                    }
                    if (!best) best = qn, best_w = m->text_w(m->ctx, q + start, qn - start, st);
                    if ((first || start > 0) && !new_line(t, lh)) break;
                    first = false;
                    push_run(t, q + start, best - start, best_w, st);
                    start = best;
                    while (start < qn && q[start] == ' ') ++start;
                }
            }
        }
        if (!e) break;
        p = e + 1;
    }
}

static void emit_runs(Builder *b, const TextBox *t, float x, float y, bool centered, MermaidPaint color, uint8_t layer)
{
    for (int i = 0; i < t->nruns; ++i) {
        const Run *r = &t->runs[i];
        MermaidPrim *p = add_prim(b, layer, MERMAID_PRIM_TEXT);
        p->text = r->p;
        p->len = r->n;
        p->w = r->w;
        p->style = r->style;
        p->fill = color;
        const float lw = t->line_w[r->line];
        const bool alone = r->x == 0 && r->w == lw;
        if (centered && alone) {
            p->center = true;
            p->x = x;
        } else {
            p->x = (centered ? x - lw * 0.5f : x) + r->x;
        }
        /* small text in a taller line sits at its bottom */
        p->y = y + t->line_y[r->line];
        if (r->style & MERMAID_TXT_SMALL) {
            const float line_h = (r->line + 1 < t->count ? t->line_y[r->line + 1] : t->h) - t->line_y[r->line];
            p->y += line_h - line_h_of(b->m, MERMAID_TXT_SMALL);
        }
    }
}

/* Text lines centred on (cx, cy). */
static void add_text(Builder *b, const TextBox *t, float cx, float cy, MermaidPaint color, uint8_t style)
{
    (void)style; /* measured with it already */
    emit_runs(b, t, cx, cy - t->h * 0.5f, true, color, LAYER_FRONT);
}

static void add_text_left(Builder *b, const TextBox *t, float x, float y, MermaidPaint color, uint8_t style)
{
    (void)style;
    emit_runs(b, t, x, y, false, color, LAYER_FRONT);
}

/* ------------------------------------------------------------- splines -- */

/* Uniform cubic B-spline through the ends (like d3's curveBasis, which
 * Mermaid uses for flowchart edges), sampled into the scene. */
static int add_spline(Builder *b, const float *ctl, int n)
{
    int first = b->sc->pts.n / 2;
    if (n <= 2) {
        for (int i = 0; i < n; ++i) add_pt(b, ctl[2 * i], ctl[2 * i + 1]);
        return first;
    }
    /* Clamped control polygon P0 P0 P0 P1 ... Pn Pn Pn: starts at P0. */
    add_pt(b, ctl[0], ctl[1]);
    int m = n + 4;
    float *c = SDL_malloc(sizeof(float) * 2 * (size_t)m);
    for (int i = 0; i < m; ++i) {
        int j = SDL_clamp(i - 2, 0, n - 1);
        c[2 * i] = ctl[2 * j];
        c[2 * i + 1] = ctl[2 * j + 1];
    }
    const int steps = 10;
    for (int seg = 0; seg + 3 < m; ++seg) {
        const float *p0 = c + 2 * seg, *p1 = p0 + 2, *p2 = p0 + 4, *p3 = p0 + 6;
        for (int st = 1; st <= steps; ++st) {
            float t = (float)st / steps, t2 = t * t, t3 = t2 * t;
            float b0 = (1 - t) * (1 - t) * (1 - t) / 6;
            float b1 = (3 * t3 - 6 * t2 + 4) / 6;
            float b2 = (-3 * t3 + 3 * t2 + 3 * t + 1) / 6;
            float b3 = t3 / 6;
            add_pt(b, b0 * p0[0] + b1 * p1[0] + b2 * p2[0] + b3 * p3[0],
                   b0 * p0[1] + b1 * p1[1] + b2 * p2[1] + b3 * p3[1]);
        }
    }
    SDL_free(c);
    return first;
}

/* Where the segment from inside the polygon at (cx, cy) to (px, py)
 * leaves it; (px, py) itself when it does not. */
static void clip_poly(const float *poly, int n, float cx, float cy, float *px, float *py)
{
    float best = 2;
    const float dx = *px - cx, dy = *py - cy;
    for (int i = 0; i < n; ++i) {
        const float ax = poly[2 * i], ay = poly[2 * i + 1];
        const float bx = poly[2 * ((i + 1) % n)], by = poly[2 * ((i + 1) % n) + 1];
        const float ex = bx - ax, ey = by - ay;
        const float den = dx * ey - dy * ex;
        if (SDL_fabsf(den) < 1e-9f) continue;
        const float t = ((ax - cx) * ey - (ay - cy) * ex) / den;
        const float u = ((ax - cx) * dy - (ay - cy) * dx) / den;
        if (t >= 0 && t <= 1 && u >= -1e-4f && u <= 1 + 1e-4f && t < best) best = t;
    }
    if (best <= 1) *px = cx + dx * best, *py = cy + dy * best;
}

/* ----------------------------------------------------------- flowchart -- */

typedef struct LNode {
    int node;                 /* MermaidNode index; -1 for dummies */
    int edge;                 /* dummies: the MermaidEdge they belong to */
    bool label;               /* dummy carrying the edge's label */
    int rank, order;
    float su, sv;             /* size along the rank (u) and across ranks (v) */
    float u, v;               /* centre */
    float w, h;               /* drawn size (real nodes) */
    TextBox text;
    int path[4];              /* subgraphs from the outermost, -1 padded */
    float key;                /* sort key while ordering */
} LNode;

typedef struct Seg {
    int a, b;                 /* LNode indices, rank(b) = rank(a) + 1 */
} Seg;

typedef struct Flow {
    const MermaidFlow *f;
    const MermaidMetrics *m;
    float s;
    LNode *ln;
    int ln_n, ln_cap;
    Seg *segs;
    int seg_n, seg_cap;
    int *chain_first, *chain_len; /* per edge: its LNodes in chain[] (from tail to head) */
    int *chain;
    int chain_n, chain_cap;
    bool *rev;                /* per edge: reversed to break a cycle */
    int *seg_first;           /* segments sorted by rank: rank r's are [seg_first[r], seg_first[r + 1]) */
    int **layer;              /* LNode indices per rank, in order */
    int *layer_n;
    int ranks;
} Flow;

static int new_lnode(Flow *fl)
{
    fl->ln = mermaid_grow(fl->ln, &fl->ln_cap, fl->ln_n + 1, sizeof(LNode));
    LNode *n = &fl->ln[fl->ln_n];
    SDL_zerop(n);
    n->node = n->edge = -1;
    for (int i = 0; i < 4; ++i) n->path[i] = -1;
    return fl->ln_n++;
}

static void node_size(Flow *fl, const MermaidNode *nd, LNode *ln)
{
    const float s = fl->s;
    const MermaidMetrics *m = fl->m;
    measure_text(m, nd->label, 200 * s, false, &ln->text);
    float tw = SDL_max(ln->text.w, 4 * s), th = SDL_max(ln->text.h, m->line_h);
    const float px = 15 * s, py = 9 * s;
    float w, h;
    switch (nd->shape) {
    case MERMAID_STADIUM: h = th + 2 * py; w = tw + h; break;
    case MERMAID_SUBROUTINE: w = tw + 2 * px + 16 * s; h = th + 2 * py; break;
    case MERMAID_CYLINDER: {
        w = tw + 2 * px;
        h = th + 2 * py;
        h += 2 * cyl_ry(w, h + 20 * s, s);
        break;
    }
    case MERMAID_CIRCLE: w = h = SDL_sqrtf(tw * tw + th * th) + 12 * s; break;
    case MERMAID_DCIRCLE: w = h = SDL_sqrtf(tw * tw + th * th) + 22 * s; break;
    case MERMAID_DIAMOND: {
        h = th + tw * 0.5f + 2 * py;
        w = tw / (1 - th / h) + 2 * px;
        break;
    }
    case MERMAID_HEXAGON: h = th + 2 * py; w = tw + 2 * px + h * 0.5f; break;
    case MERMAID_LEAN_R: case MERMAID_LEAN_L: case MERMAID_TRAP: case MERMAID_TRAP_ALT:
        h = th + 2 * py; w = tw + 2 * px + h * 0.6f; break;
    case MERMAID_ASYM: h = th + 2 * py; w = tw + 2 * px + h * 0.25f; break;
    default: w = tw + 2 * px; h = th + 2 * py; break;
    }
    ln->w = SDL_ceilf(w);
    ln->h = SDL_ceilf(h);
}

static bool flow_horizontal(const Flow *fl)
{
    return fl->f->dir == MERMAID_LR || fl->f->dir == MERMAID_RL;
}

/* Sort context for ordering a rank. */
static const LNode *sort_nodes;
static const float *sort_group_key; /* [lnode * 4 + level] */

static int cmp_order(const void *pa, const void *pb)
{
    const int a = *(const int *)pa, b = *(const int *)pb;
    const LNode *na = &sort_nodes[a], *nb = &sort_nodes[b];
    for (int lv = 0; lv < 4; ++lv) {
        float ka = na->path[lv] >= 0 ? sort_group_key[a * 4 + lv] : na->key;
        float kb = nb->path[lv] >= 0 ? sort_group_key[b * 4 + lv] : nb->key;
        if (ka != kb) return ka < kb ? -1 : 1;
        if (na->path[lv] != nb->path[lv]) return na->path[lv] < nb->path[lv] ? -1 : 1;
        if (na->path[lv] < 0) break;
    }
    if (na->key != nb->key) return na->key < nb->key ? -1 : 1;
    return na->order < nb->order ? -1 : na->order > nb->order;
}

static void sort_layer(Flow *fl, int r, float *gkey)
{
    int *L = fl->layer[r];
    const int n = fl->layer_n[r];
    /* Subgraph members stay together: each group sorts by its mean key. */
    for (int i = 0; i < n; ++i) {
        LNode *a = &fl->ln[L[i]];
        for (int lv = 0; lv < 4; ++lv) {
            if (a->path[lv] < 0) break;
            float sum = 0;
            int cnt = 0;
            for (int j = 0; j < n; ++j) {
                LNode *b = &fl->ln[L[j]];
                bool same = true;
                for (int k = 0; k <= lv; ++k) same = same && b->path[k] == a->path[k];
                if (same) sum += b->key, ++cnt;
            }
            gkey[L[i] * 4 + lv] = sum / (float)cnt;
        }
    }
    sort_nodes = fl->ln;
    sort_group_key = gkey;
    SDL_qsort(L, (size_t)n, sizeof(int), cmp_order);
    for (int i = 0; i < n; ++i) fl->ln[L[i]].order = i;
}

/* Crossings between neighbouring ranks: segments sorted by their upper
 * end, inversions of their lower ends counted with a Fenwick tree. */
static int cmp_seg_pair(const void *pa, const void *pb)
{
    const int *a = pa, *b = pb;
    return a[0] != b[0] ? (a[0] < b[0] ? -1 : 1) : (a[1] < b[1] ? -1 : a[1] > b[1]);
}

static long count_crossings(Flow *fl)
{
    long total = 0;
    int *pairs = SDL_malloc(sizeof(int) * 2 * (size_t)(fl->seg_n + 1));
    int maxn = 1;
    for (int r = 0; r < fl->ranks; ++r) maxn = SDL_max(maxn, fl->layer_n[r]);
    int *tree = SDL_malloc(sizeof(int) * (size_t)(maxn + 1));
    /* segments are grouped by rank: fl->seg_rank_first */
    for (int r = 0; r + 1 < fl->ranks; ++r) {
        int n = 0;
        for (int i = fl->seg_first[r]; i < fl->seg_first[r + 1]; ++i) {
            pairs[2 * n] = fl->ln[fl->segs[i].a].order;
            pairs[2 * n + 1] = fl->ln[fl->segs[i].b].order;
            ++n;
        }
        if (n < 2) continue;
        SDL_qsort(pairs, (size_t)n, sizeof(int) * 2, cmp_seg_pair);
        const int m = fl->layer_n[r + 1];
        SDL_memset(tree, 0, sizeof(int) * (size_t)(m + 1));
        for (int i = 0; i < n; ++i) {
            /* earlier segments ending further right cross this one */
            int seen = 0;
            for (int k = pairs[2 * i + 1] + 1; k > 0; k -= k & -k) seen += tree[k];
            total += i - seen;
            for (int k = pairs[2 * i + 1] + 1; k <= m; k += k & -k) tree[k]++;
        }
    }
    SDL_free(pairs);
    SDL_free(tree);
    return total;
}

static int cmp_seg_rank(const void *pa, const void *pb)
{
    const Seg *a = pa, *b = pb;
    const int ra = sort_nodes[a->a].rank, rb = sort_nodes[b->a].rank;
    return ra < rb ? -1 : ra > rb;
}

/* Isotonic regression (pool adjacent violators): positions closest to the
 * wanted ones that keep the minimum gaps between neighbours. */
static void place_rank(Flow *fl, int r, const float *want, const float *weight)
{
    const int n = fl->layer_n[r];
    int *L = fl->layer[r];
    if (n == 0) return;
    float *off = SDL_malloc(sizeof(float) * (size_t)n * 5);
    float *val = off + n, *wt = val + n, *cnt = wt + n, *start = cnt + n;
    off[0] = 0;
    for (int i = 1; i < n; ++i) {
        const LNode *a = &fl->ln[L[i - 1]], *b = &fl->ln[L[i]];
        bool dummies = a->node < 0 && !a->label && b->node < 0 && !b->label;
        float gap = dummies ? 12 * fl->s : (a->node < 0 || b->node < 0) ? 22 * fl->s : 40 * fl->s;
        for (int lv = 0; lv < 4; ++lv) {
            if (a->path[lv] != b->path[lv]) {
                gap += 18 * fl->s * (float)((a->path[lv] >= 0) + (b->path[lv] >= 0));
                for (int k = lv + 1; k < 4; ++k) {
                    gap += 18 * fl->s * (float)((a->path[k] >= 0) + (b->path[k] >= 0));
                }
                break;
            }
        }
        off[i] = off[i - 1] + (a->su + b->su) * 0.5f + gap;
    }
    int blocks = 0;
    for (int i = 0; i < n; ++i) {
        float v = want[i] - off[i], w = weight[i];
        val[blocks] = v, wt[blocks] = w, cnt[blocks] = 1, start[blocks] = (float)i;
        ++blocks;
        while (blocks > 1 && val[blocks - 2] > val[blocks - 1]) {
            float tw = wt[blocks - 2] + wt[blocks - 1];
            val[blocks - 2] = (val[blocks - 2] * wt[blocks - 2] + val[blocks - 1] * wt[blocks - 1]) / tw;
            wt[blocks - 2] = tw;
            cnt[blocks - 2] += cnt[blocks - 1];
            --blocks;
        }
    }
    for (int bk = 0; bk < blocks; ++bk) {
        int s0 = (int)start[bk], c = (int)cnt[bk];
        for (int i = s0; i < s0 + c; ++i) fl->ln[L[i]].u = val[bk] + off[i];
    }
    SDL_free(off);
}

static void flow_coords(Flow *fl, int iterations)
{
    int maxn = 1;
    for (int r = 0; r < fl->ranks; ++r) maxn = SDL_max(maxn, fl->layer_n[r]);
    float *want = SDL_malloc(sizeof(float) * (size_t)maxn * 2);
    float *weight = want + maxn;
    float *sum = SDL_calloc((size_t)fl->ln_n * 2, sizeof(float));
    float *cnt = sum + fl->ln_n;

    /* Start packed. */
    for (int r = 0; r < fl->ranks; ++r) {
        for (int i = 0; i < fl->layer_n[r]; ++i) want[i] = 0, weight[i] = 1;
        place_rank(fl, r, want, weight);
    }
    for (int it = 0; it < iterations; ++it) {
        const bool down = it % 2 == 0, both = it >= 4;
        for (int step = 0; step < fl->ranks; ++step) {
            const int r = down ? step : fl->ranks - 1 - step;
            for (int i = 0; i < fl->layer_n[r]; ++i) sum[fl->layer[r][i]] = cnt[fl->layer[r][i]] = 0;
            const int s0 = fl->seg_first[r > 0 ? r - 1 : 0], s1 = fl->seg_first[SDL_min(r + 1, fl->ranks)];
            for (int i = s0; i < s1; ++i) {
                const Seg *sg = &fl->segs[i];
                const LNode *a = &fl->ln[sg->a], *b = &fl->ln[sg->b];
                if (b->rank == r && (down || both)) sum[sg->b] += a->u, cnt[sg->b] += 1;
                if (a->rank == r && (!down || both)) sum[sg->a] += b->u, cnt[sg->a] += 1;
            }
            for (int i = 0; i < fl->layer_n[r]; ++i) {
                int k = fl->layer[r][i];
                want[i] = cnt[k] > 0 ? sum[k] / cnt[k] : fl->ln[k].u;
                weight[i] = fl->ln[k].node < 0 ? 2.0f : 1.0f;
                if (cnt[k] == 0) weight[i] = 0.2f;
            }
            place_rank(fl, r, want, weight);
        }
    }
    SDL_free(sum);
    SDL_free(want);
}

static void emit_edge_path(Builder *b, Flow *fl, int e, float (*xy)[2], int npts);
/* Subgraphs side by side must not overlap: first one order of the
 * subgraphs for every rank (each by where its members sit on average over
 * all ranks), then, once placed, a subgraph that still reaches into the
 * next one pushes it (and what follows it) along. Returns the subgraphs'
 * keys (their order). */
static float *cluster_order(Flow *fl, float *gkey)
{
    const int S = fl->f->subs.n;
    float *key = SDL_calloc((size_t)S * 2, sizeof(float));
    float *cnt = key + S;
    for (int i = 0; i < fl->ln_n; ++i) {
        const LNode *n = &fl->ln[i];
        const float rel = ((float)n->order + 0.5f) / (float)fl->layer_n[n->rank];
        for (int lv = 0; lv < 4 && n->path[lv] >= 0; ++lv) key[n->path[lv]] += rel, cnt[n->path[lv]] += 1;
    }
    for (int c = 0; c < S; ++c) key[c] = cnt[c] > 0 ? key[c] / cnt[c] : 0;
    for (int i = 0; i < fl->ln_n; ++i) {
        LNode *n = &fl->ln[i];
        n->key = ((float)n->order + 0.5f) / (float)fl->layer_n[n->rank];
        for (int lv = 0; lv < 4 && n->path[lv] >= 0; ++lv) gkey[i * 4 + lv] = key[n->path[lv]];
    }
    sort_nodes = fl->ln;
    sort_group_key = gkey;
    for (int r = 0; r < fl->ranks; ++r) {
        SDL_qsort(fl->layer[r], (size_t)fl->layer_n[r], sizeof(int), cmp_order);
        for (int i = 0; i < fl->layer_n[r]; ++i) fl->ln[fl->layer[r][i]].order = i;
    }
    return key;
}

static bool in_cluster(const LNode *n, int c)
{
    for (int lv = 0; lv < 4 && n->path[lv] >= 0; ++lv) {
        if (n->path[lv] == c) return true;
    }
    return false;
}

/* Extent of a subgraph's members along the ranks (u) and its ranks. */
static bool cluster_extent(const Flow *fl, int c, float *u0, float *u1, int *r0, int *r1)
{
    *u0 = 1e30f, *u1 = -1e30f, *r0 = 1 << 30, *r1 = -1;
    for (int i = 0; i < fl->ln_n; ++i) {
        const LNode *n = &fl->ln[i];
        if (!in_cluster(n, c)) continue;
        *u0 = SDL_min(*u0, n->u - n->su * 0.5f), *u1 = SDL_max(*u1, n->u + n->su * 0.5f);
        *r0 = SDL_min(*r0, n->rank), *r1 = SDL_max(*r1, n->rank);
    }
    return *r1 >= 0;
}

static void separate_clusters(Flow *fl, const float *ckey)
{
    const MermaidFlow *f = fl->f;
    const int S = f->subs.n;
    int *depth = SDL_calloc((size_t)S + 1, sizeof(int));
    int *sib = SDL_malloc(sizeof(int) * (size_t)(S + 1));
    int maxd = 0;
    for (int c = 0; c < S; ++c) {
        for (int p = f->subs.v[c].parent; p >= 0; p = f->subs.v[p].parent) depth[c]++;
        maxd = SDL_max(maxd, depth[c]);
    }
    for (int d = maxd; d >= 0; --d) {
        for (int parent = -1; parent < S; ++parent) {
            int n = 0;
            for (int c = 0; c < S; ++c) {
                if (depth[c] == d && f->subs.v[c].parent == parent) sib[n++] = c;
            }
            /* by their order key (insertion sort: few subgraphs) */
            for (int i = 1; i < n; ++i) {
                for (int j = i; j > 0 && ckey[sib[j]] < ckey[sib[j - 1]]; --j) {
                    int t = sib[j]; sib[j] = sib[j - 1]; sib[j - 1] = t;
                }
            }
            for (int i = 0; i + 1 < n; ++i) {
                const int A = sib[i];
                for (int j = i + 1; j < n; ++j) {
                    const int B = sib[j];
                    float a0, a1, b0, b1;
                    int ar0, ar1, br0, br1;
                    if (!cluster_extent(fl, A, &a0, &a1, &ar0, &ar1) || !cluster_extent(fl, B, &b0, &b1, &br0, &br1)) continue;
                    if (ar1 < br0 || br1 < ar0) continue;
                    /* room for both frames (and, when ranks run left to
                     * right, B's title above its members) and a gap */
                    float gap = (36 + 28 * (float)(maxd - d)) * fl->s;
                    if (flow_horizontal(fl)) {
                        int lines = 1;
                        for (const char *t = f->subs.v[B].title; t && *t; ++t) lines += *t == '\n';
                        gap += (float)lines * fl->m->line_h + 2 * fl->s;
                    }
                    const float want = a1 + gap;
                    if (b0 >= want) continue;
                    /* per rank, B's members (and what follows) move just
                     * far enough */
                    for (int r = br0; r <= br1; ++r) {
                        const int *L = fl->layer[r];
                        int start = -1, last_a = -1;
                        for (int k = 0; k < fl->layer_n[r]; ++k) {
                            const LNode *nd = &fl->ln[L[k]];
                            if (in_cluster(nd, A)) last_a = k;
                            if (start < 0 && in_cluster(nd, B)) start = k;
                        }
                        if (start < 0) continue;
                        start = SDL_max(start, last_a + 1);
                        if (start >= fl->layer_n[r]) continue;
                        const LNode *first = &fl->ln[L[start]];
                        const float shift = want - (first->u - first->su * 0.5f);
                        if (shift <= 0) continue;
                        for (int k = start; k < fl->layer_n[r]; ++k) fl->ln[L[k]].u += shift;
                    }
                }
            }
        }
    }
    SDL_free(depth);
    SDL_free(sib);
}

/* A class box: «stereotype» and name, then attributes, then methods. */
typedef struct ClassBox {
    TextBox stereo, name, attrs, methods;
    float head_h, attrs_h, methods_h;
} ClassBox;

static bool has_style_bytes(const char *s)
{
    for (; s && *s; ++s) {
        if (is_style_byte((unsigned char)*s)) return true;
    }
    return false;
}

static void class_size(Flow *fl, const MermaidNode *nd, LNode *ln, ClassBox *cb)
{
    const float s = fl->s;
    const MermaidMetrics *m = fl->m;
    measure_text(m, nd->stereo, 0, 0, &cb->stereo);
    /* names are bold unless the label styles itself */
    measure_text(m, nd->label, 0, has_style_bytes(nd->label) ? 0 : MERMAID_TXT_BOLD, &cb->name);
    measure_text(m, nd->attrs, 0, 0, &cb->attrs);
    measure_text(m, nd->methods, 0, 0, &cb->methods);
    const float px = 12 * s, py = 7 * s, empty = 10 * s;
    cb->head_h = cb->stereo.h + cb->name.h + 2 * py;
    cb->attrs_h = cb->attrs.count ? cb->attrs.h + 2 * py : empty;
    cb->methods_h = cb->methods.count ? cb->methods.h + 2 * py : empty;
    float w = SDL_max(SDL_max(cb->stereo.w, cb->name.w), SDL_max(cb->attrs.w, cb->methods.w)) + 2 * px;
    ln->w = SDL_ceilf(SDL_max(w, 80 * s));
    ln->h = SDL_ceilf(cb->head_h + cb->attrs_h + cb->methods_h);
}

/* Cardinality ("1", "0..*") next to an edge's end at (x, y), the edge
 * leaving it towards (nx, ny). */
static void end_label(Builder *b, const char *text, float x, float y, float nx, float ny)
{
    if (!text || !*text) return;
    const float s = b->s;
    TextBox t;
    measure_text(b->m, text, 0, MERMAID_TXT_SMALL, &t);
    float dx = nx - x, dy = ny - y, l = SDL_sqrtf(dx * dx + dy * dy);
    if (l < 1e-3f) dx = 0, dy = 1, l = 1;
    dx /= l, dy /= l;
    /* along the edge, then to its side */
    const float along = 10 * s + SDL_fabsf(dx) * t.w * 0.5f + SDL_fabsf(dy) * t.h * 0.5f;
    const float side = 6 * s + SDL_fabsf(dy) * t.w * 0.5f + SDL_fabsf(dx) * t.h * 0.5f;
    add_text(b, &t, x + dx * along - dy * side, y + dy * along + dx * side, role(MERMAID_TEXT), 0);
}


static bool layout_flow(MermaidDoc *doc, const MermaidMetrics *m, Builder *b)
{
    const MermaidFlow *f = &doc->flow;
    Flow fl;
    SDL_zero(fl);
    fl.f = f;
    fl.m = m;
    fl.s = m->scale;
    const float s = m->scale;
    const bool horiz = flow_horizontal(&fl);
    const int N = f->nodes.n, E = f->edges.n;

    int *node_ln = SDL_malloc(sizeof(int) * (size_t)(N + 1));
    ClassBox *cbox = doc->kind == MERMAID_CLASSES ? SDL_calloc((size_t)N + 1, sizeof(ClassBox)) : NULL;
    for (int i = 0; i < N; ++i) {
        node_ln[i] = -1;
        if (f->nodes.v[i].dead) continue;
        int k = new_lnode(&fl);
        LNode *ln = &fl.ln[k];
        ln->node = i;
        if (cbox && f->nodes.v[i].shape == MERMAID_CLASS) class_size(&fl, &f->nodes.v[i], ln, &cbox[i]);
        else node_size(&fl, &f->nodes.v[i], ln);
        ln->su = horiz ? ln->h : ln->w;
        ln->sv = horiz ? ln->w : ln->h;
        /* subgraph path, outermost first */
        int chain[16], depth = 0;
        for (int sbi = f->nodes.v[i].sub; sbi >= 0 && depth < 16; sbi = f->subs.v[sbi].parent) chain[depth++] = sbi;
        for (int lv = 0; lv < 4 && lv < depth; ++lv) ln->path[lv] = chain[depth - 1 - lv];
        node_ln[i] = k;
    }
    const int R = fl.ln_n; /* real nodes are LNodes [0, R) */

    /* 1. Break cycles: DFS, edges back to the stack are reversed. */
    fl.rev = SDL_calloc((size_t)E + 1, sizeof(bool));
    {
        uint8_t *state = SDL_calloc((size_t)R + 1, 1);
        int *stack = SDL_malloc(sizeof(int) * (size_t)(R + 1) * 2);
        for (int root = 0; root < R; ++root) {
            if (state[root]) continue;
            int sp = 0;
            stack[sp++] = root, stack[sp++] = 0;
            state[root] = 1;
            while (sp) {
                int v = stack[sp - 2], ei = stack[sp - 1];
                if (ei >= E) { state[v] = 2; sp -= 2; continue; }
                stack[sp - 1] = ei + 1;
                const MermaidEdge *ed = &f->edges.v[ei];
                if (node_ln[ed->from] != v || ed->from == ed->to) continue;
                int w = node_ln[ed->to];
                if (w < 0) continue;
                if (state[w] == 1) fl.rev[ei] = true;
                else if (state[w] == 0) { state[w] = 1; stack[sp++] = w, stack[sp++] = 0; }
            }
        }
        SDL_free(state);
        SDL_free(stack);
    }

    /* 2. Ranks: longest path, then sources pulled down to their targets. */
    {
        int *indeg = SDL_calloc((size_t)R + 1, sizeof(int));
        int *queue = SDL_malloc(sizeof(int) * (size_t)(R + 1));
        int *topo = SDL_malloc(sizeof(int) * (size_t)(R + 1));
        for (int e = 0; e < E; ++e) {
            const MermaidEdge *ed = &f->edges.v[e];
            int a = node_ln[ed->from], c = node_ln[ed->to];
            if (a < 0 || c < 0 || a == c) continue;
            indeg[fl.rev[e] ? a : c]++;
        }
        int qh = 0, qt = 0, tn = 0;
        for (int i = 0; i < R; ++i) if (!indeg[i]) queue[qt++] = i;
        while (qh < qt) {
            int v = queue[qh++];
            topo[tn++] = v;
            for (int e = 0; e < E; ++e) {
                const MermaidEdge *ed = &f->edges.v[e];
                int a = node_ln[ed->from], c = node_ln[ed->to];
                if (a < 0 || c < 0 || a == c) continue;
                int from = fl.rev[e] ? c : a, to = fl.rev[e] ? a : c;
                if (from != v) continue;
                int len = 2 * (1 + ed->extra);
                fl.ln[to].rank = SDL_max(fl.ln[to].rank, fl.ln[v].rank + len);
                if (--indeg[to] == 0) queue[qt++] = to;
            }
        }
        /* Sources (no edges in) move down next to what they point at. */
        for (int t = tn - 1; t >= 0; --t) {
            int v = topo[t];
            bool has_in = false;
            int best = 1 << 30;
            for (int e = 0; e < E; ++e) {
                const MermaidEdge *ed = &f->edges.v[e];
                int a = node_ln[ed->from], c = node_ln[ed->to];
                if (a < 0 || c < 0 || a == c) continue;
                int from = fl.rev[e] ? c : a, to = fl.rev[e] ? a : c;
                if (to == v) has_in = true;
                if (from == v) best = SDL_min(best, fl.ln[to].rank - 2 * (1 + ed->extra));
            }
            if (!has_in && best != 1 << 30 && best > fl.ln[v].rank) fl.ln[v].rank = best;
        }
        int minr = 1 << 30;
        for (int i = 0; i < R; ++i) minr = SDL_min(minr, fl.ln[i].rank);
        for (int i = 0; i < R; ++i) fl.ln[i].rank -= minr;
        SDL_free(indeg);
        SDL_free(queue);
        SDL_free(topo);
    }

    /* 3. Dummy nodes along every edge (each spans at least two ranks). */
    fl.chain_first = SDL_calloc((size_t)E + 1, sizeof(int));
    fl.chain_len = SDL_calloc((size_t)E + 1, sizeof(int));
    for (int e = 0; e < E; ++e) {
        const MermaidEdge *ed = &f->edges.v[e];
        int a = node_ln[ed->from], c = node_ln[ed->to];
        if (a < 0 || c < 0 || a == c) continue;
        int from = fl.rev[e] ? c : a, to = fl.rev[e] ? a : c;
        int r0 = fl.ln[from].rank, r1 = fl.ln[to].rank;
        int mid = r0 + (r1 - r0) / 2;
        fl.chain_first[e] = fl.chain_n;
        fl.chain = mermaid_grow(fl.chain, &fl.chain_cap, fl.chain_n + (r1 - r0) + 2, sizeof(int));
        fl.chain[fl.chain_n++] = from;
        int prev = from;
        for (int r = r0 + 1; r < r1; ++r) {
            int d = new_lnode(&fl);
            LNode *dn = &fl.ln[d];
            dn->edge = e;
            dn->rank = r;
            /* A dummy inside a subgraph when both ends are. */
            const LNode *A = &fl.ln[from], *B = &fl.ln[to];
            for (int lv = 0; lv < 4 && A->path[lv] >= 0 && A->path[lv] == B->path[lv]; ++lv) dn->path[lv] = A->path[lv];
            if (r == mid && ed->label && ed->line != MERMAID_INVISIBLE) {
                dn->label = true;
                measure_text(m, ed->label, 200 * s, false, &dn->text);
                float lw = dn->text.w + 8 * s, lh = dn->text.h + 4 * s;
                dn->su = horiz ? lh : lw;
                dn->sv = horiz ? lw : lh;
            } else {
                dn->su = 2 * s;
            }
            fl.segs = mermaid_grow(fl.segs, &fl.seg_cap, fl.seg_n + 1, sizeof(Seg));
            fl.segs[fl.seg_n++] = (Seg){prev, d};
            fl.chain[fl.chain_n++] = d;
            prev = d;
        }
        fl.segs = mermaid_grow(fl.segs, &fl.seg_cap, fl.seg_n + 1, sizeof(Seg));
        fl.segs[fl.seg_n++] = (Seg){prev, to};
        fl.chain[fl.chain_n++] = to;
        fl.chain_len[e] = fl.chain_n - fl.chain_first[e];
    }

    /* 4. Ranks as arrays; first order from a DFS in source order. */
    fl.ranks = 0;
    for (int i = 0; i < fl.ln_n; ++i) fl.ranks = SDL_max(fl.ranks, fl.ln[i].rank + 1);
    fl.layer = SDL_calloc((size_t)fl.ranks, sizeof(int *));
    fl.layer_n = SDL_calloc((size_t)fl.ranks, sizeof(int));
    for (int i = 0; i < fl.ln_n; ++i) fl.layer_n[fl.ln[i].rank]++;
    for (int r = 0; r < fl.ranks; ++r) fl.layer[r] = SDL_malloc(sizeof(int) * (size_t)SDL_max(1, fl.layer_n[r])), fl.layer_n[r] = 0;
    {
        /* successors of each LNode, in edge order */
        int *adj_first = SDL_calloc((size_t)fl.ln_n + 2, sizeof(int));
        int *adj = SDL_malloc(sizeof(int) * (size_t)(fl.seg_n + 1));
        for (int i = 0; i < fl.seg_n; ++i) adj_first[fl.segs[i].a + 2]++;
        for (int i = 0; i < fl.ln_n; ++i) adj_first[i + 2] += adj_first[i + 1];
        for (int i = 0; i < fl.seg_n; ++i) adj[adj_first[fl.segs[i].a + 1]++] = fl.segs[i].b;
        bool *seen = SDL_calloc((size_t)fl.ln_n, sizeof(bool));
        int *stack = SDL_malloc(sizeof(int) * (size_t)(fl.ln_n + fl.seg_n + 1));
        float counter = 0;
        for (int root = 0; root < fl.ln_n; ++root) {
            if (seen[root]) continue;
            int sp = 0;
            stack[sp++] = root;
            while (sp) {
                int v = stack[--sp];
                if (seen[v]) continue;
                seen[v] = true;
                fl.ln[v].key = counter++;
                for (int i = adj_first[v + 1] - 1; i >= adj_first[v]; --i) {
                    if (!seen[adj[i]]) stack[sp++] = adj[i];
                }
            }
        }
        SDL_free(seen);
        SDL_free(stack);
        SDL_free(adj);
        SDL_free(adj_first);
        for (int i = 0; i < fl.ln_n; ++i) {
            LNode *n = &fl.ln[i];
            fl.layer[n->rank][fl.layer_n[n->rank]++] = i;
        }
    }
    sort_nodes = fl.ln;
    SDL_qsort(fl.segs, (size_t)fl.seg_n, sizeof(Seg), cmp_seg_rank);
    fl.seg_first = SDL_calloc((size_t)fl.ranks + 1, sizeof(int));
    for (int i = 0, r = 0; r <= fl.ranks; ++r) {
        while (i < fl.seg_n && fl.ln[fl.segs[i].a].rank < r) ++i;
        fl.seg_first[r] = i;
    }
    float *gkey = SDL_calloc((size_t)fl.ln_n * 4, sizeof(float));
    for (int r = 0; r < fl.ranks; ++r) {
        for (int i = 0; i < fl.layer_n[r]; ++i) fl.ln[fl.layer[r][i]].order = i;
        sort_layer(&fl, r, gkey);
    }

    /* 5. Crossings: barycenter sweeps down and up, keep the best order. */
    {
        int *best = SDL_malloc(sizeof(int) * (size_t)fl.ln_n);
        for (int i = 0; i < fl.ln_n; ++i) best[i] = fl.ln[i].order;
        long best_c = count_crossings(&fl);
        float *sum = SDL_malloc(sizeof(float) * (size_t)fl.ln_n * 2);
        float *cnt = sum + fl.ln_n;
        for (int it = 0; it < 24 && best_c > 0; ++it) {
            const bool down = it % 2 == 0;
            for (int step = 1; step < fl.ranks; ++step) {
                const int r = down ? step : fl.ranks - 1 - step;
                for (int i = 0; i < fl.layer_n[r]; ++i) sum[fl.layer[r][i]] = cnt[fl.layer[r][i]] = 0;
                const int s0 = fl.seg_first[r > 0 ? r - 1 : 0], s1 = fl.seg_first[SDL_min(r + 1, fl.ranks)];
                for (int i = s0; i < s1; ++i) {
                    const Seg *sg = &fl.segs[i];
                    if (down && fl.ln[sg->b].rank == r) sum[sg->b] += (float)fl.ln[sg->a].order, cnt[sg->b] += 1;
                    if (!down && fl.ln[sg->a].rank == r) sum[sg->a] += (float)fl.ln[sg->b].order, cnt[sg->a] += 1;
                }
                for (int i = 0; i < fl.layer_n[r]; ++i) {
                    LNode *n = &fl.ln[fl.layer[r][i]];
                    int k = fl.layer[r][i];
                    n->key = cnt[k] > 0 ? sum[k] / cnt[k] : (float)n->order;
                }
                sort_layer(&fl, r, gkey);
            }
            long c = count_crossings(&fl);
            if (c < best_c) {
                best_c = c;
                for (int i = 0; i < fl.ln_n; ++i) best[i] = fl.ln[i].order;
            }
        }
        for (int i = 0; i < fl.ln_n; ++i) fl.ln[i].order = best[i];
        /* back to the best order (through a copy: placing in place would
         * overwrite entries not yet moved) */
        for (int r = 0; r < fl.ranks; ++r) {
            const int n = fl.layer_n[r];
            SDL_memcpy(best, fl.layer[r], sizeof(int) * (size_t)n);
            for (int i = 0; i < n; ++i) fl.layer[r][fl.ln[best[i]].order] = best[i];
        }
        SDL_free(best);
        SDL_free(sum);
    }

    /* 6. Positions along the ranks, then across them. */
    float *ckey = f->subs.n ? cluster_order(&fl, gkey) : NULL;
    flow_coords(&fl, 12);
    if (ckey) separate_clusters(&fl, ckey);
    SDL_free(ckey);
    {
        float v = 0;
        const float gap = (f->subs.n ? 34 : 25) * s;
        float prev_half = 0;
        for (int r = 0; r < fl.ranks; ++r) {
            float half = 0;
            for (int i = 0; i < fl.layer_n[r]; ++i) half = SDL_max(half, fl.ln[fl.layer[r][i]].sv * 0.5f);
            if (r > 0) v += prev_half + gap + half;
            for (int i = 0; i < fl.layer_n[r]; ++i) fl.ln[fl.layer[r][i]].v = v;
            prev_half = half;
        }
    }

    /* 7. To x/y; BT and RL mirror the rank axis. */
    float vmax = 0;
    for (int i = 0; i < fl.ln_n; ++i) vmax = SDL_max(vmax, fl.ln[i].v);
    float (*xy)[2] = SDL_malloc(sizeof(float) * 2 * (size_t)(fl.ln_n + 1));
    for (int i = 0; i < fl.ln_n; ++i) {
        float u = fl.ln[i].u, v = fl.ln[i].v;
        if (f->dir == MERMAID_BT || f->dir == MERMAID_RL) v = vmax - v;
        xy[i][0] = horiz ? v : u;
        xy[i][1] = horiz ? u : v;
    }

    /* Subgraph boxes (back), innermost first so outer ones contain them. */
    if (f->subs.n) {
        float (*box)[4] = SDL_malloc(sizeof(float) * 4 * (size_t)f->subs.n);
        TextBox *titles = SDL_malloc(sizeof(TextBox) * (size_t)f->subs.n);
        int *depth = SDL_calloc((size_t)f->subs.n, sizeof(int));
        int maxd = 0;
        for (int i = 0; i < f->subs.n; ++i) {
            for (int p = f->subs.v[i].parent; p >= 0; p = f->subs.v[p].parent) depth[i]++;
            maxd = SDL_max(maxd, depth[i]);
            box[i][0] = box[i][1] = 1e30f;
            box[i][2] = box[i][3] = -1e30f;
            measure_text(m, f->subs.v[i].title, 0, false, &titles[i]);
        }
        const float pad = 14 * s;
        for (int d = maxd; d >= 0; --d) {
            for (int i = 0; i < f->subs.n; ++i) {
                if (depth[i] != d) continue;
                float *bx = box[i];
                for (int k = 0; k < R; ++k) {
                    const MermaidNode *nd = &f->nodes.v[fl.ln[k].node];
                    if (nd->sub < 0) continue;
                    bool inside = false;
                    for (int q = nd->sub; q >= 0 && !inside; q = f->subs.v[q].parent) inside = q == i;
                    if (!inside) continue;
                    bx[0] = SDL_min(bx[0], xy[k][0] - fl.ln[k].w * 0.5f - pad);
                    bx[1] = SDL_min(bx[1], xy[k][1] - fl.ln[k].h * 0.5f - pad);
                    bx[2] = SDL_max(bx[2], xy[k][0] + fl.ln[k].w * 0.5f + pad);
                    bx[3] = SDL_max(bx[3], xy[k][1] + fl.ln[k].h * 0.5f + pad);
                }
                for (int c = 0; c < f->subs.n; ++c) {
                    if (f->subs.v[c].parent != i || box[c][0] > box[c][2]) continue;
                    bx[0] = SDL_min(bx[0], box[c][0] - pad);
                    bx[1] = SDL_min(bx[1], box[c][1] - pad);
                    bx[2] = SDL_max(bx[2], box[c][2] + pad);
                    bx[3] = SDL_max(bx[3], box[c][3] + pad);
                }
                if (bx[0] > bx[2]) continue;
                bx[1] -= titles[i].h + 2 * s;
                float tw = titles[i].w + 2 * pad;
                if (bx[2] - bx[0] < tw) {
                    float grow = (tw - (bx[2] - bx[0])) * 0.5f;
                    bx[0] -= grow, bx[2] += grow;
                }
            }
        }
        for (int d = 0; d <= maxd; ++d) {
            for (int i = 0; i < f->subs.n; ++i) {
                if (depth[i] != d || box[i][0] > box[i][2]) continue;
                MermaidPrim *p = add_rect(b, LAYER_BACK, box[i][0], box[i][1], box[i][2] - box[i][0], box[i][3] - box[i][1],
                                          MERMAID_CLUSTER_FILL, MERMAID_CLUSTER_STROKE);
                (void)p;
                add_text(b, &titles[i], (box[i][0] + box[i][2]) * 0.5f, box[i][1] + 6 * s + titles[i].h * 0.5f,
                         role(MERMAID_TEXT), false);
            }
        }
        SDL_free(box);
        SDL_free(titles);
        SDL_free(depth);
    }

    /* Nodes. */
    for (int k = 0; k < R; ++k) {
        const LNode *ln = &fl.ln[k];
        const MermaidNode *nd = &f->nodes.v[ln->node];
        MermaidPrim *p = add_prim(b, LAYER_NODES, MERMAID_PRIM_SHAPE);
        p->shape = (uint8_t)nd->shape;
        p->x = xy[k][0] - ln->w * 0.5f;
        p->y = xy[k][1] - ln->h * 0.5f;
        p->w = ln->w;
        p->h = ln->h;
        const bool note = nd->shape == MERMAID_NOTE;
        p->fill = nd->style.set & MERMAID_SET_FILL ? custom(nd->style.fill) : role(note ? MERMAID_NOTE_FILL : MERMAID_NODE_FILL);
        p->stroke = nd->style.set & MERMAID_SET_STROKE ? custom(nd->style.stroke) : role(note ? MERMAID_NOTE_STROKE : MERMAID_NODE_STROKE);
        if (nd->style.set & MERMAID_SET_WIDTH) p->stroke_w = nd->style.stroke_w * s;
        p->dashed = nd->style.dashed;
        const MermaidPaint text_color = nd->style.set & MERMAID_SET_COLOR ? custom(nd->style.color) : role(MERMAID_TEXT);
        if (cbox && nd->shape == MERMAID_CLASS) {
            const ClassBox *cb = &cbox[ln->node];
            const float x0 = p->x, y0 = p->y, w = p->w, px = 12 * s, py = 7 * s;
            const float y1 = y0 + cb->head_h, y2 = y1 + cb->attrs_h;
            const MermaidPaint line = p->stroke;
            const float lw = p->stroke_w;
            MermaidPrim *l1 = add_line(b, LAYER_NODES, x0, y1, x0 + w, y1, MERMAID_NODE_STROKE);
            l1->stroke = line, l1->stroke_w = lw;
            MermaidPrim *l2 = add_line(b, LAYER_NODES, x0, y2, x0 + w, y2, MERMAID_NODE_STROKE);
            l2->stroke = line, l2->stroke_w = lw;
            const float cx = x0 + w * 0.5f;
            add_text(b, &cb->stereo, cx, y0 + py + cb->stereo.h * 0.5f, text_color, 0);
            add_text(b, &cb->name, cx, y0 + py + cb->stereo.h + cb->name.h * 0.5f, text_color, 0);
            add_text_left(b, &cb->attrs, x0 + px, y1 + py, text_color, 0);
            add_text_left(b, &cb->methods, x0 + px, y2 + py, text_color, 0);
            continue;
        }
        float ty = xy[k][1];
        if (nd->shape == MERMAID_CYLINDER) ty += cyl_ry(ln->w, ln->h, s) * 0.5f;
        add_text(b, &ln->text, xy[k][0], ty, text_color, false);
    }

    /* Edges. */
    float poly[2 * 128];
    for (int e = 0; e < E; ++e) {
        const MermaidEdge *ed = &f->edges.v[e];
        int a = node_ln[ed->from], c = node_ln[ed->to];
        if (a < 0 || c < 0 || ed->line == MERMAID_INVISIBLE) continue;
        float ctl[2 * 64];
        int n = 0;
        if (a == c) {
            /* Self loop on the right (top for LR graphs) of the node. */
            const LNode *ln = &fl.ln[a];
            const MermaidNode *nd = &f->nodes.v[ln->node];
            const float cx = xy[a][0], cy = xy[a][1], o = 22 * s;
            if (!horiz) {
                const float r = cx + ln->w * 0.5f + o, dy = ln->h * 0.25f;
                const float pts[8] = {cx, cy - dy, r, cy - dy - 6 * s, r, cy + dy + 6 * s, cx, cy + dy};
                SDL_memcpy(ctl, pts, sizeof pts);
            } else {
                const float t = cy - ln->h * 0.5f - o, dx = ln->w * 0.25f;
                const float pts[8] = {cx - dx, cy, cx - dx - 6 * s, t, cx + dx + 6 * s, t, cx + dx, cy};
                SDL_memcpy(ctl, pts, sizeof pts);
            }
            /* the ends start inside the node: move them out to its outline */
            int pn = mermaid_shape_outline(nd->shape, cx - ln->w * 0.5f, cy - ln->h * 0.5f, ln->w, ln->h, s, poly, 128);
            float sx = ctl[2], sy = ctl[3], ex = ctl[4], ey = ctl[5];
            clip_poly(poly, pn, ctl[0], ctl[1], &sx, &sy);
            clip_poly(poly, pn, ctl[6], ctl[7], &ex, &ey);
            ctl[0] = sx, ctl[1] = sy, ctl[6] = ex, ctl[7] = ey;
            emit_edge_path(b, &fl, e, (float (*)[2])ctl, 4);
            if (ed->label) {
                TextBox t;
                measure_text(m, ed->label, 200 * s, false, &t);
                float lx = !horiz ? cx + ln->w * 0.5f + o + 6 * s + t.w * 0.5f : cx;
                float ly = !horiz ? cy : cy - ln->h * 0.5f - o - 6 * s - t.h * 0.5f;
                add_rect(b, LAYER_FRONT, lx - t.w * 0.5f - 4 * s, ly - t.h * 0.5f - 2 * s, t.w + 8 * s, t.h + 4 * s,
                         MERMAID_LABEL_BG, MERMAID_NONE);
                add_text(b, &t, lx, ly, role(MERMAID_TEXT), false);
            }
            continue;
        }
        const int first = fl.chain_first[e], len = SDL_min(fl.chain_len[e], 64);
        for (int i = 0; i < len; ++i) {
            int k = fl.chain[first + (fl.rev[e] ? len - 1 - i : i)];
            ctl[2 * n] = xy[k][0];
            ctl[2 * n + 1] = xy[k][1];
            ++n;
            const LNode *ln = &fl.ln[k];
            if (ln->label) {
                const float lw = ln->text.w + 8 * s, lh = ln->text.h + 4 * s;
                add_rect(b, LAYER_FRONT, xy[k][0] - lw * 0.5f, xy[k][1] - lh * 0.5f, lw, lh, MERMAID_LABEL_BG, MERMAID_NONE);
                add_text(b, &ln->text, xy[k][0], xy[k][1], role(MERMAID_TEXT), false);
            }
        }
        /* Ends on the node outlines. */
        for (int end = 0; end < 2; ++end) {
            int k = end ? c : a;
            const LNode *ln = &fl.ln[k];
            const MermaidNode *nd = &f->nodes.v[ln->node];
            int pn = mermaid_shape_outline(nd->shape, xy[k][0] - ln->w * 0.5f, xy[k][1] - ln->h * 0.5f, ln->w, ln->h, s, poly, 128);
            int i0 = end ? n - 1 : 0, i1 = end ? n - 2 : 1;
            float px = ctl[2 * i1], py = ctl[2 * i1 + 1];
            clip_poly(poly, pn, ctl[2 * i0], ctl[2 * i0 + 1], &px, &py);
            ctl[2 * i0] = px, ctl[2 * i0 + 1] = py;
        }
        emit_edge_path(b, &fl, e, (float (*)[2])ctl, n);
        if (ed->label_from) end_label(b, ed->label_from, ctl[0], ctl[1], ctl[2], ctl[3]);
        if (ed->label_to) end_label(b, ed->label_to, ctl[2 * (n - 1)], ctl[2 * (n - 1) + 1], ctl[2 * (n - 2)], ctl[2 * (n - 2) + 1]);
    }

    SDL_free(gkey);
    SDL_free(xy);
    for (int r = 0; r < fl.ranks; ++r) SDL_free(fl.layer[r]);
    SDL_free(fl.layer);
    SDL_free(fl.layer_n);
    SDL_free(fl.ln);
    SDL_free(fl.segs);
    SDL_free(fl.seg_first);
    SDL_free(fl.chain);
    SDL_free(fl.chain_first);
    SDL_free(fl.chain_len);
    SDL_free(fl.rev);
    SDL_free(node_ln);
    SDL_free(cbox);
    return true;
}

static void emit_edge_path(Builder *b, Flow *fl, int e, float (*xy)[2], int npts)
{
    const MermaidEdge *ed = &fl->f->edges.v[e];
    const float s = fl->s;
    int first = add_spline(b, &xy[0][0], npts);
    MermaidPrim *p = add_prim(b, LAYER_EDGES, MERMAID_PRIM_PATH);
    p->first_pt = first;
    p->npts = b->sc->pts.n / 2 - first;
    p->stroke = ed->style.set & MERMAID_SET_STROKE ? custom(ed->style.stroke) : role(MERMAID_LINE);
    p->stroke_w = ed->line == MERMAID_THICK ? 3.0f * s : 1.5f * s;
    if (ed->style.set & MERMAID_SET_WIDTH) p->stroke_w = ed->style.stroke_w * s;
    p->dashed = ed->line == MERMAID_DOTTED || ed->style.dashed;
    p->head0 = (uint8_t)ed->head_from;
    p->head1 = (uint8_t)ed->head_to;
}

/* ------------------------------------------------------------ sequence -- */

typedef struct Frame {
    int event;
    float x0, x1;             /* horizontal extent from what is inside */
    float y0;
    int depth;
    int slot;                 /* reserved prim index in LAYER_BACK */
} Frame;

static bool layout_sequence(MermaidDoc *doc, const MermaidMetrics *m, Builder *b)
{
    const MermaidSeq *sq = &doc->seq;
    const float s = m->scale;
    const int A = sq->actors.n, E = sq->events.n;
    TextBox *at = SDL_calloc((size_t)A, sizeof(TextBox));
    float *aw = SDL_calloc((size_t)A * 3, sizeof(float));
    float *ah = aw + A, *cx = ah + A;
    float head_h = 0;
    const float fig_h = 42 * s; /* stick figure */
    for (int i = 0; i < A; ++i) {
        measure_text(m, sq->actors.v[i].label, 0, false, &at[i]);
        if (sq->actors.v[i].stick) {
            aw[i] = SDL_max(at[i].w, 50 * s);
            ah[i] = fig_h + 6 * s + at[i].h;
        } else {
            aw[i] = SDL_max(at[i].w + 32 * s, 100 * s);
            ah[i] = at[i].h + 26 * s;
        }
        head_h = SDL_max(head_h, ah[i]);
    }
    for (int i = 0; i < A; ++i) cx[i] = i ? cx[i - 1] + aw[i - 1] * 0.5f + 44 * s + aw[i] * 0.5f : aw[0] * 0.5f;

    /* Event texts, and room between columns for them. */
    TextBox *et = SDL_calloc((size_t)E + 1, sizeof(TextBox));
    float extra_right = 0, extra_left = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < E; ++i) {
            const MermaidSeqEvent *ev = &sq->events.v[i];
            if (pass == 0) {
                if (ev->kind == MERMAID_SEQ_MESSAGE) {
                    measure_text(m, ev->text, 0, false, &et[i]);
                } else if (ev->kind == MERMAID_SEQ_NOTE) {
                    measure_text(m, ev->text, 220 * s, false, &et[i]);
                } else if (ev->kind == MERMAID_SEQ_BLOCK || ev->kind == MERMAID_SEQ_ELSE) {
                    measure_text(m, ev->text, 0, false, &et[i]);
                }
            }
            int lo, hi;
            float need;
            if (ev->kind == MERMAID_SEQ_MESSAGE && ev->a != ev->b) {
                lo = SDL_min(ev->a, ev->b), hi = SDL_max(ev->a, ev->b);
                need = et[i].w + 28 * s + (ev->number ? 22 * s : 0);
            } else if (ev->kind == MERMAID_SEQ_MESSAGE) {
                lo = ev->a, hi = ev->a + 1;
                need = et[i].w + 50 * s;
            } else if (ev->kind == MERMAID_SEQ_NOTE && ev->note_pos == MERMAID_NOTE_RIGHT) {
                lo = ev->a, hi = ev->a + 1;
                need = et[i].w + 20 * s + 24 * s;
            } else if (ev->kind == MERMAID_SEQ_NOTE && ev->note_pos == MERMAID_NOTE_LEFT) {
                lo = ev->a - 1, hi = ev->a;
                need = et[i].w + 20 * s + 24 * s;
                if (lo < 0) { extra_left = SDL_max(extra_left, need - aw[0] * 0.5f); continue; }
            } else if (ev->kind == MERMAID_SEQ_NOTE && ev->a != ev->b) {
                lo = SDL_min(ev->a, ev->b), hi = SDL_max(ev->a, ev->b);
                need = et[i].w + 20 * s - 50 * s;
            } else {
                continue;
            }
            if (hi >= A) {
                extra_right = SDL_max(extra_right, need - aw[A - 1] * 0.5f);
                continue;
            }
            float have = cx[hi] - cx[lo];
            if (have < need) {
                for (int k = hi; k < A; ++k) cx[k] += need - have;
            }
        }
    }
    const float x_shift = SDL_max(0.0f, extra_left);
    for (int i = 0; i < A; ++i) cx[i] += x_shift;

    float top = 0;
    TextBox title;
    measure_text(m, doc->title, 0, true, &title);
    if (title.count) {
        float right = cx[A - 1] + aw[A - 1] * 0.5f + extra_right;
        add_text(b, &title, (x_shift + right) * 0.5f - x_shift * 0.5f, title.h * 0.5f, role(MERMAID_TEXT), true);
        top = title.h + 14 * s;
    }

    /* Lifelines first (filled in at the end), behind everything. */
    const int life_slot = b->layer[LAYER_BACK].n;
    for (int i = 0; i < A; ++i) add_prim(b, LAYER_BACK, MERMAID_PRIM_PATH);

    /* Horizontal extent of each block from what is inside it. */
    float (*fx)[2] = SDL_malloc(sizeof(float) * 2 * (size_t)(E + 1));
    {
        int stack[64], sp = 0;
        for (int i = 0; i < E; ++i) {
            const MermaidSeqEvent *ev = &sq->events.v[i];
            float x0 = 1e30f, x1 = -1e30f;
            if (ev->kind == MERMAID_SEQ_MESSAGE) {
                x0 = SDL_min(cx[ev->a], cx[ev->b]);
                x1 = SDL_max(cx[ev->a], cx[ev->b]);
                if (ev->a == ev->b) x1 = cx[ev->a] + 40 * s + et[i].w;
            } else if (ev->kind == MERMAID_SEQ_NOTE) {
                float w = et[i].w + 20 * s;
                if (ev->note_pos == MERMAID_NOTE_RIGHT) x0 = cx[ev->a], x1 = cx[ev->a] + 12 * s + w;
                else if (ev->note_pos == MERMAID_NOTE_LEFT) x0 = cx[ev->a] - 12 * s - w, x1 = cx[ev->a];
                else {
                    float l = SDL_min(cx[ev->a], cx[ev->b]) - 25 * s, r = SDL_max(cx[ev->a], cx[ev->b]) + 25 * s;
                    if (r - l < w) { float g = (w - (r - l)) * 0.5f; l -= g, r += g; }
                    x0 = l, x1 = r;
                }
            } else if (ev->kind == MERMAID_SEQ_BLOCK) {
                fx[i][0] = 1e30f, fx[i][1] = -1e30f;
                if (sp < 64) stack[sp++] = i;
                continue;
            } else if (ev->kind == MERMAID_SEQ_END) {
                if (sp == 0) continue;
                int bi = stack[--sp];
                if (fx[bi][0] > fx[bi][1]) fx[bi][0] = cx[0] - 40 * s, fx[bi][1] = cx[A - 1] + 40 * s;
                else fx[bi][0] -= 28 * s, fx[bi][1] += 28 * s;
                /* room for the label tab and condition */
                float tw = (sq->events.v[bi].keyword ? m->text_w(m->ctx, sq->events.v[bi].keyword, SDL_strlen(sq->events.v[bi].keyword), true) : 0) +
                           et[bi].w + 50 * s;
                if (fx[bi][1] - fx[bi][0] < tw) fx[bi][1] = fx[bi][0] + tw;
                x0 = fx[bi][0] - 2 * s, x1 = fx[bi][1] + 2 * s;
                if (sp == 0) continue;
                /* the inner frame widens the outer one */
                int ob = stack[sp - 1];
                fx[ob][0] = SDL_min(fx[ob][0], x0 + 28 * s - 10 * s);
                fx[ob][1] = SDL_max(fx[ob][1], x1 - 28 * s + 10 * s);
                continue;
            } else {
                continue;
            }
            for (int k = 0; k < sp; ++k) {
                fx[stack[k]][0] = SDL_min(fx[stack[k]][0], x0);
                fx[stack[k]][1] = SDL_max(fx[stack[k]][1], x1);
            }
        }
        while (sp > 0) {
            int bi = stack[--sp];
            if (fx[bi][0] > fx[bi][1]) fx[bi][0] = cx[0] - 40 * s, fx[bi][1] = cx[A - 1] + 40 * s;
        }
    }

    /* Walk down the events. */
    float y = top + head_h + 18 * s;
    int act_depth[256];
    float act_start[256][8];
    const int AA = SDL_min(A, 256);
    SDL_memset(act_depth, 0, sizeof act_depth);
    Frame frames[64];
    int fsp = 0;
    const float act_w = 10 * s;
#define ACT_OFF(i) (act_depth[i] > 0 ? (float)(act_depth[i]) * act_w * 0.5f : 0.0f)
    for (int i = 0; i < E; ++i) {
        const MermaidSeqEvent *ev = &sq->events.v[i];
        switch (ev->kind) {
        case MERMAID_SEQ_MESSAGE: {
            const int a = ev->a, c = ev->b;
            if (a != c) {
                const float dir = cx[c] > cx[a] ? 1.0f : -1.0f;
                float x0 = cx[a] + dir * (a < AA ? ACT_OFF(a) : 0);
                y += et[i].h + 6 * s;
                add_text(b, &et[i], (cx[a] + cx[c]) * 0.5f, y - et[i].h * 0.5f - 4 * s, role(MERMAID_TEXT), false);
                /* the target lights up before the arrow arrives */
                if (ev->act_to > 0 && c < AA && act_depth[c] < 8) act_start[c][act_depth[c]++] = y - 2 * s;
                float x1 = cx[c] - dir * (c < AA ? ACT_OFF(c) : 0);
                MermaidPrim *p = add_line(b, LAYER_EDGES, x0, y, x1, y, MERMAID_LINE);
                p->stroke_w = 1.5f * s;
                p->dashed = ev->line == MERMAID_DOTTED;
                p->head1 = (uint8_t)ev->head;
                if (ev->head_both) p->head0 = (uint8_t)ev->head;
                if (ev->number) {
                    const float r = 9 * s;
                    MermaidPrim *dot = add_prim(b, LAYER_NODES, MERMAID_PRIM_SHAPE);
                    dot->shape = MERMAID_CIRCLE;
                    dot->x = x0 - r, dot->y = y - r, dot->w = dot->h = 2 * r;
                    dot->fill = role(MERMAID_LINE);
                    dot->stroke = role(MERMAID_NONE);
                    char buf[12];
                    SDL_snprintf(buf, sizeof buf, "%d", ev->number);
                    char *txt = mermaid_strndup(&doc->arena, buf, SDL_strlen(buf));
                    TextBox nt;
                    measure_text(m, txt, 0, false, &nt);
                    add_text(b, &nt, x0, y, role(MERMAID_BG), false);
                }
                y += 14 * s;
            } else {
                const float x0 = cx[a] + (a < AA ? ACT_OFF(a) : 0);
                y += 4 * s;
                add_text_left(b, &et[i], x0 + 10 * s, y, role(MERMAID_TEXT), false);
                y += et[i].h + 4 * s;
                const float h = 22 * s, w = 34 * s;
                MermaidPrim *p = add_prim(b, LAYER_EDGES, MERMAID_PRIM_PATH);
                p->first_pt = add_pt(b, x0, y);
                add_pt(b, x0 + w, y);
                add_pt(b, x0 + w, y + h);
                add_pt(b, x0 + 2 * s, y + h);
                p->npts = 4;
                p->stroke = role(MERMAID_LINE);
                p->stroke_w = 1.5f * s;
                p->dashed = ev->line == MERMAID_DOTTED;
                p->head1 = (uint8_t)ev->head;
                y += h + 14 * s;
            }
            if (ev->act_from < 0 && a < AA && act_depth[a] > 0) {
                float y0 = act_start[a][--act_depth[a]];
                float ox = (float)act_depth[a] * act_w * 0.5f;
                add_rect(b, LAYER_EDGES, cx[a] - act_w * 0.5f + ox, y0, act_w, SDL_max(y - 14 * s - y0, 8 * s),
                         MERMAID_ACTIVATION_FILL, MERMAID_NODE_STROKE);
            }
            break;
        }
        case MERMAID_SEQ_ACTIVATE:
            if (ev->a < AA && act_depth[ev->a] < 8) act_start[ev->a][act_depth[ev->a]++] = y - 14 * s;
            break;
        case MERMAID_SEQ_DEACTIVATE:
            if (ev->a < AA && act_depth[ev->a] > 0) {
                float y0 = act_start[ev->a][--act_depth[ev->a]];
                float ox = (float)act_depth[ev->a] * act_w * 0.5f;
                add_rect(b, LAYER_EDGES, cx[ev->a] - act_w * 0.5f + ox, y0, act_w, SDL_max(y - 10 * s - y0, 8 * s),
                         MERMAID_ACTIVATION_FILL, MERMAID_NODE_STROKE);
            }
            break;
        case MERMAID_SEQ_NOTE: {
            const float w = et[i].w + 20 * s, h = et[i].h + 14 * s;
            float x0;
            if (ev->note_pos == MERMAID_NOTE_RIGHT) x0 = cx[ev->a] + 12 * s;
            else if (ev->note_pos == MERMAID_NOTE_LEFT) x0 = cx[ev->a] - 12 * s - w;
            else {
                float l = SDL_min(cx[ev->a], cx[ev->b]) - 25 * s, r = SDL_max(cx[ev->a], cx[ev->b]) + 25 * s;
                if (ev->a == ev->b) l = cx[ev->a] - SDL_max(w, 60 * s) * 0.5f, r = cx[ev->a] + SDL_max(w, 60 * s) * 0.5f;
                if (r - l < w) { float g = (w - (r - l)) * 0.5f; l -= g, r += g; }
                x0 = l;
                const float ww = r - l;
                add_rect(b, LAYER_NODES, x0, y, ww, h, MERMAID_NOTE_FILL, MERMAID_NOTE_STROKE);
                add_text(b, &et[i], x0 + ww * 0.5f, y + h * 0.5f, role(MERMAID_TEXT), false);
                y += h + 12 * s;
                break;
            }
            add_rect(b, LAYER_NODES, x0, y, w, h, MERMAID_NOTE_FILL, MERMAID_NOTE_STROKE);
            add_text(b, &et[i], x0 + w * 0.5f, y + h * 0.5f, role(MERMAID_TEXT), false);
            y += h + 12 * s;
            break;
        }
        case MERMAID_SEQ_BLOCK: {
            if (fsp >= 64) break;
            Frame *fr = &frames[fsp++];
            fr->event = i;
            fr->x0 = fx[i][0];
            fr->x1 = fx[i][1];
            fr->y0 = y;
            fr->depth = fsp - 1;
            fr->slot = b->layer[LAYER_BACK].n;
            add_prim(b, LAYER_BACK, MERMAID_PRIM_SHAPE); /* filled in at its end */
            if (ev->keyword) {
                TextBox kw;
                measure_text(m, ev->keyword, 0, true, &kw);
                const float th = kw.h + 6 * s, tw = kw.w + 16 * s;
                /* the label tab: a rectangle with its bottom-right corner cut */
                MermaidPrim *p = add_prim(b, LAYER_NODES, MERMAID_PRIM_PATH);
                p->first_pt = add_pt(b, fr->x0, y);
                add_pt(b, fr->x0 + tw, y);
                add_pt(b, fr->x0 + tw, y + th - 6 * s);
                add_pt(b, fr->x0 + tw - 6 * s, y + th);
                add_pt(b, fr->x0, y + th);
                p->npts = 5;
                p->closed = true;
                p->fill = role(MERMAID_FRAME_LABEL);
                p->stroke = role(MERMAID_FRAME_STROKE);
                add_text(b, &kw, fr->x0 + tw * 0.5f, y + th * 0.5f, role(MERMAID_TEXT), true);
                if (et[i].count) {
                    /* "[condition]" centred in the rest of the frame */
                    char *cond = mermaid_alloc(&doc->arena, SDL_strlen(ev->text) + 3);
                    SDL_snprintf(cond, SDL_strlen(ev->text) + 3, "[%s]", ev->text);
                    TextBox ct;
                    measure_text(m, cond, 0, false, &ct);
                    float mid = (fr->x0 + tw + fr->x1) * 0.5f;
                    add_text(b, &ct, mid, y + th * 0.5f + (ct.h - kw.h) * 0.5f, role(MERMAID_TEXT), false);
                    y += SDL_max(th, ct.h + 6 * s);
                } else {
                    y += th;
                }
                y += 10 * s;
            } else {
                y += 8 * s;
            }
            break;
        }
        case MERMAID_SEQ_ELSE: {
            if (fsp == 0) break;
            const Frame *fr = &frames[fsp - 1];
            y += 4 * s;
            MermaidPrim *p = add_line(b, LAYER_NODES, fr->x0, y, fr->x1, y, MERMAID_FRAME_STROKE);
            p->dashed = true;
            if (et[i].count) {
                char *cond = mermaid_alloc(&doc->arena, SDL_strlen(ev->text) + 3);
                SDL_snprintf(cond, SDL_strlen(ev->text) + 3, "[%s]", ev->text);
                TextBox ct;
                measure_text(m, cond, 0, false, &ct);
                add_text(b, &ct, (fr->x0 + fr->x1) * 0.5f, y + 4 * s + ct.h * 0.5f, role(MERMAID_TEXT), false);
                y += ct.h + 8 * s;
            }
            y += 10 * s;
            break;
        }
        case MERMAID_SEQ_END: {
            if (fsp == 0) break;
            Frame *fr = &frames[--fsp];
            const MermaidSeqEvent *bev = &sq->events.v[fr->event];
            MermaidPrim *p = &b->layer[LAYER_BACK].v[fr->slot];
            p->shape = MERMAID_RECT;
            p->x = fr->x0;
            p->y = fr->y0;
            p->w = fr->x1 - fr->x0;
            p->h = y - fr->y0;
            p->stroke_w = s;
            if (bev->keyword) {
                p->fill = role(MERMAID_NONE);
                p->stroke = role(MERMAID_FRAME_STROKE);
            } else {
                /* translucent, so text stays readable in both themes */
                uint32_t c = bev->rect_color;
                if ((c & 0xFF) > 0x50) c = (c & 0xFFFFFF00u) | 0x50;
                p->fill = custom(c);
                p->stroke = role(MERMAID_NONE);
            }
            y += 12 * s;
            break;
        }
        }
    }
    /* Unclosed activations end here. */
    for (int a = 0; a < AA; ++a) {
        while (act_depth[a] > 0) {
            float y0 = act_start[a][--act_depth[a]];
            float ox = (float)act_depth[a] * act_w * 0.5f;
            add_rect(b, LAYER_EDGES, cx[a] - act_w * 0.5f + ox, y0, act_w, SDL_max(y - y0, 8 * s),
                     MERMAID_ACTIVATION_FILL, MERMAID_NODE_STROKE);
        }
    }
#undef ACT_OFF
    y += 6 * s;

    /* Participants at the top and the bottom, lifelines between. */
    for (int i = 0; i < A; ++i) {
        MermaidPrim *life = &b->layer[LAYER_BACK].v[life_slot + i];
        life->first_pt = add_pt(b, cx[i], top + head_h);
        add_pt(b, cx[i], y);
        life->npts = 2;
        life->stroke = role(MERMAID_FRAME_STROKE);
        life->stroke_w = s;
        for (int end = 0; end < 2; ++end) {
            float y0 = end ? y : top + head_h - ah[i];
            if (sq->actors.v[i].stick) {
                /* head, body, arms, legs */
                const float hx = cx[i], hy = y0 + 7 * s, r = 7 * s;
                if (end) y0 = y;
                float fy = end ? y : top + head_h - ah[i];
                MermaidPrim *hd = add_prim(b, LAYER_NODES, MERMAID_PRIM_SHAPE);
                hd->shape = MERMAID_CIRCLE;
                hd->x = hx - r, hd->y = fy, hd->w = hd->h = 2 * r;
                hd->fill = role(MERMAID_NODE_FILL);
                hd->stroke = role(MERMAID_NODE_STROKE);
                hd->stroke_w = 1.5f * s;
                (void)hy;
                const float neck = fy + 2 * r, hip = fy + 28 * s, foot = fy + fig_h;
                MermaidPrim *ln;
                ln = add_line(b, LAYER_NODES, hx, neck, hx, hip, MERMAID_NODE_STROKE); ln->stroke_w = 1.5f * s;
                ln = add_line(b, LAYER_NODES, hx - 14 * s, neck + 7 * s, hx + 14 * s, neck + 7 * s, MERMAID_NODE_STROKE); ln->stroke_w = 1.5f * s;
                MermaidPrim *legs = add_prim(b, LAYER_NODES, MERMAID_PRIM_PATH);
                legs->first_pt = add_pt(b, hx - 12 * s, foot);
                add_pt(b, hx, hip);
                add_pt(b, hx + 12 * s, foot);
                legs->npts = 3;
                legs->stroke = role(MERMAID_NODE_STROKE);
                legs->stroke_w = 1.5f * s;
                add_text(b, &at[i], hx, foot + 6 * s + at[i].h * 0.5f, role(MERMAID_TEXT), false);
            } else {
                const float h = at[i].h + 26 * s;
                const float by = end ? y : top + head_h - h;
                add_rect(b, LAYER_NODES, cx[i] - aw[i] * 0.5f, by, aw[i], h, MERMAID_NODE_FILL, MERMAID_NODE_STROKE);
                add_text(b, &at[i], cx[i], by + h * 0.5f, role(MERMAID_TEXT), false);
            }
        }
    }
    SDL_free(fx);
    SDL_free(et);
    SDL_free(at);
    SDL_free(aw);
    return true;
}

/* --------------------------------------------------------------- gantt -- */

static void civil_from_days(double days, int *y, unsigned *m, unsigned *d)
{
    long z = (long)SDL_floor(days) + 719468;
    const long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)yoe + (int)era * 400 + (*m <= 2);
}

static double days_of(int y, int m, int d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return (double)era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

/* An axis label in the chart's axisFormat (strftime-like). */
static size_t gantt_format(const MermaidGantt *g, double t, char *out, size_t cap)
{
    static const char *mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const char *monl[] = {"January", "February", "March", "April", "May", "June", "July",
                                 "August", "September", "October", "November", "December"};
    static const char *wd[] = {"Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed"};
    static const char *wdl[] = {"Thursday", "Friday", "Saturday", "Sunday", "Monday", "Tuesday", "Wednesday"};
    const char *f = g->axis_format ? g->axis_format : (g->numeric ? "%s" : "%Y-%m-%d");
    /* numeric charts count seconds from 0 */
    const double days = g->numeric ? t / 86400.0 : t;
    int y;
    unsigned mo, d;
    civil_from_days(days, &y, &mo, &d);
    const double frac = days - SDL_floor(days);
    const int secs = (int)SDL_lround(frac * 86400.0) % 86400;
    const long dn = (long)SDL_floor(days);
    const int wday = (int)(((dn % 7) + 7) % 7);
    size_t o = 0;
#define PUT(...) do { if (o < cap) o += (size_t)SDL_snprintf(out + o, cap - o, __VA_ARGS__); } while (0)
    for (; *f && o + 1 < cap; ++f) {
        if (*f != '%' || !f[1]) { out[o++] = *f; continue; }
        ++f;
        if (*f == '-' && f[1]) ++f; /* %-d: no padding (we pad only where asked) */
        switch (*f) {
        case 'Y': PUT("%d", y); break;
        case 'y': PUT("%02d", ((y % 100) + 100) % 100); break;
        case 'm': PUT("%02u", mo); break;
        case 'd': PUT("%02u", d); break;
        case 'e': PUT("%u", d); break;
        case 'b': PUT("%s", mon[mo - 1]); break;
        case 'B': PUT("%s", monl[mo - 1]); break;
        case 'a': PUT("%s", wd[wday]); break;
        case 'A': PUT("%s", wdl[wday]); break;
        case 'H': PUT("%02d", secs / 3600); break;
        case 'I': PUT("%02d", (secs / 3600 + 11) % 12 + 1); break;
        case 'p': PUT("%s", secs < 43200 ? "AM" : "PM"); break;
        case 'M': PUT("%02d", secs / 60 % 60); break;
        case 'S': PUT("%02d", secs % 60); break;
        case 'L': PUT("%03d", (int)SDL_lround(SDL_fmod(t * (g->numeric ? 1000.0 : 86400000.0), 1000.0))); break;
        case 'j': PUT("%03d", (int)(dn - (long)days_of(y, 1, 1)) + 1); break;
        case 's': {
            const double v = (g->numeric ? t : t * 86400.0) + 0.0;
            if (SDL_fabs(v - SDL_round(v)) < 1e-6) PUT("%.0f", v);
            else PUT("%g", v);
            break;
        }
        case '%': out[o++] = '%'; break;
        default: PUT("%%%c", *f); break;
        }
    }
#undef PUT
    if (o >= cap) o = cap - 1;
    out[o] = 0;
    return o;
}

/* Tick positions from t0 to t1, at most `max` of them, on round values. */
static int gantt_ticks(const MermaidGantt *g, double t0, double t1, int max, double *ticks, int cap)
{
    const double span = SDL_max(t1 - t0, 1e-9);
    int n = 0;
    if (g->numeric) {
        double raw = span / SDL_max(1, max);
        double mag = SDL_pow(10, SDL_floor(SDL_log10(raw)));
        double step = mag;
        if (raw / mag > 5) step = 10 * mag;
        else if (raw / mag > 2) step = 5 * mag;
        else if (raw / mag > 1) step = 2 * mag;
        for (double t = SDL_ceil(t0 / step - 1e-9) * step; t <= t1 + step * 1e-6 && n < cap; t += step) ticks[n++] = t;
        return n;
    }
    /* days: 1, 2, 7, 14 days, then 1, 2, 3, 6 months, then years */
    static const int day_steps[] = {1, 2, 7, 14};
    for (size_t i = 0; i < SDL_arraysize(day_steps); ++i) {
        if (span / day_steps[i] <= max) {
            const double step = day_steps[i];
            double first = SDL_ceil(t0 - 1e-9);
            if (step == 7 || step == 14) {
                /* Mondays: day 4 since 1970 was a Monday */
                double k = SDL_ceil((t0 - 4) / 7 - 1e-9);
                first = 4 + k * 7;
            }
            for (double t = first; t <= t1 + 1e-6 && n < cap; t += step) ticks[n++] = t;
            return n;
        }
    }
    static const int month_steps[] = {1, 2, 3, 6, 12, 24, 60, 120};
    int ms = 120;
    for (size_t i = 0; i < SDL_arraysize(month_steps); ++i) {
        if (span / (30.44 * month_steps[i]) <= max) { ms = month_steps[i]; break; }
    }
    int y;
    unsigned mo, d;
    civil_from_days(t0, &y, &mo, &d);
    int months = y * 12 + (int)mo - 1;
    if (d > 1 || t0 > days_of(y, (int)mo, 1)) months++;
    months = (months + ms - 1) / ms * ms;
    for (;; months += ms) {
        double t = days_of(months / 12, months % 12 + 1, 1);
        if (t > t1 + 1e-6 || n >= cap) break;
        ticks[n++] = t;
    }
    return n;
}

static bool layout_gantt(MermaidDoc *doc, const MermaidMetrics *m, Builder *b)
{
    const MermaidGantt *g = &doc->gantt;
    const float s = m->scale;
    const int T = g->tasks.n;
    double t0 = 1e300, t1 = -1e300;
    for (int i = 0; i < T; ++i) t0 = SDL_min(t0, g->tasks.v[i].start), t1 = SDL_max(t1, g->tasks.v[i].end);
    if (!(t1 > t0)) t1 = t0 + (g->numeric ? 1 : 1);

    /* Section column. */
    float sec_w = 0;
    const int S = g->sections.n;
    TextBox *st = SDL_calloc((size_t)S + 1, sizeof(TextBox));
    for (int i = 0; i < S; ++i) {
        measure_text(m, g->sections.v[i], 140 * s, 0, &st[i]);
        sec_w = SDL_max(sec_w, st[i].w);
    }
    if (S) sec_w += 24 * s;

    /* Chart width: wide enough for most labels to fit in their bars. */
    TextBox *tt = SDL_calloc((size_t)T + 1, sizeof(TextBox));
    float chart_w = 560 * s;
    for (int i = 0; i < T; ++i) {
        const MermaidTask *t = &g->tasks.v[i];
        measure_text(m, t->label, 0, 0, &tt[i]);
        const double frac = (t->end - t->start) / (t1 - t0);
        if (frac >= 0.12) chart_w = SDL_max(chart_w, (float)((tt[i].w + 16 * s) / frac));
    }
    chart_w = SDL_min(chart_w, 900 * s);

    TextBox title;
    measure_text(m, doc->title, 0, MERMAID_TXT_BOLD, &title);
    float y = 0;
    if (title.count) {
        add_text(b, &title, (sec_w + chart_w) * 0.5f, title.h * 0.5f, role(MERMAID_TEXT), 0);
        y = title.h + 14 * s;
    }
    const float row_h = m->line_h + 14 * s, bar_h = m->line_h + 6 * s;
    const float x0 = sec_w;
#define XOF(t) (x0 + (float)(((t) - t0) / (t1 - t0)) * chart_w)

    /* Rows, grouped by section in the order sections come. */
    const float top = y;
    int row = 0;
    for (int sec = -1; sec < S; ++sec) {
        int count = 0;
        for (int i = 0; i < T; ++i) count += g->tasks.v[i].section == sec;
        if (!count) continue;
        const float band_y = top + (float)row * row_h, band_h = (float)count * row_h;
        if (sec >= 0) {
            MermaidPrim *bg = add_rect(b, LAYER_BACK, 0, band_y, sec_w + chart_w, band_h,
                                       sec % 2 == 0 ? MERMAID_CLUSTER_FILL : MERMAID_NONE, MERMAID_NONE);
            (void)bg;
            add_text_left(b, &st[sec], 10 * s, band_y + (band_h - st[sec].h) * 0.5f, role(MERMAID_TEXT), 0);
        }
        for (int i = 0; i < T; ++i) {
            const MermaidTask *t = &g->tasks.v[i];
            if (t->section != sec) continue;
            const float ry = top + (float)row * row_h, cy = ry + row_h * 0.5f;
            const float bx = XOF(t->start), bw = SDL_max(XOF(t->end) - bx, 2 * s);
            MermaidRole fill = MERMAID_TASK_FILL, stroke = MERMAID_TASK_STROKE;
            if (t->flags & MERMAID_TASK_DONE) fill = MERMAID_DONE_FILL, stroke = MERMAID_DONE_STROKE;
            if (t->flags & MERMAID_TASK_ACTIVE) fill = MERMAID_ACTIVE_FILL;
            if (t->flags & MERMAID_TASK_CRIT) fill = (t->flags & (MERMAID_TASK_DONE | MERMAID_TASK_ACTIVE)) ? fill : MERMAID_CRIT_FILL, stroke = MERMAID_CRIT_STROKE;
            float label_l, label_r;
            if (t->flags & MERMAID_TASK_MILESTONE) {
                const float r = bar_h * 0.5f;
                MermaidPrim *p = add_rect(b, LAYER_NODES, bx - r, cy - r, 2 * r, 2 * r, fill, stroke);
                p->shape = MERMAID_DIAMOND;
                label_l = bx - r, label_r = bx + r;
            } else {
                MermaidPrim *p = add_rect(b, LAYER_NODES, bx, cy - bar_h * 0.5f, bw, bar_h, fill, stroke);
                p->shape = MERMAID_ROUND;
                label_l = bx, label_r = bx + bw;
                if (tt[i].w + 12 * s <= bw) {
                    add_text(b, &tt[i], bx + bw * 0.5f, cy, role(MERMAID_TEXT), 0);
                    ++row;
                    continue;
                }
            }
            /* outside the bar: right of it if there is room, else left */
            if (label_r + 6 * s + tt[i].w <= x0 + chart_w || label_l - 6 * s - tt[i].w < x0)
                add_text_left(b, &tt[i], label_r + 6 * s, cy - tt[i].h * 0.5f, role(MERMAID_TEXT), 0);
            else
                add_text_left(b, &tt[i], label_l - 6 * s - tt[i].w, cy - tt[i].h * 0.5f, role(MERMAID_TEXT), 0);
            ++row;
        }
    }
    const float bottom = top + (float)row * row_h;

    /* Grid and axis. */
    char lab[64];
    gantt_format(g, t1, lab, sizeof lab);
    const float lab_w = m->text_w(m->ctx, lab, SDL_strlen(lab), MERMAID_TXT_SMALL);
    const int max_ticks = SDL_max(2, (int)(chart_w / (lab_w + 18 * s)));
    double ticks[64];
    const int nt = gantt_ticks(g, t0, t1, max_ticks, ticks, 64);
    for (int i = 0; i < nt; ++i) {
        const float x = SDL_roundf(XOF(ticks[i]));
        add_line(b, LAYER_BACK, x, top, x, bottom + 4 * s, MERMAID_GRID);
        size_t n = gantt_format(g, ticks[i], lab, sizeof lab);
        char *txt = mermaid_strndup(&doc->arena, lab, n);
        TextBox t;
        measure_text(m, txt, 0, MERMAID_TXT_SMALL, &t);
        add_text(b, &t, x, bottom + 6 * s + t.h * 0.5f, role(MERMAID_TEXT), 0);
    }
    add_line(b, LAYER_BACK, x0, bottom, x0 + chart_w, bottom, MERMAID_LINE);
#undef XOF
    SDL_free(st);
    SDL_free(tt);
    return true;
}

/* ---------------------------------------------------------------- entry -- */

bool mermaid_layout(MermaidDoc *doc, const MermaidMetrics *m, MermaidScene *out)
{
    SDL_zerop(out);
    Builder b;
    SDL_zero(b);
    b.m = m;
    b.sc = out;
    b.s = m->scale;
    bool ok;
    switch (doc->kind) {
    case MERMAID_SEQUENCE: ok = layout_sequence(doc, m, &b); break;
    case MERMAID_GANTT: ok = layout_gantt(doc, m, &b); break;
    default: ok = layout_flow(doc, m, &b); break;
    }
    finish(&b);
    if (!ok) return false;
    /* Flowchart title above the drawing. */
    float x0, y0, x1, y1;
    bounds(out, m, &x0, &y0, &x1, &y1);
    const float pad = 2 * m->scale;
    translate(out, pad - x0, pad - y0);
    out->w = SDL_ceilf(x1 - x0 + 2 * pad);
    out->h = SDL_ceilf(y1 - y0 + 2 * pad);
    if ((doc->kind == MERMAID_FLOWCHART || doc->kind == MERMAID_CLASSES) && doc->title && *doc->title) {
        TextBox t;
        measure_text(m, doc->title, 0, true, &t);
        const float th = t.h + 12 * m->scale;
        translate(out, 0, th);
        Builder tb;
        SDL_zero(tb);
        tb.m = m, tb.sc = out, tb.s = m->scale;
        float w = SDL_max(out->w, t.w);
        if (t.w > out->w) translate(out, (t.w - out->w) * 0.5f, 0);
        add_text(&tb, &t, w * 0.5f, t.h * 0.5f, role(MERMAID_TEXT), true);
        finish(&tb);
        out->w = SDL_ceilf(w);
        out->h += th;
    }
    out->font_px = m->font_px;
    return true;
}
