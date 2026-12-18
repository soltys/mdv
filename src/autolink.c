/* Links the Markdown grammar does not produce: GFM bare autolinks in
 * paragraphs (https://..., www...., emails) and http(s) URLs in YAML front
 * matter. Both rewrite span lists of an already built Document. */
#include "autolink.h"
#include "document_internal.h"

#include <SDL3/SDL.h>

/* ------------------------------------------------ GFM bare autolinks -- */

/* Valid domain at t[i]: segments of letters, digits, '_' and '-' split by
 * '.', at least one '.' (unless short_ok: "http://localhost"), no '_'
 * in the last two segments. Returns its
 * length, 0 if none. */
static uint32_t gfm_domain(const char *t, uint32_t i, uint32_t n, bool short_ok)
{
    uint32_t k = i, dots = 0;
    bool us_last = false, us_prev = false, empty = true;
    while (k < n) {
        unsigned char c = (unsigned char)t[k];
        if (c == '.') {
            if (empty) break;
            if (k + 1 >= n || !(SDL_isalnum((unsigned char)t[k + 1]) || t[k + 1] == '_' || t[k + 1] == '-' ||
                                (unsigned char)t[k + 1] >= 0x80))
                break; /* a trailing '.' ends the domain */
            dots++;
            us_prev = us_last;
            us_last = false;
            empty = true;
        } else if (SDL_isalnum(c) || c == '-' || c == '_' || c >= 0x80) {
            if (c == '_') us_last = true;
            empty = false;
        } else {
            break;
        }
        k++;
    }
    if ((dots == 0 && !short_ok) || empty || us_last || us_prev) return 0;
    return k - i;
}

/* Trims trailing punctuation off an autolink t[i, k): ?!.,:*_~'" always,
 * ')' when unbalanced, and an entity-like "&name;". */
static uint32_t gfm_trim(const char *t, uint32_t i, uint32_t k)
{
    for (;;) {
        if (k <= i) return i;
        char c = t[k - 1];
        if (SDL_strchr("?!.,:*_~'\"", c)) { k--; continue; }
        if (c == ')') {
            int depth = 0;
            for (uint32_t q = i; q < k; ++q) depth += t[q] == '(' ? 1 : t[q] == ')' ? -1 : 0;
            if (depth < 0) { k--; continue; }
        }
        if (c == ';') {
            uint32_t q = k - 1;
            while (q > i && SDL_isalnum((unsigned char)t[q - 1])) q--;
            if (q > i && t[q - 1] == '&' && q < k - 1) { k = q - 1; continue; }
        }
        return k;
    }
}

/* GFM extended autolink at t[i] (www.x.y, http(s)://x.y): its length, 0
 * if none. *www is set for www. links (shown as is, opened over http). */
static uint32_t gfm_url_at(const char *t, uint32_t i, uint32_t n, bool *www)
{
    if (i > 0) {
        unsigned char p = (unsigned char)t[i - 1];
        if (SDL_isalnum(p) || p >= 0x80 || SDL_strchr("/.@-+:&=_%", p)) return 0;
    }
    uint32_t k;
    *www = false;
    if (n - i >= 8 && SDL_strncasecmp(t + i, "https://", 8) == 0) k = i + 8;
    else if (n - i >= 7 && SDL_strncasecmp(t + i, "http://", 7) == 0) k = i + 7;
    else if (n - i >= 4 && SDL_strncasecmp(t + i, "www.", 4) == 0) { k = i; *www = true; }
    else return 0;
    uint32_t d = gfm_domain(t, k, n, !*www);
    if (!d) return 0;
    k += d;
    while (k < n && !SDL_isspace((unsigned char)t[k]) && t[k] != '<') k++;
    k = gfm_trim(t, i, k);
    return k - i;
}

static bool email_local(unsigned char c) { return SDL_isalnum(c) || c == '.' || c == '-' || c == '_' || c == '+'; }

/* Email autolink around the '@' at t[at]: start in *start, length or 0. */
static uint32_t gfm_email_at(const char *t, uint32_t at, uint32_t n, uint32_t *start)
{
    uint32_t s = at;
    while (s > 0 && email_local((unsigned char)t[s - 1])) s--;
    if (s == at) return 0;
    if (s > 0 && ((unsigned char)t[s - 1] >= 0x80 || t[s - 1] == '/' || t[s - 1] == ':')) return 0;
    uint32_t k = at + 1, dots = 0;
    while (k < n) {
        unsigned char c = (unsigned char)t[k];
        if (c == '.' && k + 1 < n && (SDL_isalnum((unsigned char)t[k + 1]) || t[k + 1] == '-' || t[k + 1] == '_') &&
            t[k - 1] != '.' && t[k - 1] != '@') {
            dots++;
        } else if (!(SDL_isalnum(c) || c == '-' || c == '_')) {
            break;
        }
        k++;
    }
    if (!dots || t[k - 1] == '-' || t[k - 1] == '_') return 0;
    *start = s;
    return k - s;
}

/* Turns bare URLs and emails in an inline's display text (GFM extended
 * autolinks: www.x.y, http(s)://x.y, a@b.c) into link spans. Text that is
 * already a link, code or an image is left alone. The inline's spans are
 * the last ones in doc->spans and are rebuilt in place. */
void autolink_bare_urls(Document *doc, uint32_t text, uint32_t n, uint32_t span_first)
{
    if (n < 4) return;
    const char *t0 = doc->strings + text;
    /* Cheap reject: no URL or email can be in here. */
    uint32_t probe = 0;
    while (probe < n && t0[probe] != '.' && t0[probe] != '@') probe++;
    if (probe == n) return;
    char *t = SDL_malloc(n + 1); /* strings may move while URLs are added */
    if (!t) return;
    SDL_memcpy(t, t0, n);
    t[n] = 0;

    uint32_t *link = NULL; /* per byte: 1 + index into urls, 0 = none */
    uint8_t *bad = NULL;   /* per byte: already link / code / image */
    uint32_t (*urls)[2] = NULL;
    uint32_t nurls = 0, cap = 0;
    const uint32_t count = doc->span_count - span_first;
    for (uint32_t i = 0; i < n;) {
        uint32_t start = i, len = 0;
        bool www = false, mail = false;
        char c = t[i];
        if (c == 'h' || c == 'H' || c == 'w' || c == 'W') len = gfm_url_at(t, i, n, &www);
        else if (c == '@') { len = gfm_email_at(t, i, n, &start); mail = len != 0; }
        if (!len) { i++; continue; }
        if (!link) {
            link = SDL_calloc(n, sizeof(uint32_t));
            bad = SDL_calloc(n, 1);
            if (!link || !bad) break;
            for (uint32_t s = 0; s < count; ++s) {
                const Span *sp = &doc->spans[span_first + s];
                if (!(sp->style & (ST_LINK | ST_CODE | ST_IMAGE))) continue;
                for (uint32_t k = sp->start; k < sp->start + sp->len && k < n; ++k) bad[k] = 1;
            }
        }
        bool ok = true;
        for (uint32_t k = start; k < start + len; ++k) if (bad[k] || link[k]) { ok = false; break; }
        if (!ok) { i++; continue; }
        if (nurls == cap) {
            cap = cap ? cap * 2 : 8;
            void *grown = SDL_realloc(urls, sizeof(*urls) * cap);
            if (!grown) break;
            urls = grown;
        }
        uint32_t off = str_begin(doc);
        if (www) str_append(doc, "http://", 7);
        if (mail) str_append(doc, "mailto:", 7);
        str_append(doc, t + start, start + len - start);
        urls[nurls][0] = off;
        urls[nurls][1] = str_end(doc, off);
        nurls++;
        for (uint32_t k = start; k < start + len; ++k) link[k] = nurls;
        i = start + len;
    }
    if (nurls) {
        /* Old spans -> per-byte copies, then rebuilt split at link edges. */
        Span *old = SDL_malloc(sizeof(Span) * (count ? count : 1));
        int32_t *owner = SDL_malloc(sizeof(int32_t) * n);
        if (old && owner) {
            SDL_memcpy(old, doc->spans + span_first, sizeof(Span) * count);
            for (uint32_t k = 0; k < n; ++k) owner[k] = -1;
            for (uint32_t s = 0; s < count; ++s)
                for (uint32_t k = old[s].start; k < old[s].start + old[s].len && k < n; ++k) owner[k] = (int32_t)s;
            doc->span_count = span_first;
            for (uint32_t i = 0; i < n;) {
                uint32_t j = i;
                while (j < n && owner[j] == owner[i] && link[j] == link[i]) j++;
                /* An image is one unit: never split it. */
                if (owner[i] >= 0 && (old[owner[i]].style & ST_IMAGE)) {
                    while (j < n && owner[j] == owner[i]) j++;
                }
                if (owner[i] >= 0 || link[i]) {
                    GROW(doc->spans, doc->span_count, doc->span_cap, 256);
                    Span *sp = &doc->spans[doc->span_count++];
                    if (owner[i] >= 0) *sp = old[owner[i]];
                    else SDL_zerop(sp);
                    sp->start = i;
                    sp->len = j - i;
                    if (link[i]) {
                        sp->style |= ST_LINK;
                        sp->url = urls[link[i] - 1][0];
                        sp->url_len = urls[link[i] - 1][1];
                    }
                }
                i = j;
            }
        }
        SDL_free(old);
        SDL_free(owner);
    }
    SDL_free(urls);
    SDL_free(bad);
    SDL_free(link);
    SDL_free(t);
}

/* ------------------------------------------------- front matter links -- */

/* Length of the http:// or https:// URL at t[i], 0 if there is none. Ends
 * at whitespace, quotes and angle brackets; trailing punctuation and
 * unbalanced closing brackets are not part of it ("see https://x.org.",
 * "[https://a, https://b]"). */
static uint32_t url_at(const char *t, uint32_t i, uint32_t n)
{
    if (i > 0) {
        unsigned char p = (unsigned char)t[i - 1];
        if (SDL_isalnum(p) || p == '_' || p == '/' || p == '.' || p == '-') return 0;
    }
    uint32_t k;
    if (n - i >= 8 && SDL_strncasecmp(t + i, "https://", 8) == 0) k = i + 8;
    else if (n - i >= 7 && SDL_strncasecmp(t + i, "http://", 7) == 0) k = i + 7;
    else return 0;
    const uint32_t host = k;
    while (k < n) {
        unsigned char c = (unsigned char)t[k];
        if (c <= ' ' || c == '"' || c == '\'' || c == '<' || c == '>' || c == '`' || c == 0x7f) break;
        k++;
    }
    for (;;) {
        if (k <= host) return 0;
        char c = t[k - 1];
        if (SDL_strchr(".,;:!?*", c)) { k--; continue; }
        char open = c == ')' ? '(' : c == ']' ? '[' : c == '}' ? '{' : 0;
        if (open) {
            int depth = 0;
            for (uint32_t q = host; q < k; ++q) depth += t[q] == open ? 1 : t[q] == c ? -1 : 0;
            if (depth < 0) { k--; continue; }
        }
        break;
    }
    return k - i;
}

/* Turns the URLs of autolink blocks (YAML front matter) into link spans,
 * keeping their syntax colour; the url points into the block's own text. */
void autolink_front_matter(Document *doc)
{
    for (int bi = 0; bi < doc->block_count; ++bi) {
        Block *b = &doc->blocks[bi];
        if (!b->autolink || b->text_len == 0) continue;
        const char *t = document_str(doc, b->text);
        const uint32_t n = b->text_len;
        uint32_t *link = NULL; /* per byte: 1 + start of its URL, 0 = none */
        for (uint32_t i = 0; i < n;) {
            uint32_t len = (t[i] == 'h' || t[i] == 'H') ? url_at(t, i, n) : 0;
            if (!len) { i++; continue; }
            if (!link && !(link = SDL_calloc(n, sizeof(uint32_t)))) return;
            for (uint32_t k = i; k < i + len; ++k) link[k] = i + 1;
            i += len;
        }
        if (!link) continue;
        uint8_t *cls = SDL_calloc(n, 1);
        if (!cls) { SDL_free(link); return; }
        for (uint32_t s = 0; s < b->span_count; ++s) {
            const Span *sp = &doc->spans[b->span_first + s];
            for (uint32_t k = sp->start; k < sp->start + sp->len && k < n; ++k) cls[k] = sp->color;
        }
        /* The new list goes to the end of doc->spans; the old one is left
         * unused. */
        const uint32_t first = doc->span_count;
        for (uint32_t i = 0; i < n;) {
            uint32_t j = i;
            while (j < n && cls[j] == cls[i] && link[j] == link[i]) j++;
            if (cls[i] || link[i]) {
                GROW(doc->spans, doc->span_count, doc->span_cap, 256);
                Span *sp = &doc->spans[doc->span_count++];
                SDL_zerop(sp);
                sp->start = i;
                sp->len = j - i;
                sp->color = cls[i];
                if (link[i]) {
                    const uint32_t us = link[i] - 1;
                    sp->style = ST_LINK;
                    sp->url = b->text + us;
                    sp->url_len = url_at(t, us, n);
                }
            }
            i = j;
        }
        b->span_first = first;
        b->span_count = doc->span_count - first;
        SDL_free(cls);
        SDL_free(link);
    }
}
