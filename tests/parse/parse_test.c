/* mdv_parse_test INPUT.md EXPECTED.txt
 *
 * Parses INPUT.md with document_parse (the same code the viewer uses) and
 * compares a text dump of the result (blocks, display text, styled spans,
 * table cells, anchors) with EXPECTED.txt. On a difference it prints the
 * first differing line of both and the whole new dump, and fails.
 *
 * With the environment variable MDV_UPDATE_GOLDEN=1 it writes the dump to
 * EXPECTED.txt instead (and passes): run the tests that way after a change
 * that is meant to alter the output, then review the diff with git. */
#include <SDL3/SDL.h>
#include <stdio.h>

#include "document.h"

typedef struct Out {
    char *s;
    size_t len, cap;
} Out;

static void put(Out *o, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = SDL_vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof buf) n = (int)sizeof buf - 1;
    if (o->len + (size_t)n + 1 > o->cap) {
        o->cap = (o->len + (size_t)n + 1) * 2;
        o->s = SDL_realloc(o->s, o->cap);
    }
    SDL_memcpy(o->s + o->len, buf, (size_t)n + 1);
    o->len += (size_t)n;
}

/* A string in double quotes, with \n, \t, \" and \\ escaped. */
static void put_quoted(Out *o, const char *s, size_t len)
{
    put(o, "\"");
    for (size_t i = 0; i < len; ++i) {
        const char c = s[i];
        if (c == '\n') put(o, "\\n");
        else if (c == '\t') put(o, "\\t");
        else if (c == '"') put(o, "\\\"");
        else if (c == '\\') put(o, "\\\\");
        else if ((unsigned char)c < 0x20) put(o, "\\x%02x", (unsigned char)c);
        else put(o, "%c", c);
    }
    put(o, "\"");
}

static const char *const KINDS[] = {"paragraph", "heading", "code", "rule", "table", "html"};
static const char *const ALERTS[] = {"", "note", "tip", "important", "warning", "caution"};

static void put_style(Out *o, unsigned style)
{
    static const char *const names[] = {"bold", "italic", "code", "strike", "link", "image",
                                        "kbd", "sub", "sup", "color", "math"};
    for (int i = 0; i < (int)SDL_arraysize(names); ++i) {
        if (style & (1u << i)) put(o, " %s", names[i]);
    }
}

static void put_spans(Out *o, const Document *d, uint32_t first, uint32_t count, const char *indent)
{
    for (uint32_t k = 0; k < count; ++k) {
        const Span *sp = &d->spans[first + k];
        put(o, "%sspan %u+%u", indent, sp->start, sp->len);
        put_style(o, sp->style);
        if (sp->style & ST_COLOR) put(o, " rgba=%08x", d->colors[sp->color - 1]);
        else if (sp->color) put(o, " hl=%u", sp->color);
        if (sp->url_len) {
            put(o, " url=");
            put_quoted(o, document_str(d, sp->url), sp->url_len);
        }
        if (sp->href_len) {
            put(o, " href=");
            put_quoted(o, document_str(d, sp->href), sp->href_len);
        }
        if (sp->img_w || sp->img_h) put(o, " size=%ux%u", sp->img_w, sp->img_h);
        put(o, "\n");
    }
}

static char *dump(const Document *d)
{
    Out o = {0};
    if (d->error) put(&o, "error: %s\n", d->error);
    for (int i = 0; i < d->block_count; ++i) {
        const Block *b = &d->blocks[i];
        put(&o, "%d %s", i, KINDS[b->kind]);
        if (b->kind == BLOCK_HEADING) put(&o, " h%d", b->level);
        put(&o, " line=%u", b->src_line);
        if (b->list_depth) put(&o, " list=%d", b->list_depth);
        if (b->quote_depth) put(&o, " quote=%d", b->quote_depth);
        if (b->task) put(&o, " task=%s", b->task == TASK_CHECKED ? "x" : "_");
        if (b->alert) put(&o, " alert=%s%s", ALERTS[b->alert], b->alert_title ? "+title" : "");
        if (b->autolink) put(&o, " autolink");
        if (b->html) put(&o, " from-html");
        if (b->center) put(&o, " center");
        if (b->details) put(&o, " details=%d", b->details);
        if (b->marker_len) {
            put(&o, " marker=");
            put_quoted(&o, document_str(d, b->marker), b->marker_len);
        }
        if (b->lang_len) {
            put(&o, " lang=");
            put_quoted(&o, document_str(d, b->lang), b->lang_len);
        }
        if (b->kind == BLOCK_TABLE) {
            put(&o, " %ux%u align=", b->rows, b->cols);
            for (int c = 0; c < b->cols; ++c) put(&o, "%c", "lcr"[table_align(b, c)]);
        }
        put(&o, "\n");
        if (b->text_len) {
            put(&o, "  text ");
            put_quoted(&o, document_str(d, b->text), b->text_len);
            put(&o, "\n");
        }
        put_spans(&o, d, b->span_first, b->span_count, "  ");
        for (uint32_t c = 0; c < b->cell_count; ++c) {
            const TableCell *cell = &d->cells[b->cell_first + c];
            put(&o, "  cell %u,%u ", cell->row, cell->col);
            put_quoted(&o, document_str(d, cell->text), cell->text_len);
            put(&o, "\n");
            put_spans(&o, d, cell->span_first, cell->span_count, "    ");
        }
    }
    for (uint32_t i = 0; i < d->anchor_count; ++i) {
        const DocAnchor *a = &d->anchors[i];
        put(&o, "anchor ");
        put_quoted(&o, document_str(d, a->name), a->name_len);
        put(&o, " -> %d\n", a->block);
    }
    if (!o.s) put(&o, "");
    return o.s;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: mdv_parse_test INPUT.md EXPECTED.txt\n");
        return 2;
    }
    size_t len = 0;
    char *text = SDL_LoadFile(argv[1], &len);
    if (!text) {
        fprintf(stderr, "cannot read %s: %s\n", argv[1], SDL_GetError());
        return 2;
    }
    /* Just the file name: the dump must not depend on where the tree is. */
    const char *name = argv[1];
    for (const char *p = argv[1]; *p; ++p) if (*p == '/' || *p == '\\') name = p + 1;
    Document *doc = document_parse(name, text, len);
    char *got = dump(doc);
    document_free(doc);

    int status = 0;
    const char *update = SDL_getenv("MDV_UPDATE_GOLDEN");
    if (update && *update && SDL_strcmp(update, "0") != 0) {
        SDL_IOStream *io = SDL_IOFromFile(argv[2], "wb");
        if (!io || SDL_WriteIO(io, got, SDL_strlen(got)) != SDL_strlen(got)) {
            fprintf(stderr, "cannot write %s: %s\n", argv[2], SDL_GetError());
            status = 1;
        } else {
            printf("updated %s\n", argv[2]);
        }
        if (io) SDL_CloseIO(io);
    } else {
        size_t want_len = 0;
        char *want = SDL_LoadFile(argv[2], &want_len);
        if (!want) {
            fprintf(stderr, "no expected output %s (run with MDV_UPDATE_GOLDEN=1 to create it)\n", argv[2]);
            status = 1;
        } else {
            /* Compare line by line, ignoring \r (a Windows checkout may add them). */
            const char *g = got, *w = want, *wend = want + want_len;
            int line = 1;
            for (;;) {
                const char *ge = SDL_strchr(g, '\n');
                const char *we = w;
                while (we < wend && *we != '\n') ++we;
                size_t gl = ge ? (size_t)(ge - g) : SDL_strlen(g);
                size_t wl = (size_t)(we - w);
                if (wl > 0 && w[wl - 1] == '\r') --wl;
                const bool g_done = !ge && gl == 0, w_done = w >= wend;
                if (g_done && w_done) break;
                if (g_done != w_done || gl != wl || SDL_memcmp(g, w, gl) != 0) {
                    fprintf(stderr, "%s differs from %s at line %d:\n  expected: %.*s\n  got:      %.*s\n",
                            argv[1], argv[2], line, (int)(w_done ? 5 : wl), w_done ? "(end)" : w, (int)(g_done ? 5 : gl), g_done ? "(end)" : g);
                    fprintf(stderr, "Whole output (MDV_UPDATE_GOLDEN=1 accepts it):\n%s", got);
                    status = 1;
                    break;
                }
                g = ge ? ge + 1 : g + gl;
                w = we < wend ? we + 1 : wend;
                ++line;
            }
            SDL_free(want);
        }
    }
    SDL_free(got);
    SDL_Quit();
    return status;
}
