/* Links that render diagram code blocks on the web; see diagram.h. */
#include "diagram.h"

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdbool.h>

/* Info string word -> kroki.io diagram type. */
static const struct { const char *lang, *kroki; } kinds[] = {
    {"mermaid", "mermaid"},       {"mmd", "mermaid"},
    {"plantuml", "plantuml"},     {"puml", "plantuml"},     {"uml", "plantuml"},
    {"c4plantuml", "c4plantuml"}, {"c4", "c4plantuml"},
    {"graphviz", "graphviz"},     {"dot", "graphviz"},      {"gv", "graphviz"},
    {"d2", "d2"},                 {"dbml", "dbml"},         {"ditaa", "ditaa"},
    {"erd", "erd"},               {"excalidraw", "excalidraw"},
    {"goat", "goat"},             {"nomnoml", "nomnoml"},   {"pikchr", "pikchr"},
    {"structurizr", "structurizr"}, {"svgbob", "svgbob"},   {"bob", "svgbob"},
    {"symbolator", "symbolator"}, {"tikz", "tikz"},         {"umlet", "umlet"},
    {"vega", "vega"},             {"vegalite", "vegalite"}, {"vega-lite", "vegalite"},
    {"wavedrom", "wavedrom"},     {"wireviz", "wireviz"},   {"bpmn", "bpmn"},
    {"bytefield", "bytefield"},   {"blockdiag", "blockdiag"}, {"seqdiag", "seqdiag"},
    {"actdiag", "actdiag"},       {"nwdiag", "nwdiag"},     {"packetdiag", "packetdiag"},
    {"rackdiag", "rackdiag"},
};

/* kroki type for the first word of an info string, NULL if none. */
static const char *kroki_type(const char *lang, size_t n)
{
    size_t w = 0;
    while (w < n && lang[w] != ' ' && lang[w] != '\t' && lang[w] != '{' && lang[w] != ',') ++w;
    for (size_t i = 0; i < SDL_arraysize(kinds); ++i) {
        if (SDL_strlen(kinds[i].lang) == w && SDL_strncasecmp(kinds[i].lang, lang, w) == 0) return kinds[i].kroki;
    }
    return NULL;
}

const char *diagram_site(const char *lang, size_t lang_len)
{
    const char *k = lang ? kroki_type(lang, lang_len) : NULL;
    if (!k) return NULL;
    return SDL_strcmp(k, "mermaid") == 0 ? "mermaid.live" : "kroki.io";
}

/* ------------------------------------------------------------ buffer -- */

typedef struct Buf {
    uint8_t *p;
    size_t len, cap;
    bool oom;
} Buf;

static void put(Buf *b, const void *s, size_t n)
{
    if (b->oom || n == 0) return;
    if (b->len + n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n) cap *= 2;
        uint8_t *p = SDL_realloc(b->p, cap);
        if (!p) { b->oom = true; return; }
        b->p = p;
        b->cap = cap;
    }
    SDL_memcpy(b->p + b->len, s, n);
    b->len += n;
}

static void putc8(Buf *b, uint8_t c) { put(b, &c, 1); }

/* ----------------------------------------------------------- deflate -- */

/* A small zlib compressor: LZ77 with hash chains and the fixed Huffman
 * codes (RFC 1950/1951). Diagrams are a few KB of text; this keeps URLs
 * short without a zlib dependency. */

typedef struct Bits {
    Buf *out;
    uint32_t acc;
    int n;
} Bits;

static void bits(Bits *w, uint32_t value, int count) /* LSB first */
{
    w->acc |= value << w->n;
    w->n += count;
    while (w->n >= 8) {
        putc8(w->out, (uint8_t)w->acc);
        w->acc >>= 8;
        w->n -= 8;
    }
}

static void huff(Bits *w, uint32_t code, int len) /* Huffman codes go MSB first */
{
    uint32_t r = 0;
    for (int i = 0; i < len; ++i) r |= ((code >> i) & 1u) << (len - 1 - i);
    bits(w, r, len);
}

static void lit(Bits *w, int sym)
{
    if (sym < 144) huff(w, 0x30 + (uint32_t)sym, 8);
    else if (sym < 256) huff(w, 0x190 + (uint32_t)(sym - 144), 9);
    else if (sym < 280) huff(w, (uint32_t)(sym - 256), 7);
    else huff(w, 0xC0 + (uint32_t)(sym - 280), 8);
}

static const uint16_t len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                      35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                      3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                       193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                       6145, 8193, 12289, 16385, 24577};
static const uint8_t dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                       6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static void match(Bits *w, int len, int dist)
{
    int i = 28;
    while (len_base[i] > len) --i;
    lit(w, 257 + i);
    if (len_extra[i]) bits(w, (uint32_t)(len - len_base[i]), len_extra[i]);
    int d = 29;
    while (dist_base[d] > dist) --d;
    huff(w, (uint32_t)d, 5);
    if (dist_extra[d]) bits(w, (uint32_t)(dist - dist_base[d]), dist_extra[d]);
}

#define WINDOW 32768
#define HASH_BITS 14
#define MAX_CHAIN 64

static uint32_t hash3(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]) * 2654435761u >> (32 - HASH_BITS);
}

static bool zlib_compress(const uint8_t *src, size_t n, Buf *out)
{
    int32_t *head = SDL_malloc(sizeof(int32_t) << HASH_BITS);
    int32_t *prev = SDL_malloc(sizeof(int32_t) * (n ? n : 1));
    if (!head || !prev) { SDL_free(head); SDL_free(prev); return false; }
    for (size_t i = 0; i < (1u << HASH_BITS); ++i) head[i] = -1;

    putc8(out, 0x78); /* deflate, 32K window */
    putc8(out, 0xDA); /* best compression; header check bits */
    Bits w = {out, 0, 0};
    bits(&w, 1, 1);   /* final block */
    bits(&w, 1, 2);   /* fixed Huffman codes */

    size_t i = 0;
    while (i < n) {
        int best = 0, best_dist = 0;
        if (i + 3 <= n) {
            uint32_t h = hash3(src + i);
            int chain = MAX_CHAIN;
            for (int32_t c = head[h]; c >= 0 && chain-- > 0 && i - (size_t)c <= WINDOW; c = prev[c]) {
                size_t max = n - i < 258 ? n - i : 258;
                size_t l = 0;
                while (l < max && src[(size_t)c + l] == src[i + l]) ++l;
                if ((int)l > best) {
                    best = (int)l;
                    best_dist = (int)(i - (size_t)c);
                    if (l == max) break;
                }
            }
        }
        size_t step = best >= 3 ? (size_t)best : 1;
        if (best >= 3) match(&w, best, best_dist);
        else lit(&w, src[i]);
        for (size_t k = i; k < i + step; ++k) {
            if (k + 3 > n) break;
            uint32_t h = hash3(src + k);
            prev[k] = head[h];
            head[h] = (int32_t)k;
        }
        i += step;
    }
    lit(&w, 256); /* end of block */
    if (w.n) bits(&w, 0, 8 - w.n);

    uint32_t a = 1, b = 0; /* Adler-32, big endian */
    for (size_t k = 0; k < n; ++k) {
        a = (a + src[k]) % 65521;
        b = (b + a) % 65521;
    }
    uint32_t adler = b << 16 | a;
    uint8_t tail[4] = {(uint8_t)(adler >> 24), (uint8_t)(adler >> 16), (uint8_t)(adler >> 8), (uint8_t)adler};
    put(out, tail, 4);
    SDL_free(head);
    SDL_free(prev);
    return !out->oom;
}

/* base64url without padding (both sites accept it). */
static void base64url(const uint8_t *s, size_t n, Buf *out)
{
    static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    size_t i = 0;
    for (; i + 3 <= n; i += 3) {
        uint32_t v = (uint32_t)s[i] << 16 | (uint32_t)s[i + 1] << 8 | s[i + 2];
        char q[4] = {abc[v >> 18], abc[(v >> 12) & 63], abc[(v >> 6) & 63], abc[v & 63]};
        put(out, q, 4);
    }
    if (n - i == 1) {
        uint32_t v = (uint32_t)s[i] << 16;
        char q[2] = {abc[v >> 18], abc[(v >> 12) & 63]};
        put(out, q, 2);
    } else if (n - i == 2) {
        uint32_t v = (uint32_t)s[i] << 16 | (uint32_t)s[i + 1] << 8;
        char q[3] = {abc[v >> 18], abc[(v >> 12) & 63], abc[(v >> 6) & 63]};
        put(out, q, 3);
    }
}

static void json_string(Buf *b, const char *s, size_t n)
{
    putc8(b, '"');
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { putc8(b, '\\'); putc8(b, c); }
        else if (c == '\n') put(b, "\\n", 2);
        else if (c == '\r') put(b, "\\r", 2);
        else if (c == '\t') put(b, "\\t", 2);
        else if (c < 0x20) {
            char esc[8];
            SDL_snprintf(esc, sizeof esc, "\\u%04x", c);
            put(b, esc, 6);
        } else putc8(b, c);
    }
    putc8(b, '"');
}

char *diagram_url(const char *lang, size_t lang_len, const char *code, size_t code_len)
{
    const char *type = lang ? kroki_type(lang, lang_len) : NULL;
    if (!type) return NULL;
    const bool mermaid = SDL_strcmp(type, "mermaid") == 0;

    /* mermaid.live takes its editor state as JSON; kroki the plain source. */
    Buf src = {0};
    if (mermaid) {
        put(&src, "{\"code\":", 8);
        json_string(&src, code, code_len);
        static const char rest[] = ",\"mermaid\":\"{\\n  \\\"theme\\\": \\\"default\\\"\\n}\","
                                   "\"autoSync\":true,\"updateDiagram\":true}";
        put(&src, rest, sizeof rest - 1);
    } else {
        put(&src, code, code_len);
    }
    Buf z = {0}, url = {0};
    bool ok = !src.oom && zlib_compress(src.p ? src.p : (const uint8_t *)"", src.len, &z);
    if (ok) {
        char prefix[64];
        if (mermaid) SDL_strlcpy(prefix, "https://mermaid.live/edit#pako:", sizeof prefix);
        else SDL_snprintf(prefix, sizeof prefix, "https://kroki.io/%s/svg/", type);
        put(&url, prefix, SDL_strlen(prefix));
        base64url(z.p, z.len, &url);
        putc8(&url, 0);
        ok = !url.oom;
    }
    SDL_free(src.p);
    SDL_free(z.p);
    if (!ok) { SDL_free(url.p); return NULL; }
    return (char *)url.p;
}
