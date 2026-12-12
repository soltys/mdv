/* Mermaid source -> MermaidDoc; see mermaid_parse.h. */
#include "mermaid_parse.h"

#include <SDL3/SDL_stdinc.h>

/* ---------------------------------------------------------------- arena -- */

typedef struct MermaidChunk {
    struct MermaidChunk *next;
    size_t used, cap;
    /* data follows */
} MermaidChunk;

void *mermaid_alloc(MermaidArena *a, size_t n)
{
    n = (n + 15) & ~(size_t)15;
    MermaidChunk *c = a->head;
    if (!c || c->cap - c->used < n) {
        size_t cap = n > 16000 ? n : 16000;
        c = SDL_malloc(sizeof(MermaidChunk) + 16 + cap);
        if (!c) return NULL;
        c->next = a->head;
        c->used = 0;
        c->cap = cap;
        a->head = c;
    }
    char *base = (char *)(((uintptr_t)(c + 1) + 15) & ~(uintptr_t)15);
    void *p = base + c->used;
    c->used += n;
    SDL_memset(p, 0, n);
    return p;
}

char *mermaid_strndup(MermaidArena *a, const char *s, size_t n)
{
    char *d = mermaid_alloc(a, n + 1);
    if (d && n) SDL_memcpy(d, s, n);
    return d;
}

static void mermaid_arena_free(MermaidArena *a)
{
    while (a->head) {
        MermaidChunk *next = a->head->next;
        SDL_free(a->head);
        a->head = next;
    }
}

void *mermaid_grow(void *ptr, int *cap, int need, size_t elem)
{
    if (need <= *cap) return ptr;
    int c = *cap ? *cap : 8;
    while (c < need) c *= 2;
    void *p = SDL_realloc(ptr, (size_t)c * elem);
    if (!p) SDL_free(ptr); /* out of memory: callers crash early; diagrams are tiny */
    *cap = c;
    return p;
}

void mermaid_doc_free(MermaidDoc *doc)
{
    if (!doc) return;
    SDL_free(doc->flow.nodes.v);
    SDL_free(doc->flow.edges.v);
    SDL_free(doc->flow.subs.v);
    SDL_free(doc->flow.classes.v);
    SDL_free(doc->seq.actors.v);
    SDL_free(doc->seq.events.v);
    SDL_free(doc->gantt.sections.v);
    SDL_free(doc->gantt.tasks.v);
    mermaid_arena_free(&doc->arena);
    SDL_free(doc);
}

/* -------------------------------------------------------------- helpers -- */

static const char *mem_chr(const char *p, int c, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if (p[i] == (char)c) return p + i;
    }
    return NULL;
}

typedef struct Str {
    const char *p;
    size_t n;
} Str;

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r'; }

static Str trim(Str s)
{
    while (s.n && is_space(*s.p)) s.p++, s.n--;
    while (s.n && is_space(s.p[s.n - 1])) s.n--;
    return s;
}

static bool str_eq(Str s, const char *lit)
{
    size_t n = SDL_strlen(lit);
    return s.n == n && SDL_memcmp(s.p, lit, n) == 0;
}

static bool starts_with_ci(Str s, const char *lit)
{
    size_t n = SDL_strlen(lit);
    return s.n >= n && SDL_strncasecmp(s.p, lit, n) == 0;
}

/* The keyword `kw` at the start of s, followed by whitespace or the end;
 * the rest (trimmed) goes to *rest. */
static bool keyword(Str s, const char *kw, Str *rest)
{
    size_t n = SDL_strlen(kw);
    if (s.n < n || SDL_strncasecmp(s.p, kw, n) != 0) return false;
    if (s.n > n && !is_space(s.p[n])) return false;
    if (rest) *rest = trim((Str){s.p + n, s.n - n});
    return true;
}

static bool str_eq_cstr(const char *a, Str b)
{
    return a && SDL_strlen(a) == b.n && SDL_memcmp(a, b.p, b.n) == 0;
}

/* An inline HTML tag at p: <b>, </i>, <span class="x">... Returns its
 * length (0 if it is not one) and puts its style byte in *style_byte (0 for
 * tags that are only removed). Unknown tags, like the <T> of generics,
 * stay text. */
static size_t html_tag(const char *p, size_t left, char *style_byte)
{
    static const struct { const char *name; uint8_t style; } tags[] = {
        {"b", MERMAID_TXT_BOLD}, {"strong", MERMAID_TXT_BOLD}, {"i", MERMAID_TXT_ITALIC},
        {"em", MERMAID_TXT_ITALIC}, {"small", MERMAID_TXT_SMALL}, {"u", 0}, {"s", 0}, {"del", 0},
        {"ins", 0}, {"span", 0}, {"code", 0}, {"sub", 0}, {"sup", 0}, {"big", 0}, {"mark", 0},
        {"font", 0}, {"tt", 0}, {"kbd", 0},
    };
    size_t k = 1;
    bool closing = k < left && p[k] == '/';
    if (closing) ++k;
    size_t n0 = k;
    while (k < left && SDL_isalpha((unsigned char)p[k])) ++k;
    size_t nn = k - n0;
    if (!nn) return 0;
    for (size_t t = 0; t < SDL_arraysize(tags); ++t) {
        if (SDL_strlen(tags[t].name) != nn || SDL_strncasecmp(p + n0, tags[t].name, nn) != 0) continue;
        size_t e = k;
        if (e < left && p[e] != '>' && !(p[e] == ' ' && !closing) && !(p[e] == '/' && !closing)) return 0;
        while (e < left && p[e] != '>' && p[e] != '<' && p[e] != '\n') ++e;
        if (e >= left || p[e] != '>') return 0;
        *style_byte = tags[t].style ? (char)((closing ? MERMAID_TXT_OFF : MERMAID_TXT_ON) + tags[t].style) : 0;
        return e + 1;
    }
    return 0;
}

/* Label text: quotes and markdown-string backticks removed, <br> turned
 * into line breaks, HTML / Mermaid (#quot;) entities decoded. */
static const char *clean_text(MermaidArena *a, Str s)
{
    s = trim(s);
    if (s.n >= 2 && s.p[0] == '"' && s.p[s.n - 1] == '"') s.p++, s.n -= 2;
    bool markdown = false;
    if (s.n >= 2 && s.p[0] == '`' && s.p[s.n - 1] == '`') s.p++, s.n -= 2, markdown = true;
    char *out = mermaid_alloc(a, s.n * 4 + 1);
    if (!out) return "";
    size_t o = 0;
    for (size_t i = 0; i < s.n;) {
        const char *p = s.p + i;
        size_t left = s.n - i;
        if (*p == '<' && left >= 4 && SDL_strncasecmp(p, "<br", 3) == 0) {
            size_t k = 3;
            while (k < left && (p[k] == ' ' || p[k] == '/')) ++k;
            if (k < left && p[k] == '>') {
                out[o++] = '\n';
                i += k + 1;
                continue;
            }
        }
        if (*p == '<') {
            size_t k = html_tag(p, left, &out[o]);
            if (k) {
                if (out[o]) ++o;
                i += k;
                continue;
            }
        }
        if (markdown && *p == '\n') { out[o++] = '\n'; ++i; continue; }
        /* a written "\n" breaks the line too */
        if (*p == '\\' && left >= 2 && p[1] == 'n') { out[o++] = '\n'; i += 2; continue; }
        if (markdown && *p == '*') { ++i; continue; }
        if (*p == '&' || *p == '#') {
            static const struct { const char *name; const char *val; } ents[] = {
                {"quot;", "\""}, {"amp;", "&"}, {"lt;", "<"}, {"gt;", ">"}, {"nbsp;", " "},
                {"apos;", "'"}, {"hash;", "#"}, {"semi;", ";"},
            };
            bool done = false;
            for (size_t e = 0; e < SDL_arraysize(ents) && !done; ++e) {
                size_t n = SDL_strlen(ents[e].name);
                if (left > n && SDL_strncmp(p + 1, ents[e].name, n) == 0) {
                    size_t vn = SDL_strlen(ents[e].val);
                    SDL_memcpy(out + o, ents[e].val, vn);
                    o += vn;
                    i += n + 1;
                    done = true;
                }
            }
            if (done) continue;
            /* &#123; #123; &#x7B; */
            size_t k = 1;
            if (*p == '&' && k < left && p[k] == '#') ++k;
            bool hex = k < left && (p[k] == 'x' || p[k] == 'X');
            if (hex) ++k;
            size_t d0 = k;
            Uint32 cp = 0;
            while (k < left && (SDL_isdigit((unsigned char)p[k]) || (hex && SDL_isxdigit((unsigned char)p[k])))) {
                char ch = p[k];
                cp = cp * (hex ? 16 : 10) + (Uint32)(SDL_isdigit((unsigned char)ch) ? ch - '0' : (SDL_tolower(ch) - 'a' + 10));
                ++k;
            }
            if (k > d0 && k < left && p[k] == ';' && cp > 0 && cp < 0x110000) {
                char buf[4];
                int n = 0;
                if (cp < 0x80) buf[n++] = (char)cp;
                else if (cp < 0x800) { buf[n++] = (char)(0xC0 | (cp >> 6)); buf[n++] = (char)(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { buf[n++] = (char)(0xE0 | (cp >> 12)); buf[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); buf[n++] = (char)(0x80 | (cp & 0x3F)); }
                else { buf[n++] = (char)(0xF0 | (cp >> 18)); buf[n++] = (char)(0x80 | ((cp >> 12) & 0x3F)); buf[n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); buf[n++] = (char)(0x80 | (cp & 0x3F)); }
                SDL_memcpy(out + o, buf, (size_t)n);
                o += (size_t)n;
                i += k + 1;
                continue;
            }
        }
        out[o++] = *p;
        ++i;
    }
    out[o] = 0;
    /* Trim each line. */
    char *r = out, *w = out;
    while (*r) {
        while (*r == ' ' || *r == '\t') ++r;
        char *line = w;
        while (*r && *r != '\n') *w++ = *r++;
        while (w > line && (w[-1] == ' ' || w[-1] == '\t')) --w;
        if (*r == '\n') *w++ = *r++;
    }
    *w = 0;
    return out;
}

/* ---------------------------------------------------------------- colors -- */

/* 0xRRGGBBAA from "#rgb", "#rrggbb", "#rrggbbaa", "rgb(...)", "rgba(...)"
 * or a few CSS names; false if not a colour. */
static bool mermaid_parse_color(const char *s, size_t n, uint32_t *out)
{
    Str t = trim((Str){s, n});
    if (t.n && t.p[t.n - 1] == ';') t.n--;
    t = trim(t);
    if (t.n >= 4 && t.p[0] == '#') {
        uint32_t v = 0;
        for (size_t i = 1; i < t.n; ++i) {
            char c = t.p[i];
            if (!SDL_isxdigit((unsigned char)c)) return false;
            v = v * 16 + (uint32_t)(SDL_isdigit((unsigned char)c) ? c - '0' : SDL_tolower(c) - 'a' + 10);
        }
        switch (t.n - 1) {
        case 3: *out = ((v >> 8 & 15) * 0x11u) << 24 | ((v >> 4 & 15) * 0x11u) << 16 | ((v & 15) * 0x11u) << 8 | 0xFF; return true;
        case 4: *out = ((v >> 12 & 15) * 0x11u) << 24 | ((v >> 8 & 15) * 0x11u) << 16 | ((v >> 4 & 15) * 0x11u) << 8 | (v & 15) * 0x11u; return true;
        case 6: *out = v << 8 | 0xFF; return true;
        case 8: *out = v; return true;
        default: return false;
        }
    }
    if (starts_with_ci(t, "rgb")) {
        const char *p = t.p + 3, *e = t.p + t.n;
        if (p < e && (*p == 'a' || *p == 'A')) ++p;
        while (p < e && *p != '(') ++p;
        if (p == e) return false;
        ++p;
        float c[4] = {0, 0, 0, 1};
        int k = 0;
        while (p < e && k < 4) {
            while (p < e && (is_space(*p) || *p == ',' || *p == '/')) ++p;
            if (p >= e || *p == ')') break;
            char buf[32];
            size_t m = 0;
            while (p < e && m < sizeof buf - 1 && (SDL_isdigit((unsigned char)*p) || *p == '.' || *p == '%')) buf[m++] = *p++;
            buf[m] = 0;
            if (!m) return false;
            float f = (float)SDL_atof(buf);
            if (buf[m - 1] == '%') f = k < 3 ? f * 2.55f : f / 100.0f;
            c[k++] = f;
        }
        if (k < 3) return false;
        uint32_t r = (uint32_t)SDL_clamp(c[0], 0.0f, 255.0f), g = (uint32_t)SDL_clamp(c[1], 0.0f, 255.0f);
        uint32_t b = (uint32_t)SDL_clamp(c[2], 0.0f, 255.0f), al = (uint32_t)(SDL_clamp(c[3], 0.0f, 1.0f) * 255.0f + 0.5f);
        *out = r << 24 | g << 16 | b << 8 | al;
        return true;
    }
    static const struct { const char *name; uint32_t v; } names[] = {
        {"white", 0xFFFFFFFF}, {"black", 0x000000FF}, {"red", 0xFF0000FF}, {"green", 0x008000FF},
        {"blue", 0x0000FFFF}, {"yellow", 0xFFFF00FF}, {"orange", 0xFFA500FF}, {"gray", 0x808080FF},
        {"grey", 0x808080FF}, {"pink", 0xFFC0CBFF}, {"purple", 0x800080FF}, {"lightgray", 0xD3D3D3FF},
        {"lightgrey", 0xD3D3D3FF}, {"lightblue", 0xADD8E6FF}, {"lightgreen", 0x90EE90FF},
        {"darkgray", 0xA9A9A9FF}, {"cyan", 0x00FFFFFF}, {"magenta", 0xFF00FFFF}, {"aqua", 0x00FFFFFF},
        {"lime", 0x00FF00FF}, {"navy", 0x000080FF}, {"teal", 0x008080FF}, {"olive", 0x808000FF},
        {"maroon", 0x800000FF}, {"silver", 0xC0C0C0FF}, {"gold", 0xFFD700FF}, {"none", 0x00000000},
        {"transparent", 0x00000000}, {"lavender", 0xE6E6FAFF}, {"beige", 0xF5F5DCFF},
    };
    for (size_t i = 0; i < SDL_arraysize(names); ++i) {
        if (t.n == SDL_strlen(names[i].name) && SDL_strncasecmp(t.p, names[i].name, t.n) == 0) {
            *out = names[i].v;
            return true;
        }
    }
    return false;
}

/* "fill:#f9f,stroke:#333,stroke-width:4px,color:#fff,stroke-dasharray: 5 5" */
static void parse_style(Str s, MermaidStyle *st)
{
    size_t i = 0;
    while (i < s.n) {
        size_t start = i;
        int depth = 0;
        while (i < s.n && (depth > 0 || s.p[i] != ',')) {
            if (s.p[i] == '(') depth++;
            else if (s.p[i] == ')') depth--;
            ++i;
        }
        Str item = trim((Str){s.p + start, i - start});
        ++i;
        const char *colon = mem_chr(item.p, ':', item.n);
        if (!colon) continue;
        Str key = trim((Str){item.p, (size_t)(colon - item.p)});
        Str val = trim((Str){colon + 1, item.n - (size_t)(colon - item.p) - 1});
        if (val.n && val.p[val.n - 1] == ';') val.n--;
        uint32_t c = 0;
        if (str_eq(key, "fill") && mermaid_parse_color(val.p, val.n, &c)) st->fill = c, st->set |= MERMAID_SET_FILL;
        else if (str_eq(key, "stroke") && mermaid_parse_color(val.p, val.n, &c)) st->stroke = c, st->set |= MERMAID_SET_STROKE;
        else if (str_eq(key, "color") && mermaid_parse_color(val.p, val.n, &c)) st->color = c, st->set |= MERMAID_SET_COLOR;
        else if (str_eq(key, "stroke-width")) {
            char buf[32];
            size_t m = SDL_min(val.n, sizeof buf - 1);
            SDL_memcpy(buf, val.p, m);
            buf[m] = 0;
            st->stroke_w = (float)SDL_atof(buf);
            if (st->stroke_w > 0) st->set |= MERMAID_SET_WIDTH;
        } else if (str_eq(key, "stroke-dasharray")) {
            st->dashed = !(val.n == 1 && val.p[0] == '0') && !str_eq(val, "none");
            st->set |= MERMAID_SET_DASH;
        }
    }
}

/* Fields set in `over` replace those of `base`. */
static void merge_style(MermaidStyle *base, const MermaidStyle *over)
{
    if (over->set & MERMAID_SET_FILL) base->fill = over->fill;
    if (over->set & MERMAID_SET_STROKE) base->stroke = over->stroke;
    if (over->set & MERMAID_SET_COLOR) base->color = over->color;
    if (over->set & MERMAID_SET_WIDTH) base->stroke_w = over->stroke_w;
    if (over->set & MERMAID_SET_DASH) base->dashed = over->dashed;
    base->set |= over->set;
}

/* ----------------------------------------------------------- statements -- */

/* Splits the source into lines (comments and `%%{...}%%` directives
 * removed) and calls fn for each non-empty one. */
typedef struct LineIter {
    const char *p, *end;
} LineIter;

static bool next_line(LineIter *it, Str *out)
{
    while (it->p < it->end) {
        const char *s = it->p;
        const char *e = mem_chr(s, '\n', (size_t)(it->end - s));
        if (!e) e = it->end;
        it->p = e < it->end ? e + 1 : e;
        Str line = trim((Str){s, (size_t)(e - s)});
        if (!line.n) continue;
        if (line.n >= 2 && line.p[0] == '%' && line.p[1] == '%') continue;
        *out = line;
        return true;
    }
    return false;
}

typedef struct Parser {
    MermaidDoc *doc;
    MermaidArena *a;
    int sub_stack[32];
    int sub_depth;
    /* class a,b cls / a:::cls, applied after parsing (classDef can follow) */
    MERMAID_VEC(struct ClassUse { int node; const char *name; }) uses;
    MERMAID_VEC(struct LinkStyle { int edge; MermaidStyle style; }) link_styles;
    MermaidStyle link_default;
    /* class diagram members, joined per class at the end */
    MERMAID_VEC(struct Member { int node; uint8_t kind; const char *text; }) members;
    int body;                 /* class diagram: the class whose { body } we are in, -1 = none */
    int notes;
} Parser;

/* --------------------------------------------------------------- flowchart -- */

static int find_node(MermaidFlow *f, Str id)
{
    for (int i = 0; i < f->nodes.n; ++i) {
        if (str_eq_cstr(f->nodes.v[i].id, id)) return i;
    }
    return -1;
}

static int node_for(Parser *ps, Str id)
{
    MermaidFlow *f = &ps->doc->flow;
    int i = find_node(f, id);
    if (i < 0) {
        MermaidNode *n = MERMAID_PUSH(f->nodes);
        SDL_zerop(n);
        n->id = mermaid_strndup(ps->a, id.p, id.n);
        n->label = n->id;
        n->shape = MERMAID_RECT;
        n->sub = -1;
        i = f->nodes.n - 1;
    }
    if (ps->sub_depth > 0 && f->nodes.v[i].sub < 0) f->nodes.v[i].sub = ps->sub_stack[ps->sub_depth - 1];
    return i;
}

static bool id_char(const char *p, const char *end)
{
    unsigned char c = (unsigned char)*p;
    if (SDL_isalnum(c) || c == '_' || c >= 0x80 || c == '$') return true;
    /* my-node is an id, A-->B and A-.->B are not */
    if (c == '-' && p + 1 < end) {
        unsigned char d = (unsigned char)p[1];
        return SDL_isalnum(d) || d == '_' || d >= 0x80;
    }
    return false;
}

typedef struct Cur {
    const char *p, *end;
} Cur;

static void skip_ws(Cur *c)
{
    while (c->p < c->end && is_space(*c->p)) c->p++;
}

static bool at(const Cur *c, const char *lit)
{
    size_t n = SDL_strlen(lit);
    return (size_t)(c->end - c->p) >= n && SDL_memcmp(c->p, lit, n) == 0;
}

/* Reads a label up to `close`; a quoted label may contain the closer. */
static bool read_until(Cur *c, const char *close, Str *out)
{
    const size_t cn = SDL_strlen(close);
    const char *s = c->p;
    const char *q = s;
    while (q < c->end && is_space(*q)) ++q;
    if (q < c->end && *q == '"') {
        const char *e = q + 1;
        while (e < c->end && *e != '"') ++e;
        if (e < c->end) {
            const char *after = e + 1;
            while (after < c->end && is_space(*after)) ++after;
            if ((size_t)(c->end - after) >= cn && SDL_memcmp(after, close, cn) == 0) {
                *out = (Str){q, (size_t)(e + 1 - q)};
                c->p = after + cn;
                return true;
            }
        }
    }
    for (const char *e = s; e + cn <= c->end; ++e) {
        if (SDL_memcmp(e, close, cn) == 0) {
            *out = (Str){s, (size_t)(e - s)};
            c->p = e + cn;
            return true;
        }
    }
    return false;
}

static MermaidShape shape_by_name(Str v)
{
    static const struct { const char *name; MermaidShape shape; } names[] = {
        {"rect", MERMAID_RECT}, {"rectangle", MERMAID_RECT}, {"proc", MERMAID_RECT}, {"process", MERMAID_RECT},
        {"rounded", MERMAID_ROUND}, {"event", MERMAID_ROUND},
        {"stadium", MERMAID_STADIUM}, {"pill", MERMAID_STADIUM}, {"terminal", MERMAID_STADIUM},
        {"subproc", MERMAID_SUBROUTINE}, {"subprocess", MERMAID_SUBROUTINE}, {"subroutine", MERMAID_SUBROUTINE},
        {"fr-rect", MERMAID_SUBROUTINE}, {"framed-rectangle", MERMAID_SUBROUTINE},
        {"cyl", MERMAID_CYLINDER}, {"cylinder", MERMAID_CYLINDER}, {"db", MERMAID_CYLINDER}, {"database", MERMAID_CYLINDER},
        {"circle", MERMAID_CIRCLE}, {"circ", MERMAID_CIRCLE}, {"sm-circ", MERMAID_CIRCLE}, {"small-circle", MERMAID_CIRCLE},
        {"start", MERMAID_CIRCLE},
        {"dbl-circ", MERMAID_DCIRCLE}, {"double-circle", MERMAID_DCIRCLE}, {"fr-circ", MERMAID_DCIRCLE}, {"stop", MERMAID_DCIRCLE},
        {"diamond", MERMAID_DIAMOND}, {"diam", MERMAID_DIAMOND}, {"decision", MERMAID_DIAMOND}, {"question", MERMAID_DIAMOND},
        {"hex", MERMAID_HEXAGON}, {"hexagon", MERMAID_HEXAGON}, {"prepare", MERMAID_HEXAGON},
        {"lean-r", MERMAID_LEAN_R}, {"lean-right", MERMAID_LEAN_R}, {"in-out", MERMAID_LEAN_R},
        {"lean-l", MERMAID_LEAN_L}, {"lean-left", MERMAID_LEAN_L}, {"out-in", MERMAID_LEAN_L},
        {"trap-b", MERMAID_TRAP}, {"trapezoid", MERMAID_TRAP}, {"priority", MERMAID_TRAP}, {"trapezoid-bottom", MERMAID_TRAP},
        {"trap-t", MERMAID_TRAP_ALT}, {"inv-trapezoid", MERMAID_TRAP_ALT}, {"manual", MERMAID_TRAP_ALT}, {"trapezoid-top", MERMAID_TRAP_ALT},
        {"odd", MERMAID_ASYM}, {"flag", MERMAID_ASYM},
    };
    for (size_t i = 0; i < SDL_arraysize(names); ++i) {
        if (str_eq(v, names[i].name)) return names[i].shape;
    }
    return MERMAID_RECT;
}

/* id@{ shape: diamond, label: "Decide" } */
static void parse_attrs(Parser *ps, MermaidNode *n, Str body)
{
    size_t i = 0;
    while (i < body.n) {
        size_t s = i;
        bool quoted = false;
        while (i < body.n && (quoted || body.p[i] != ',')) {
            if (body.p[i] == '"') quoted = !quoted;
            ++i;
        }
        Str item = trim((Str){body.p + s, i - s});
        ++i;
        const char *colon = mem_chr(item.p, ':', item.n);
        if (!colon) continue;
        Str key = trim((Str){item.p, (size_t)(colon - item.p)});
        Str val = trim((Str){colon + 1, item.n - (size_t)(colon - item.p) - 1});
        if (str_eq(key, "shape")) n->shape = shape_by_name(val), n->shaped = true;
        else if (str_eq(key, "label")) n->label = clean_text(ps->a, val), n->shaped = true;
    }
}

static int parse_node(Parser *ps, Cur *c)
{
    skip_ws(c);
    const char *s = c->p;
    while (c->p < c->end && id_char(c->p, c->end)) c->p++;
    if (c->p == s) return -1;
    Str id = {s, (size_t)(c->p - s)};
    int idx = node_for(ps, id);
    MermaidNode *n = &ps->doc->flow.nodes.v[idx];

    static const struct { const char *open, *close; MermaidShape shape; } shapes[] = {
        {"(((", ")))", MERMAID_DCIRCLE}, {"((", "))", MERMAID_CIRCLE}, {"([", "])", MERMAID_STADIUM},
        {"[[", "]]", MERMAID_SUBROUTINE}, {"[(", ")]", MERMAID_CYLINDER}, {"{{", "}}", MERMAID_HEXAGON},
        {"[/", NULL, MERMAID_LEAN_R}, {"[\\", NULL, MERMAID_LEAN_L},
        {"(", ")", MERMAID_ROUND}, {"[", "]", MERMAID_RECT}, {"{", "}", MERMAID_DIAMOND}, {">", "]", MERMAID_ASYM},
    };
    if (at(c, "@{")) {
        c->p += 2;
        Str body = {0};
        if (read_until(c, "}", &body)) parse_attrs(ps, n, body);
    } else {
        for (size_t i = 0; i < SDL_arraysize(shapes); ++i) {
            if (!at(c, shapes[i].open)) continue;
            Cur save = *c;
            c->p += SDL_strlen(shapes[i].open);
            Str text = {0};
            MermaidShape shape = shapes[i].shape;
            bool ok;
            if (!shapes[i].close) {
                /* [/text/] [/text\] [\text\] [\text/] */
                Cur a = *c, b = *c;
                Str ta = {0}, tb = {0};
                bool oa = read_until(&a, "/]", &ta), ob = read_until(&b, "\\]", &tb);
                if (oa && (!ob || ta.n < tb.n)) {
                    text = ta, *c = a;
                    shape = shape == MERMAID_LEAN_R ? MERMAID_LEAN_R : MERMAID_TRAP_ALT;
                    ok = true;
                } else if (ob) {
                    text = tb, *c = b;
                    shape = shape == MERMAID_LEAN_L ? MERMAID_LEAN_L : MERMAID_TRAP;
                    ok = true;
                } else {
                    ok = false;
                }
            } else {
                ok = read_until(c, shapes[i].close, &text);
            }
            if (!ok) { *c = save; break; }
            n->shape = shape;
            n->label = clean_text(ps->a, text);
            n->shaped = true;
            break;
        }
    }
    if (at(c, ":::")) {
        c->p += 3;
        const char *cs = c->p;
        while (c->p < c->end && (SDL_isalnum((unsigned char)*c->p) || *c->p == '_' || *c->p == '-')) c->p++;
        struct ClassUse *u = MERMAID_PUSH(ps->uses);
        u->node = idx;
        u->name = mermaid_strndup(ps->a, cs, (size_t)(c->p - cs));
    }
    return idx;
}

typedef struct EdgeOp {
    MermaidLine line;
    MermaidHead head_from, head_to;
    int extra;
    const char *label;
} EdgeOp;

static bool parse_arrow(Cur *c, EdgeOp *e)
{
    const char *s = c->p;
    e->head_from = e->head_to = MERMAID_HEAD_NONE;
    if (c->p < c->end && *c->p == '<') e->head_from = MERMAID_HEAD_ARROW, c->p++;
    else if (c->p + 1 < c->end && (*c->p == 'o' || *c->p == 'x') && (c->p[1] == '-' || c->p[1] == '=')) {
        e->head_from = *c->p == 'o' ? MERMAID_HEAD_CIRCLE : MERMAID_HEAD_CROSS;
        c->p++;
    }
    const char *b = c->p;
    int dashes = 0, dots = 0, eqs = 0, tildes = 0;
    while (c->p < c->end && (*c->p == '-' || *c->p == '.' || *c->p == '=' || *c->p == '~')) {
        dashes += *c->p == '-';
        dots += *c->p == '.';
        eqs += *c->p == '=';
        tildes += *c->p == '~';
        c->p++;
    }
    size_t blen = (size_t)(c->p - b);
    if (blen < 2 && !(blen == 1 && e->head_from)) { c->p = s; return false; }
    if (c->p < c->end && *c->p == '>') e->head_to = MERMAID_HEAD_ARROW, c->p++;
    else if (c->p < c->end && (*c->p == 'o' || *c->p == 'x') &&
             (c->p + 1 == c->end || is_space(c->p[1]) || c->p[1] == '|')) {
        e->head_to = *c->p == 'o' ? MERMAID_HEAD_CIRCLE : MERMAID_HEAD_CROSS;
        c->p++;
    }
    if (tildes) e->line = MERMAID_INVISIBLE;
    else if (eqs) e->line = MERMAID_THICK;
    else if (dots) e->line = MERMAID_DOTTED;
    else e->line = MERMAID_SOLID;
    if (e->line == MERMAID_DOTTED) e->extra = SDL_max(0, dots - 1);
    else e->extra = SDL_max(0, (int)blen - (e->head_to || e->head_from ? 2 : 3));
    if (e->line == MERMAID_SOLID && blen == 2 && !e->head_to && !e->head_from) {
        /* "--" alone opens "A -- text --> B" */
        e->extra = 0;
    }
    return true;
}

static bool parse_edge(Parser *ps, Cur *c, EdgeOp *e)
{
    skip_ws(c);
    Cur save = *c;
    SDL_zerop(e);
    if (!parse_arrow(c, e)) return false;
    size_t blen = (size_t)(c->p - save.p);
    /* A -- text --> B, A -. text .-> B, A == text ==> B */
    if (!e->head_to && !e->head_from && blen == 2 && c->p < c->end && is_space(*c->p)) {
        const char *closer = save.p[0] == '-' && save.p[1] == '-' ? "--" :
                             save.p[0] == '-' && save.p[1] == '.' ? ".-" :
                             save.p[0] == '=' && save.p[1] == '=' ? "==" : NULL;
        if (closer) {
            for (const char *q = c->p; q + 2 <= c->end; ++q) {
                if (q[0] == closer[0] && q[1] == closer[1] && is_space(q[-1])) {
                    Cur rest = {q, c->end};
                    if (closer[0] == '.') rest.p = q; /* ".->": parse_arrow takes the dot as body */
                    EdgeOp close;
                    SDL_zero(close);
                    if (parse_arrow(&rest, &close)) {
                        MermaidLine line = e->line;
                        MermaidHead hf = e->head_from;
                        *e = close;
                        e->line = line == MERMAID_SOLID ? close.line : line;
                        if (closer[0] == '.') e->line = MERMAID_DOTTED;
                        if (hf) e->head_from = hf;
                        e->label = clean_text(ps->a, (Str){c->p, (size_t)(q - c->p)});
                        *c = rest;
                        break;
                    }
                }
            }
        }
    }
    skip_ws(c);
    if (c->p < c->end && *c->p == '|') {
        c->p++;
        Str text = {0};
        if (read_until(c, "|", &text)) e->label = clean_text(ps->a, text);
    }
    if (e->label && !*e->label) e->label = NULL;
    return true;
}

static int parse_group(Parser *ps, Cur *c, int *out, int max)
{
    int n = 0;
    for (;;) {
        int idx = parse_node(ps, c);
        if (idx < 0) break;
        if (n < max) out[n++] = idx;
        skip_ws(c);
        if (c->p < c->end && *c->p == '&') { c->p++; continue; }
        break;
    }
    return n;
}

static void flow_statement(Parser *ps, Str st)
{
    MermaidFlow *f = &ps->doc->flow;
    Str rest = {0};
    if (keyword(st, "subgraph", &rest)) {
        Str id = rest, title = rest;
        const char *br = mem_chr(rest.p, '[', rest.n);
        if (rest.n && rest.p[0] == '"') {
            title = rest;
            id = rest;
        } else if (br && rest.p[rest.n - 1] == ']') {
            id = trim((Str){rest.p, (size_t)(br - rest.p)});
            title = (Str){br + 1, rest.n - (size_t)(br - rest.p) - 2};
        }
        MermaidSub *sub = MERMAID_PUSH(f->subs);
        sub->id = clean_text(ps->a, id);
        sub->title = clean_text(ps->a, title);
        sub->parent = ps->sub_depth > 0 ? ps->sub_stack[ps->sub_depth - 1] : -1;
        if (ps->sub_depth < (int)SDL_arraysize(ps->sub_stack)) ps->sub_stack[ps->sub_depth++] = f->subs.n - 1;
        return;
    }
    if (str_eq(st, "end")) {
        if (ps->sub_depth > 0) ps->sub_depth--;
        return;
    }
    if (keyword(st, "direction", &rest)) {
        if (ps->sub_depth == 0) {
            if (str_eq(rest, "LR")) f->dir = MERMAID_LR;
            else if (str_eq(rest, "RL")) f->dir = MERMAID_RL;
            else if (str_eq(rest, "BT")) f->dir = MERMAID_BT;
            else f->dir = MERMAID_TB;
        }
        return;
    }
    if (keyword(st, "classDef", &rest)) {
        size_t k = 0;
        while (k < rest.n && !is_space(rest.p[k])) ++k;
        MermaidStyle style;
        SDL_zero(style);
        parse_style(trim((Str){rest.p + k, rest.n - k}), &style);
        Str names = {rest.p, k};
        size_t i = 0;
        while (i < names.n) {
            size_t s = i;
            while (i < names.n && names.p[i] != ',') ++i;
            Str name = trim((Str){names.p + s, i - s});
            ++i;
            if (!name.n) continue;
            MermaidClass *cl = MERMAID_PUSH(f->classes);
            cl->name = mermaid_strndup(ps->a, name.p, name.n);
            cl->style = style;
        }
        return;
    }
    if (keyword(st, "class", &rest)) {
        size_t k = rest.n;
        while (k > 0 && !is_space(rest.p[k - 1])) --k;
        Str cls = {rest.p + k, rest.n - k};
        Str ids = trim((Str){rest.p, k});
        const char *name = mermaid_strndup(ps->a, cls.p, cls.n);
        size_t i = 0;
        while (i < ids.n) {
            size_t s = i;
            while (i < ids.n && ids.p[i] != ',') ++i;
            Str id = trim((Str){ids.p + s, i - s});
            ++i;
            if (!id.n) continue;
            struct ClassUse *u = MERMAID_PUSH(ps->uses);
            u->node = node_for(ps, id);
            u->name = name;
        }
        return;
    }
    if (keyword(st, "style", &rest)) {
        size_t k = 0;
        while (k < rest.n && !is_space(rest.p[k])) ++k;
        int idx = node_for(ps, (Str){rest.p, k});
        parse_style(trim((Str){rest.p + k, rest.n - k}), &f->nodes.v[idx].style);
        return;
    }
    if (keyword(st, "linkStyle", &rest)) {
        size_t k = 0;
        while (k < rest.n && !is_space(rest.p[k])) ++k;
        Str which = {rest.p, k};
        MermaidStyle style;
        SDL_zero(style);
        parse_style(trim((Str){rest.p + k, rest.n - k}), &style);
        if (str_eq(which, "default")) { merge_style(&ps->link_default, &style); return; }
        size_t i = 0;
        while (i < which.n) {
            size_t s = i;
            while (i < which.n && which.p[i] != ',') ++i;
            char buf[16];
            size_t m = SDL_min(i - s, sizeof buf - 1);
            SDL_memcpy(buf, which.p + s, m);
            buf[m] = 0;
            ++i;
            struct LinkStyle *ls = MERMAID_PUSH(ps->link_styles);
            ls->edge = SDL_atoi(buf);
            ls->style = style;
        }
        return;
    }
    if (keyword(st, "click", NULL) || keyword(st, "accTitle", NULL) || keyword(st, "accDescr", NULL) ||
        starts_with_ci(st, "accTitle:") || starts_with_ci(st, "accDescr:")) {
        return;
    }

    Cur c = {st.p, st.p + st.n};
    int prev[64], next[64];
    int np = parse_group(ps, &c, prev, 64);
    if (np == 0) return;
    EdgeOp e = {0};
    while (parse_edge(ps, &c, &e)) {
        int nn = parse_group(ps, &c, next, 64);
        if (nn == 0) break;
        for (int i = 0; i < np; ++i) {
            for (int j = 0; j < nn; ++j) {
                MermaidEdge *ed = MERMAID_PUSH(f->edges);
                SDL_zerop(ed);
                ed->from = prev[i];
                ed->to = next[j];
                ed->label = e.label;
                ed->line = e.line;
                ed->head_from = e.head_from;
                ed->head_to = e.head_to;
                ed->extra = e.extra;
            }
        }
        SDL_memcpy(prev, next, sizeof(int) * (size_t)nn);
        np = nn;
    }
}

/* Statements of a line: split at ';' outside quotes and brackets. */
static void flow_line(Parser *ps, Str line)
{
    size_t i = 0, s = 0;
    int depth = 0;
    bool quoted = false;
    for (; i <= line.n; ++i) {
        char ch = i < line.n ? line.p[i] : ';';
        if (ch == '"') quoted = !quoted;
        else if (!quoted && (ch == '[' || ch == '(' || ch == '{')) depth++;
        else if (!quoted && (ch == ']' || ch == ')' || ch == '}')) depth = SDL_max(0, depth - 1);
        else if (!quoted && depth == 0 && ch == ';') {
            Str st = trim((Str){line.p + s, i - s});
            if (st.n) flow_statement(ps, st);
            s = i + 1;
        }
    }
}

static const MermaidClass *find_class(const MermaidFlow *f, const char *name)
{
    for (int i = f->classes.n - 1; i >= 0; --i) {
        if (SDL_strcmp(f->classes.v[i].name, name) == 0) return &f->classes.v[i];
    }
    return NULL;
}

static bool sub_contains(const MermaidFlow *f, int outer, int sub)
{
    for (int s = sub; s >= 0; s = f->subs.v[s].parent) {
        if (s == outer) return true;
    }
    return false;
}

static void flow_finish(Parser *ps)
{
    MermaidFlow *f = &ps->doc->flow;
    /* Styles: classDef default < classes < style. */
    const MermaidClass *def = find_class(f, "default");
    for (int i = 0; i < f->nodes.n; ++i) {
        MermaidStyle st;
        SDL_zero(st);
        if (def) merge_style(&st, &def->style);
        for (int u = 0; u < ps->uses.n; ++u) {
            if (ps->uses.v[u].node != i) continue;
            const MermaidClass *cl = find_class(f, ps->uses.v[u].name);
            if (cl) merge_style(&st, &cl->style);
        }
        merge_style(&st, &f->nodes.v[i].style);
        f->nodes.v[i].style = st;
    }
    for (int i = 0; i < f->edges.n; ++i) {
        MermaidStyle st = ps->link_default;
        for (int k = 0; k < ps->link_styles.n; ++k) {
            if (ps->link_styles.v[k].edge == i) merge_style(&st, &ps->link_styles.v[k].style);
        }
        f->edges.v[i].style = st;
    }
    /* An edge to a subgraph's id: point it at a node inside instead. */
    for (int s = 0; s < f->subs.n; ++s) {
        int idx = -1;
        for (int i = 0; i < f->nodes.n; ++i) {
            if (!f->nodes.v[i].shaped && SDL_strcmp(f->nodes.v[i].id, f->subs.v[s].id) == 0) idx = i;
        }
        if (idx < 0) continue;
        int member = -1;
        for (int i = 0; i < f->nodes.n && member < 0; ++i) {
            if (i != idx && f->nodes.v[i].sub >= 0 && sub_contains(f, s, f->nodes.v[i].sub)) member = i;
        }
        if (member < 0) continue;
        for (int e = 0; e < f->edges.n; ++e) {
            if (f->edges.v[e].from == idx) f->edges.v[e].from = member;
            if (f->edges.v[e].to == idx) f->edges.v[e].to = member;
        }
        f->nodes.v[idx].dead = true;
    }
}

/* ----------------------------------------------------------- class diagram -- */

enum { MEMBER_STEREO, MEMBER_ATTR, MEMBER_METHOD };

/* Generics: Mermaid writes List~int~ for List<int>. A '~' before a name
 * opens, any other closes. */
static Str generics(MermaidArena *a, Str s)
{
    if (!mem_chr(s.p, '~', s.n)) return s;
    char *out = mermaid_alloc(a, s.n + 1);
    if (!out) return s;
    for (size_t i = 0; i < s.n; ++i) {
        char c = s.p[i];
        if (c == '~') {
            unsigned char nx = i + 1 < s.n ? (unsigned char)s.p[i + 1] : 0;
            c = SDL_isalpha(nx) || nx == '_' || nx >= 0x80 ? '<' : '>';
        }
        out[i] = c;
    }
    return (Str){out, s.n};
}

/* A class name at c: Foo, Foo~T~, `Foo bar`. *id gets the name without
 * generics, *shown the name as drawn. */
static bool class_name(Cur *c, Str *id, Str *shown)
{
    skip_ws(c);
    const char *s = c->p;
    if (c->p < c->end && *c->p == '`') {
        const char *e = c->p + 1;
        while (e < c->end && *e != '`') ++e;
        if (e >= c->end) return false;
        *id = *shown = (Str){s + 1, (size_t)(e - s - 1)};
        c->p = e + 1;
        return id->n > 0;
    }
    while (c->p < c->end && (SDL_isalnum((unsigned char)*c->p) || *c->p == '_' || *c->p == '-' ||
                             *c->p == '.' || *c->p == '$' || (unsigned char)*c->p >= 0x80)) {
        if (*c->p == '-' && c->p + 1 < c->end && (c->p[1] == '-' || c->p[1] == '>')) break;
        if (*c->p == '.' && c->p + 1 < c->end && c->p[1] == '.') break;
        c->p++;
    }
    if (c->p == s) return false;
    *id = (Str){s, (size_t)(c->p - s)};
    if (c->p < c->end && *c->p == '~') {
        /* generic part, nested ~ included */
        const char *e = c->p + 1;
        int depth = 1;
        while (e < c->end && depth > 0) {
            if (*e == '~') {
                unsigned char nx = e + 1 < c->end ? (unsigned char)e[1] : 0;
                if (SDL_isalpha(nx) || nx == '_') depth++;
                else depth--;
            }
            ++e;
        }
        c->p = e;
    }
    *shown = (Str){s, (size_t)(c->p - s)};
    return true;
}

static int class_node(Parser *ps, Str id, Str shown)
{
    int idx = node_for(ps, id);
    MermaidNode *n = &ps->doc->flow.nodes.v[idx];
    if (shown.n != id.n && n->label == n->id) n->label = clean_text(ps->a, generics(ps->a, shown));
    return idx;
}

static void add_member(Parser *ps, int node, Str text)
{
    text = trim(text);
    if (!text.n) return;
    if (text.n >= 4 && text.p[0] == '<' && text.p[1] == '<' && text.p[text.n - 1] == '>' && text.p[text.n - 2] == '>') {
        struct Member *mb = MERMAID_PUSH(ps->members);
        mb->node = node;
        mb->kind = MEMBER_STEREO;
        char *t = mermaid_alloc(ps->a, text.n + 8);
        /* «interface» */
        SDL_snprintf(t, text.n + 8, "\xC2\xAB%.*s\xC2\xBB", (int)(text.n - 4), text.p + 2);
        mb->text = t;
        return;
    }
    /* abstract (*) in italics; static ($) has no underline here, the
     * marker is just dropped */
    bool abstract = false;
    const char *close = NULL;
    for (size_t i = text.n; i > 0; --i) {
        if (text.p[i - 1] == ')') { close = text.p + i - 1; break; }
    }
    char *out = mermaid_alloc(ps->a, text.n + 8);
    size_t o = 0;
    Str body = text;
    if (body.n && (body.p[body.n - 1] == '*' || body.p[body.n - 1] == '$')) abstract = body.p[body.n - 1] == '*', body.n--;
    if (close) {
        Str sig = {text.p, (size_t)(close - text.p) + 1};
        Str ret = trim((Str){close + 1, (size_t)(body.p + body.n - close - 1)});
        if (ret.n && (ret.p[0] == '*' || ret.p[0] == '$')) abstract = abstract || ret.p[0] == '*', ret.p++, ret.n--;
        ret = trim(ret);
        if (abstract) out[o++] = MERMAID_TXT_ON + MERMAID_TXT_ITALIC;
        SDL_memcpy(out + o, sig.p, sig.n), o += sig.n;
        if (ret.n) {
            SDL_memcpy(out + o, " : ", 3), o += 3;
            SDL_memcpy(out + o, ret.p, ret.n), o += ret.n;
        }
    } else {
        if (abstract) out[o++] = MERMAID_TXT_ON + MERMAID_TXT_ITALIC;
        SDL_memcpy(out + o, body.p, body.n), o += body.n;
    }
    Str g = generics(ps->a, (Str){out, o});
    struct Member *mb = MERMAID_PUSH(ps->members);
    mb->node = node;
    mb->kind = close ? MEMBER_METHOD : MEMBER_ATTR;
    mb->text = mermaid_strndup(ps->a, g.p, g.n);
}

/* A quoted string at c ("1..*"); empty when there is none. */
static Str quoted(Cur *c)
{
    skip_ws(c);
    if (c->p >= c->end || *c->p != '"') return (Str){NULL, 0};
    const char *e = c->p + 1;
    while (e < c->end && *e != '"') ++e;
    Str r = {c->p + 1, (size_t)(e - c->p - 1)};
    c->p = e < c->end ? e + 1 : e;
    return r;
}

static MermaidHead class_head(char c, bool left)
{
    switch (c) {
    case '|': return MERMAID_HEAD_TRIANGLE;
    case '*': return MERMAID_HEAD_DIAMOND;
    case 'o': return MERMAID_HEAD_DIAMOND_OPEN;
    case '<': return left ? MERMAID_HEAD_ARROW : MERMAID_HEAD_NONE;
    case '>': return left ? MERMAID_HEAD_NONE : MERMAID_HEAD_ARROW;
    default: return MERMAID_HEAD_NONE;
    }
}

/* A [card] <|-- [card] B [: label]; false if st is not a relation. */
static bool class_relation(Parser *ps, Str st)
{
    /* the operator: "--" or ".." outside quotes, before any ':' */
    size_t op = 0;
    bool found = false, q = false;
    for (size_t i = 0; i + 1 < st.n; ++i) {
        if (st.p[i] == '"') q = !q;
        if (q) continue;
        if (st.p[i] == ':') break;
        if ((st.p[i] == '-' && st.p[i + 1] == '-') || (st.p[i] == '.' && st.p[i + 1] == '.')) { op = i; found = true; break; }
    }
    if (!found) return false;
    const char line = st.p[op];
    size_t l0 = op, r1 = op + 2;
    MermaidHead hl = MERMAID_HEAD_NONE, hr = MERMAID_HEAD_NONE;
    if (l0 >= 2 && st.p[l0 - 2] == '<' && st.p[l0 - 1] == '|') hl = MERMAID_HEAD_TRIANGLE, l0 -= 2;
    else if (l0 >= 1 && (st.p[l0 - 1] == '*' || st.p[l0 - 1] == '<')) hl = class_head(st.p[l0 - 1], true), l0 -= 1;
    else if (l0 >= 1 && st.p[l0 - 1] == 'o' && (l0 == 1 || is_space(st.p[l0 - 2]) || st.p[l0 - 2] == '"')) hl = MERMAID_HEAD_DIAMOND_OPEN, l0 -= 1;
    if (r1 + 1 < st.n && st.p[r1] == '|' && st.p[r1 + 1] == '>') hr = MERMAID_HEAD_TRIANGLE, r1 += 2;
    else if (r1 < st.n && (st.p[r1] == '*' || st.p[r1] == '>')) hr = class_head(st.p[r1], false), r1 += 1;
    else if (r1 < st.n && st.p[r1] == 'o' && (r1 + 1 == st.n || is_space(st.p[r1 + 1]) || st.p[r1 + 1] == '"')) hr = MERMAID_HEAD_DIAMOND_OPEN, r1 += 1;

    Cur lc = {st.p, st.p + l0};
    Str aid = {0}, ashown = {0};
    if (!class_name(&lc, &aid, &ashown)) return false;
    Str card_a = quoted(&lc);
    Cur rc = {st.p + r1, st.p + st.n};
    Str card_b = quoted(&rc);
    Str bid = {0}, bshown = {0};
    if (!class_name(&rc, &bid, &bshown)) return false;
    skip_ws(&rc);
    Str label = {NULL, 0};
    if (rc.p < rc.end && *rc.p == ':') label = trim((Str){rc.p + 1, (size_t)(rc.end - rc.p - 1)});

    int a = class_node(ps, aid, ashown);
    int b = class_node(ps, bid, bshown);
    MermaidEdge *ed = MERMAID_PUSH(ps->doc->flow.edges);
    SDL_zerop(ed);
    ed->from = a;
    ed->to = b;
    ed->line = line == '.' ? MERMAID_DOTTED : MERMAID_SOLID;
    ed->head_from = hl;
    ed->head_to = hr;
    if (label.n) ed->label = clean_text(ps->a, generics(ps->a, label));
    if (card_a.n) ed->label_from = clean_text(ps->a, card_a);
    if (card_b.n) ed->label_to = clean_text(ps->a, card_b);
    return true;
}

/* note for A "text" / note "text" */
static void class_note(Parser *ps, Str rest)
{
    Str target = {NULL, 0};
    Str r2 = {0};
    if (keyword(rest, "for", &r2)) {
        Cur c = {r2.p, r2.p + r2.n};
        Str shown = {0};
        if (!class_name(&c, &target, &shown)) return;
        rest = trim((Str){c.p, (size_t)(c.end - c.p)});
    }
    Cur c = {rest.p, rest.p + rest.n};
    Str text = quoted(&c);
    if (!text.p) text = rest;
    /* "\n" in the source text is a line break */
    char *buf = mermaid_alloc(ps->a, text.n + 1);
    size_t o = 0;
    for (size_t i = 0; i < text.n; ++i) {
        if (text.p[i] == '\\' && i + 1 < text.n && text.p[i + 1] == 'n') { buf[o++] = '\n'; ++i; continue; }
        buf[o++] = text.p[i];
    }
    char id[32];
    SDL_snprintf(id, sizeof id, "\x01note%d", ps->notes++);
    int n = node_for(ps, (Str){id, SDL_strlen(id)});
    MermaidNode *nd = &ps->doc->flow.nodes.v[n];
    nd->shape = MERMAID_NOTE;
    nd->shaped = true;
    nd->label = clean_text(ps->a, (Str){buf, o});
    if (target.p) {
        int t = node_for(ps, target);
        MermaidEdge *ed = MERMAID_PUSH(ps->doc->flow.edges);
        SDL_zerop(ed);
        ed->from = n;
        ed->to = t;
        ed->line = MERMAID_DOTTED;
    }
}

static void class_statement(Parser *ps, Str st)
{
    MermaidFlow *f = &ps->doc->flow;
    Str rest = {0};
    if (ps->body >= 0) {
        if (st.n && st.p[0] == '}') { ps->body = -1; return; }
        add_member(ps, ps->body, st);
        return;
    }
    if (st.n == 1 && st.p[0] == '}') {
        if (ps->sub_depth > 0) ps->sub_depth--;
        return;
    }
    if (keyword(st, "direction", NULL) || keyword(st, "style", NULL) || keyword(st, "classDef", NULL) ||
        keyword(st, "linkStyle", NULL)) {
        flow_statement(ps, st);
        return;
    }
    if (keyword(st, "click", NULL) || keyword(st, "callback", NULL) || keyword(st, "link", NULL) ||
        starts_with_ci(st, "accTitle") || starts_with_ci(st, "accDescr")) {
        return;
    }
    if (keyword(st, "title", &rest)) { ps->doc->title = clean_text(ps->a, rest); return; }
    if (keyword(st, "namespace", &rest)) {
        Str name = rest;
        if (name.n && name.p[name.n - 1] == '{') name = trim((Str){name.p, name.n - 1});
        MermaidSub *sub = MERMAID_PUSH(f->subs);
        sub->id = clean_text(ps->a, name);
        sub->title = sub->id;
        sub->parent = ps->sub_depth > 0 ? ps->sub_stack[ps->sub_depth - 1] : -1;
        if (ps->sub_depth < (int)SDL_arraysize(ps->sub_stack)) ps->sub_stack[ps->sub_depth++] = f->subs.n - 1;
        return;
    }
    if (keyword(st, "note", &rest)) { class_note(ps, rest); return; }
    if (keyword(st, "cssClass", &rest)) {
        Cur c = {rest.p, rest.p + rest.n};
        Str ids = quoted(&c);
        Str cls = trim((Str){c.p, (size_t)(c.end - c.p)});
        const char *name = mermaid_strndup(ps->a, cls.p, cls.n);
        size_t i = 0;
        while (i < ids.n) {
            size_t s0 = i;
            while (i < ids.n && ids.p[i] != ',') ++i;
            Str id = trim((Str){ids.p + s0, i - s0});
            ++i;
            if (!id.n) continue;
            struct ClassUse *u = MERMAID_PUSH(ps->uses);
            u->node = node_for(ps, id);
            u->name = name;
        }
        return;
    }
    if (st.n > 4 && st.p[0] == '<' && st.p[1] == '<') {
        /* <<interface>> Name */
        const char *e = st.p + 2;
        while (e + 1 < st.p + st.n && !(e[0] == '>' && e[1] == '>')) ++e;
        if (e + 1 >= st.p + st.n) return;
        Cur c = {e + 2, st.p + st.n};
        Str id = {0}, shown = {0};
        if (!class_name(&c, &id, &shown)) return;
        add_member(ps, class_node(ps, id, shown), (Str){st.p, (size_t)(e + 2 - st.p)});
        return;
    }
    if (keyword(st, "class", &rest)) {
        Cur c = {rest.p, rest.p + rest.n};
        Str id = {0}, shown = {0};
        if (!class_name(&c, &id, &shown)) return;
        int n = class_node(ps, id, shown);
        skip_ws(&c);
        if (c.p < c.end && *c.p == '[') {
            c.p++;
            Str label = {0};
            if (read_until(&c, "]", &label)) {
                const char *t = clean_text(ps->a, generics(ps->a, trim(label)));
                ps->doc->flow.nodes.v[n].label = t;
            }
            skip_ws(&c);
        }
        if (c.end - c.p >= 3 && SDL_memcmp(c.p, ":::", 3) == 0) {
            c.p += 3;
            const char *cs = c.p;
            while (c.p < c.end && (SDL_isalnum((unsigned char)*c.p) || *c.p == '_' || *c.p == '-')) c.p++;
            struct ClassUse *u = MERMAID_PUSH(ps->uses);
            u->node = n;
            u->name = mermaid_strndup(ps->a, cs, (size_t)(c.p - cs));
            skip_ws(&c);
        }
        if (c.p < c.end && *c.p == '{') {
            c.p++;
            /* members on the same line: class A { +x } */
            const char *close = mem_chr(c.p, '}', (size_t)(c.end - c.p));
            if (close) {
                Str in = trim((Str){c.p, (size_t)(close - c.p)});
                if (in.n) add_member(ps, n, in);
            } else {
                Str in = trim((Str){c.p, (size_t)(c.end - c.p)});
                if (in.n) add_member(ps, n, in);
                ps->body = n;
            }
        }
        return;
    }
    if (class_relation(ps, st)) return;
    /* Name : +member / bare Name */
    Cur c = {st.p, st.p + st.n};
    Str id = {0}, shown = {0};
    if (!class_name(&c, &id, &shown)) return;
    int n = class_node(ps, id, shown);
    skip_ws(&c);
    if (c.p < c.end && *c.p == ':') add_member(ps, n, (Str){c.p + 1, (size_t)(c.end - c.p - 1)});
}

/* Joins each class's members into its compartments. */
static void class_finish(Parser *ps)
{
    MermaidFlow *f = &ps->doc->flow;
    for (int i = 0; i < f->nodes.n; ++i) {
        MermaidNode *nd = &f->nodes.v[i];
        if (nd->shape != MERMAID_NOTE) nd->shape = MERMAID_CLASS;
        nd->shaped = true;
        for (int kind = MEMBER_STEREO; kind <= MEMBER_METHOD; ++kind) {
            size_t len = 0;
            int count = 0;
            for (int k = 0; k < ps->members.n; ++k) {
                if (ps->members.v[k].node == i && ps->members.v[k].kind == kind) len += SDL_strlen(ps->members.v[k].text) + 2, ++count;
            }
            if (!count) continue;
            char *out = mermaid_alloc(ps->a, len + 1);
            size_t o = 0;
            for (int k = 0; k < ps->members.n; ++k) {
                if (ps->members.v[k].node != i || ps->members.v[k].kind != kind) continue;
                if (o) out[o++] = '\n';
                size_t n = SDL_strlen(ps->members.v[k].text);
                SDL_memcpy(out + o, ps->members.v[k].text, n);
                o += n;
                /* a style switched on in a line ends with it */
                out[o++] = (char)(MERMAID_TXT_OFF + MERMAID_TXT_ITALIC);
            }
            out[o] = 0;
            if (kind == MEMBER_STEREO) nd->stereo = out;
            else if (kind == MEMBER_ATTR) nd->attrs = out;
            else nd->methods = out;
        }
    }
}

/* ---------------------------------------------------------------- sequence -- */

static int actor_for(Parser *ps, Str id)
{
    MermaidSeq *s = &ps->doc->seq;
    id = trim(id);
    for (int i = 0; i < s->actors.n; ++i) {
        if (str_eq_cstr(s->actors.v[i].id, id)) return i;
    }
    MermaidActor *a = MERMAID_PUSH(s->actors);
    SDL_zerop(a);
    a->id = mermaid_strndup(ps->a, id.p, id.n);
    a->label = a->id;
    return s->actors.n - 1;
}

static MermaidSeqEvent *seq_event(Parser *ps, MermaidSeqKind kind)
{
    MermaidSeqEvent *e = MERMAID_PUSH(ps->doc->seq.events);
    SDL_zerop(e);
    e->kind = kind;
    e->a = e->b = -1;
    return e;
}

static void seq_participant(Parser *ps, Str rest, bool stick)
{
    /* participant A as Alice / participant A@{...} */
    Str id = rest, label = {NULL, 0};
    for (size_t i = 0; i + 4 <= rest.n; ++i) {
        if (is_space(rest.p[i]) && SDL_strncasecmp(rest.p + i + 1, "as", 2) == 0 && is_space(rest.p[i + 3])) {
            id = trim((Str){rest.p, i});
            label = trim((Str){rest.p + i + 4, rest.n - i - 4});
            break;
        }
    }
    const char *at = mem_chr(id.p, '@', id.n);
    if (at) {
        Str attrs = {at, id.n - (size_t)(at - id.p)};
        for (size_t i = 0; i + 5 < attrs.n; ++i) {
            if (SDL_strncmp(attrs.p + i, "actor", 5) == 0) stick = true;
        }
        id = trim((Str){id.p, (size_t)(at - id.p)});
    }
    if (!id.n) return;
    int idx = actor_for(ps, id);
    MermaidActor *a = &ps->doc->seq.actors.v[idx];
    if (label.n) a->label = clean_text(ps->a, label);
    a->stick = stick;
}

static void seq_line(Parser *ps, Str st, bool *autonumber, int *number, int *depth, uint8_t *box_stack)
{
    Str rest = {0};
    if (keyword(st, "participant", &rest)) { seq_participant(ps, rest, false); return; }
    if (keyword(st, "actor", &rest)) { seq_participant(ps, rest, true); return; }
    if (keyword(st, "create", &rest)) {
        Str r2 = {0};
        if (keyword(rest, "participant", &r2)) seq_participant(ps, r2, false);
        else if (keyword(rest, "actor", &r2)) seq_participant(ps, r2, true);
        return;
    }
    if (keyword(st, "destroy", NULL) || keyword(st, "link", NULL) || keyword(st, "links", NULL) ||
        keyword(st, "properties", NULL) || keyword(st, "details", NULL) || starts_with_ci(st, "accTitle") ||
        starts_with_ci(st, "accDescr")) {
        return;
    }
    if (keyword(st, "autonumber", &rest)) {
        if (str_eq(rest, "off")) { *autonumber = false; return; }
        *autonumber = true;
        if (rest.n && SDL_isdigit((unsigned char)rest.p[0])) *number = SDL_atoi(rest.p) - 1;
        return;
    }
    if (keyword(st, "title", &rest) || starts_with_ci(st, "title:")) {
        if (starts_with_ci(st, "title:")) rest = trim((Str){st.p + 6, st.n - 6});
        ps->doc->title = clean_text(ps->a, rest);
        return;
    }
    if (keyword(st, "activate", &rest)) {
        MermaidSeqEvent *e = seq_event(ps, MERMAID_SEQ_ACTIVATE);
        e->a = actor_for(ps, rest);
        return;
    }
    if (keyword(st, "deactivate", &rest)) {
        MermaidSeqEvent *e = seq_event(ps, MERMAID_SEQ_DEACTIVATE);
        e->a = actor_for(ps, rest);
        return;
    }
    if (keyword(st, "note", &rest)) {
        uint8_t pos;
        Str r2 = {0};
        if (keyword(rest, "left", &r2) && keyword(r2, "of", &r2)) pos = MERMAID_NOTE_LEFT;
        else if (keyword(rest, "right", &r2) && keyword(r2, "of", &r2)) pos = MERMAID_NOTE_RIGHT;
        else if (keyword(rest, "over", &r2)) pos = MERMAID_NOTE_OVER;
        else return;
        const char *colon = mem_chr(r2.p, ':', r2.n);
        Str who = colon ? (Str){r2.p, (size_t)(colon - r2.p)} : r2;
        Str text = colon ? (Str){colon + 1, r2.n - (size_t)(colon - r2.p) - 1} : (Str){"", 0};
        const char *comma = mem_chr(who.p, ',', who.n);
        MermaidSeqEvent *e = seq_event(ps, MERMAID_SEQ_NOTE);
        e->note_pos = pos;
        if (comma) {
            int a = actor_for(ps, (Str){who.p, (size_t)(comma - who.p)});
            int b = actor_for(ps, (Str){comma + 1, who.n - (size_t)(comma - who.p) - 1});
            e = &ps->doc->seq.events.v[ps->doc->seq.events.n - 1];
            e->a = a, e->b = b;
        } else {
            int a = actor_for(ps, who);
            e = &ps->doc->seq.events.v[ps->doc->seq.events.n - 1];
            e->a = e->b = a;
        }
        e->text = clean_text(ps->a, text);
        return;
    }
    static const char *blocks[] = {"loop", "alt", "opt", "par", "critical", "break", "rect", "box"};
    for (size_t i = 0; i < SDL_arraysize(blocks); ++i) {
        if (!keyword(st, blocks[i], &rest)) continue;
        bool is_box = i == 7;
        if (*depth < 64) box_stack[*depth] = is_box;
        (*depth)++;
        if (is_box) return; /* participant groups: not drawn */
        MermaidSeqEvent *e = seq_event(ps, MERMAID_SEQ_BLOCK);
        if (i == 6) {
            uint32_t c = 0;
            if (mermaid_parse_color(rest.p, rest.n, &c)) e->rect_color = c;
            else e->rect_color = 0x80808030;
        } else {
            e->keyword = blocks[i];
            e->text = clean_text(ps->a, rest);
        }
        return;
    }
    if (keyword(st, "else", &rest) || keyword(st, "and", &rest) || keyword(st, "option", &rest)) {
        MermaidSeqEvent *e = seq_event(ps, MERMAID_SEQ_ELSE);
        e->text = clean_text(ps->a, rest);
        return;
    }
    if (str_eq(st, "end")) {
        if (*depth > 0) {
            (*depth)--;
            if (*depth < 64 && box_stack[*depth]) return;
        }
        seq_event(ps, MERMAID_SEQ_END);
        return;
    }

    /* A->>B: text */
    static const struct { const char *op; MermaidLine line; MermaidHead head; bool both; } arrows[] = {
        {"<<-->>", MERMAID_DOTTED, MERMAID_HEAD_ARROW, true}, {"<<->>", MERMAID_SOLID, MERMAID_HEAD_ARROW, true},
        {"-->>", MERMAID_DOTTED, MERMAID_HEAD_ARROW, false}, {"->>", MERMAID_SOLID, MERMAID_HEAD_ARROW, false},
        {"--x", MERMAID_DOTTED, MERMAID_HEAD_CROSS, false}, {"-x", MERMAID_SOLID, MERMAID_HEAD_CROSS, false},
        {"--)", MERMAID_DOTTED, MERMAID_HEAD_OPEN, false}, {"-)", MERMAID_SOLID, MERMAID_HEAD_OPEN, false},
        {"-->", MERMAID_DOTTED, MERMAID_HEAD_NONE, false}, {"->", MERMAID_SOLID, MERMAID_HEAD_NONE, false},
    };
    const char *colon = mem_chr(st.p, ':', st.n);
    Str head = colon ? (Str){st.p, (size_t)(colon - st.p)} : st;
    for (size_t pos = 0; pos < head.n; ++pos) {
        for (size_t k = 0; k < SDL_arraysize(arrows); ++k) {
            size_t on = SDL_strlen(arrows[k].op);
            if (pos + on > head.n || SDL_memcmp(head.p + pos, arrows[k].op, on) != 0) continue;
            Str from = trim((Str){head.p, pos});
            Str to = trim((Str){head.p + pos + on, head.n - pos - on});
            int8_t act_to = 0, act_from = 0;
            if (to.n && to.p[0] == '+') act_to = 1, to.p++, to.n--;
            else if (to.n && to.p[0] == '-') act_from = -1, to.p++, to.n--;
            to = trim(to);
            if (!from.n || !to.n) return;
            int a = actor_for(ps, from), b = actor_for(ps, to);
            MermaidSeqEvent *e = seq_event(ps, MERMAID_SEQ_MESSAGE);
            e->a = a, e->b = b;
            e->line = arrows[k].line;
            e->head = arrows[k].head;
            e->head_both = arrows[k].both;
            e->act_to = act_to;
            e->act_from = act_from;
            e->text = colon ? clean_text(ps->a, (Str){colon + 1, st.n - (size_t)(colon - st.p) - 1}) : "";
            if (*autonumber) e->number = ++*number;
            return;
        }
    }
}

/* ------------------------------------------------------------------ gantt -- */

/* Days since 1970-01-01 of a proleptic Gregorian date. */
static double days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = y - era * 400;
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (double)era * 146097 + doe - 719468;
}

typedef struct GanttParse {
    const char *date_format;  /* "YYYY-MM-DD" ... */
    bool numeric_ms;          /* dateFormat x */
} GanttParse;

/* A date in the chart's dateFormat (YYYY MM DD HH mm ss and separators);
 * days, or seconds for dateFormat X / x. */
static bool gantt_date(const MermaidGantt *g, const GanttParse *gp, Str v, double *out)
{
    v = trim(v);
    if (!v.n) return false;
    char buf[64];
    size_t n = SDL_min(v.n, sizeof buf - 1);
    SDL_memcpy(buf, v.p, n);
    buf[n] = 0;
    if (g->numeric) {
        char *end;
        double x = SDL_strtod(buf, &end);
        if (end == buf || *end) return false;
        *out = gp->numeric_ms ? x / 1000.0 : x;
        return true;
    }
    const char *f = gp->date_format ? gp->date_format : "YYYY-MM-DD";
    int y = 1970, mo = 1, d = 1, hh = 0, mi = 0, ss = 0;
    const char *p = buf;
    while (*f) {
        int *dst = NULL, digits = 0;
        if (!SDL_strncmp(f, "YYYY", 4)) dst = &y, digits = 4, f += 4;
        else if (!SDL_strncmp(f, "YY", 2)) dst = &y, digits = 2, f += 2;
        else if (!SDL_strncmp(f, "MM", 2)) dst = &mo, digits = 2, f += 2;
        else if (!SDL_strncmp(f, "DD", 2)) dst = &d, digits = 2, f += 2;
        else if (!SDL_strncmp(f, "HH", 2)) dst = &hh, digits = 2, f += 2;
        else if (!SDL_strncmp(f, "mm", 2)) dst = &mi, digits = 2, f += 2;
        else if (!SDL_strncmp(f, "ss", 2)) dst = &ss, digits = 2, f += 2;
        else if (*f == 'M' || *f == 'D' || *f == 'H' || *f == 'm' || *f == 's') {
            dst = *f == 'M' ? &mo : *f == 'D' ? &d : *f == 'H' ? &hh : *f == 'm' ? &mi : &ss;
            digits = 2, f += 1;
        }
        if (dst) {
            int val = 0, k = 0;
            while (k < digits && SDL_isdigit((unsigned char)*p)) val = val * 10 + (*p++ - '0'), ++k;
            if (!k) return false;
            if (dst == &y && digits == 2) val += 2000;
            *dst = val;
        } else {
            if (*p != *f) return false;
            ++p, ++f;
        }
    }
    if (*p) return false;
    *out = days_from_civil(y, mo, d) + (hh * 3600 + mi * 60 + ss) / 86400.0;
    return true;
}

/* "3d", "12h", "1w", "500ms"; in days, or seconds for numeric charts. */
static bool gantt_duration(const MermaidGantt *g, Str v, double *out)
{
    v = trim(v);
    char buf[32];
    size_t n = SDL_min(v.n, sizeof buf - 1);
    SDL_memcpy(buf, v.p, n);
    buf[n] = 0;
    char *end;
    double x = SDL_strtod(buf, &end);
    if (end == buf) return false;
    double secs = 0;
    if (!SDL_strcmp(end, "ms")) secs = x / 1000;
    else if (!SDL_strcmp(end, "s")) secs = x;
    else if (!SDL_strcmp(end, "m")) secs = x * 60;
    else if (!SDL_strcmp(end, "h")) secs = x * 3600;
    else if (!SDL_strcmp(end, "d")) secs = x * 86400;
    else if (!SDL_strcmp(end, "w")) secs = x * 7 * 86400;
    else if (!SDL_strcmp(end, "M")) secs = x * 30 * 86400;
    else if (!SDL_strcmp(end, "y")) secs = x * 365 * 86400;
    else return false;
    *out = g->numeric ? secs : secs / 86400;
    return true;
}

static int gantt_find(const MermaidGantt *g, Str id)
{
    for (int i = 0; i < g->tasks.n; ++i) {
        if (str_eq_cstr(g->tasks.v[i].id, id)) return i;
    }
    return -1;
}

/* "after a b": the latest end of those tasks. */
static bool gantt_after(const MermaidGantt *g, Str v, bool until, double *out)
{
    Str rest = {0};
    if (!keyword(v, until ? "until" : "after", &rest)) return false;
    bool any = false;
    double best = until ? 1e300 : -1e300;
    size_t i = 0;
    while (i < rest.n) {
        while (i < rest.n && is_space(rest.p[i])) ++i;
        size_t s0 = i;
        while (i < rest.n && !is_space(rest.p[i])) ++i;
        if (i == s0) break;
        int t = gantt_find(g, (Str){rest.p + s0, i - s0});
        if (t < 0) continue;
        double x = until ? g->tasks.v[t].start : g->tasks.v[t].end;
        best = until ? SDL_min(best, x) : SDL_max(best, x);
        any = true;
    }
    if (any) *out = best;
    return any;
}

static void gantt_line(Parser *ps, GanttParse *gp, Str st, int *section)
{
    MermaidGantt *g = &ps->doc->gantt;
    Str rest = {0};
    if (keyword(st, "title", &rest)) { ps->doc->title = clean_text(ps->a, rest); return; }
    if (keyword(st, "dateFormat", &rest)) {
        g->numeric = str_eq(rest, "X") || str_eq(rest, "x");
        gp->numeric_ms = str_eq(rest, "x");
        gp->date_format = mermaid_strndup(ps->a, rest.p, rest.n);
        return;
    }
    if (keyword(st, "axisFormat", &rest)) { g->axis_format = mermaid_strndup(ps->a, rest.p, rest.n); return; }
    if (keyword(st, "section", &rest)) {
        *MERMAID_PUSH(g->sections) = clean_text(ps->a, rest);
        *section = g->sections.n - 1;
        return;
    }
    static const char *ignored[] = {"excludes", "includes", "todayMarker", "tickInterval", "weekday", "weekend",
                                    "inclusiveEndDates", "topAxis", "displayMode", "click", "accTitle", "accDescr"};
    for (size_t i = 0; i < SDL_arraysize(ignored); ++i) {
        if (starts_with_ci(st, ignored[i])) return;
    }
    const char *colon = mem_chr(st.p, ':', st.n);
    if (!colon) return;
    Str label = trim((Str){st.p, (size_t)(colon - st.p)});
    Str data = trim((Str){colon + 1, st.n - (size_t)(colon - st.p) - 1});
    Str items[8] = {{0}};
    int ni = 0;
    size_t i = 0;
    while (i <= data.n && ni < 8) {
        size_t s0 = i;
        while (i < data.n && data.p[i] != ',') ++i;
        items[ni++] = trim((Str){data.p + s0, i - s0});
        ++i;
    }
    MermaidTask t;
    SDL_zero(t);
    t.section = *section;
    t.label = clean_text(ps->a, label);
    int k = 0;
    for (; k < ni; ++k) {
        if (str_eq(items[k], "done")) t.flags |= MERMAID_TASK_DONE;
        else if (str_eq(items[k], "active")) t.flags |= MERMAID_TASK_ACTIVE;
        else if (str_eq(items[k], "crit")) t.flags |= MERMAID_TASK_CRIT;
        else if (str_eq(items[k], "milestone")) t.flags |= MERMAID_TASK_MILESTONE;
        else break;
    }
    Str *rest_items = items + k;
    int nr = ni - k;
    Str start_s = {NULL, 0}, end_s = {NULL, 0};
    if (nr >= 3) t.id = mermaid_strndup(ps->a, rest_items[0].p, rest_items[0].n), start_s = rest_items[1], end_s = rest_items[2];
    else if (nr == 2) start_s = rest_items[0], end_s = rest_items[1];
    else if (nr == 1) end_s = rest_items[0];
    else return;
    double prev_end = g->tasks.n ? g->tasks.v[g->tasks.n - 1].end : 0;
    if (start_s.p) {
        if (!gantt_after(g, start_s, false, &t.start) && !gantt_date(g, gp, start_s, &t.start)) {
            /* two items "id, duration": the id comes first */
            if (nr == 2) {
                t.id = mermaid_strndup(ps->a, start_s.p, start_s.n);
            }
            t.start = prev_end;
        }
    } else {
        t.start = prev_end;
    }
    double dur = 0;
    if (gantt_after(g, end_s, true, &t.end)) {
    } else if (gantt_date(g, gp, end_s, &t.end)) {
    } else if (gantt_duration(g, end_s, &dur)) {
        t.end = t.start + dur;
    } else {
        t.end = t.start + (g->numeric ? 1 : 1);
    }
    if (t.flags & MERMAID_TASK_MILESTONE) t.end = t.start;
    if (t.end < t.start) t.end = t.start;
    *MERMAID_PUSH(g->tasks) = t;
}

/* ------------------------------------------------------------------ entry -- */

MermaidDoc *mermaid_parse(const char *src, size_t len)
{
    if (!src) return NULL;
    LineIter it = {src, src + len};
    MermaidDoc *doc = SDL_calloc(1, sizeof *doc);
    if (!doc) return NULL;
    Parser ps;
    SDL_zero(ps);
    ps.doc = doc;
    ps.a = &doc->arena;

    Str line = {0};
    if (!next_line(&it, &line)) goto fail;
    /* Front matter: --- title: ... --- */
    if (str_eq(line, "---")) {
        while (next_line(&it, &line) && !str_eq(line, "---")) {
            Str rest = {0};
            if (starts_with_ci(line, "title:")) {
                rest = trim((Str){line.p + 6, line.n - 6});
                doc->title = clean_text(ps.a, rest);
            }
        }
        if (!next_line(&it, &line)) goto fail;
    }

    Str rest = {0};
    if (keyword(line, "graph", &rest) || keyword(line, "flowchart", &rest) ||
        keyword(line, "flowchart-elk", &rest)) {
        doc->kind = MERMAID_FLOWCHART;
        doc->flow.dir = MERMAID_TB;
        size_t k = 0;
        while (k < rest.n && !is_space(rest.p[k]) && rest.p[k] != ';') ++k;
        Str dir = {rest.p, k};
        if (str_eq(dir, "LR")) doc->flow.dir = MERMAID_LR;
        else if (str_eq(dir, "RL")) doc->flow.dir = MERMAID_RL;
        else if (str_eq(dir, "BT")) doc->flow.dir = MERMAID_BT;
        else if (str_eq(dir, "TB") || str_eq(dir, "TD") || !dir.n) doc->flow.dir = MERMAID_TB;
        else k = 0; /* no direction: the rest is a statement */
        Str more = trim((Str){rest.p + k, rest.n - k});
        while (more.n && more.p[0] == ';') more.p++, more.n--;
        if (more.n) flow_line(&ps, more);
        while (next_line(&it, &line)) flow_line(&ps, line);
        flow_finish(&ps);
        int live = 0;
        for (int i = 0; i < doc->flow.nodes.n; ++i) live += !doc->flow.nodes.v[i].dead;
        if (!live) goto fail;
    } else if (keyword(line, "classDiagram", NULL) || keyword(line, "classDiagram-v2", NULL)) {
        doc->kind = MERMAID_CLASSES;
        doc->flow.dir = MERMAID_TB;
        ps.body = -1;
        while (next_line(&it, &line)) class_statement(&ps, line);
        class_finish(&ps);
        flow_finish(&ps);
        if (!doc->flow.nodes.n) goto fail;
    } else if (keyword(line, "gantt", NULL)) {
        doc->kind = MERMAID_GANTT;
        GanttParse gp;
        SDL_zero(gp);
        int section = -1;
        while (next_line(&it, &line)) gantt_line(&ps, &gp, line, &section);
        if (!doc->gantt.tasks.n) goto fail;
    } else if (keyword(line, "sequenceDiagram", NULL)) {
        doc->kind = MERMAID_SEQUENCE;
        bool autonumber = false;
        int number = 0, depth = 0;
        uint8_t box_stack[64];
        while (next_line(&it, &line)) seq_line(&ps, line, &autonumber, &number, &depth, box_stack);
        if (!doc->seq.actors.n) goto fail;
    } else {
        goto fail;
    }
    SDL_free(ps.uses.v);
    SDL_free(ps.link_styles.v);
    SDL_free(ps.members.v);
    return doc;
fail:
    SDL_free(ps.uses.v);
    SDL_free(ps.link_styles.v);
    SDL_free(ps.members.v);
    mermaid_doc_free(doc);
    return NULL;
}
