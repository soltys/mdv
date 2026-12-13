#include "document.h"
#include "emoji.h"
#include "fonts.h"
#include "highlight.h"
#include "texmath.h"
#include "slug.h"
#include "timing.h"

#include <SDL3/SDL.h>
#include <tree_sitter/api.h>

const TSLanguage *tree_sitter_markdown(void);
const TSLanguage *tree_sitter_markdown_inline(void);

/* The Markdown grammars' parse tables are stored zstd-compressed and
 * unpacked on first use (src/grammar_pack.c). The first document load
 * unpacks the inline grammar on a thread of its own while the block grammar is
 * unpacked and parses on the loader thread. */
static int SDLCALL unpack_inline_grammar(void *unused)
{
    (void)unused;
    tree_sitter_markdown_inline();
    return 0;
}

static void prefetch_inline_grammar(void)
{
    static SDL_AtomicInt started;
    if (SDL_GetAtomicInt(&started) || !SDL_CompareAndSwapAtomicInt(&started, 0, 1)) return;
    SDL_Thread *t = SDL_CreateThread(unpack_inline_grammar, "mdv-grammar", NULL);
    if (t) SDL_DetachThread(t); /* else the inline pass unpacks it itself */
}

/* Inline content is collected during the block walk and parsed afterwards,
 * once all link reference definitions are known. */
typedef struct Pending {
    int block;            /* block index (a cell's table) */
    uint32_t cell;        /* 1 + index of the table cell, 0 = the block's own text */
    uint32_t raw, raw_len;
} Pending;

typedef struct LinkDef {
    uint32_t label, label_len;  /* normalised */
    uint32_t url, url_len;
} LinkDef;

typedef struct Ctx {
    uint8_t list_depth;
    uint8_t quote_depth;
    const char *marker;   /* marker of the enclosing list item, consumed by its first block */
    uint32_t marker_len;
    uint8_t task;
} Ctx;

typedef struct Builder {
    Document *doc;
    Pending *pending;
    uint32_t pending_count, pending_cap;
    LinkDef *defs;
    uint32_t def_count, def_cap;
    uint8_t details;      /* <details> opened and not closed yet, for Block.details */
    uint8_t div_depth;    /* open <div> / <p> / <center> tags of HTML blocks */
    uint8_t center_from;  /* depth of the open align="center" one, 0 = none: blocks inside are centred */
    Uint64 inline_ms;     /* time spent in the inline parser (INLINE_BUDGET_MS) */
} Builder;

/* tree-sitter-markdown's inline scanner is quadratic in long runs of
 * delimiters ("****..." 200 KB: minutes). A paragraph whose parse takes
 * longer than INLINE_STEP_MS is shown as plain text, and once a document
 * has used INLINE_BUDGET_MS in total, every slow paragraph after it gets
 * only a short try. */
#define INLINE_STEP_MS 500
#define INLINE_BUDGET_MS 3000

typedef struct ParseClock { Uint64 deadline; } ParseClock;

static bool parse_progress(TSParseState *state)
{
    const ParseClock *c = state->payload;
    return SDL_GetTicks() > c->deadline; /* true: stop */
}

typedef struct StrInput { const char *s; uint32_t n; } StrInput;

static const char *str_read(void *payload, uint32_t byte, TSPoint pos, uint32_t *bytes_read)
{
    (void)pos;
    const StrInput *in = payload;
    if (byte >= in->n) { *bytes_read = 0; return ""; }
    *bytes_read = in->n - byte;
    return in->s + byte;
}

/* Unclosed image brackets nested in each other ("![a![b![c..."): the
 * inline grammar's ambiguity doubles with each one, inside a part of
 * tree-sitter that never asks the progress callback (47 bytes of
 * "***![![![..." ran for hours). Real text never nests images this deep. */
#define MAX_OPEN_IMAGES 8

static bool too_many_open_images(const char *s, uint32_t n)
{
    uint64_t open = 0; /* bit per open '[': 1 = an image's "![" */
    int depth = 0, images = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (s[i] == '\\') { ++i; continue; }
        if (s[i] == '[') {
            const bool img = i > 0 && s[i - 1] == '!';
            if (depth < 64) open = (open & ~((uint64_t)1 << depth)) | ((uint64_t)img << depth);
            ++depth;
            if (img && ++images > MAX_OPEN_IMAGES) return true;
        } else if (s[i] == ']' && depth > 0) {
            --depth;
            if (depth < 64 && (open >> depth & 1)) --images;
        }
    }
    return false;
}

/* ts_parser_parse_string with a time limit; NULL when it ran out. */
static TSTree *parse_inline_bounded(Builder *bd, TSParser *parser, const char *s, uint32_t n)
{
    if (too_many_open_images(s, n)) return NULL; /* shown as plain text */
    const Uint64 start = SDL_GetTicks();
    const Uint64 step = bd->inline_ms < INLINE_BUDGET_MS ? INLINE_STEP_MS : 50;
    ParseClock clock = {start + step};
    StrInput str = {s, n};
    TSInput input = {&str, str_read, TSInputEncodingUTF8, NULL};
    TSParseOptions opts = {&clock, parse_progress};
    TSTree *tree = ts_parser_parse_with_options(parser, NULL, input, opts);
    if (!tree) ts_parser_reset(parser); /* cancelled: start the next one afresh */
    bd->inline_ms += SDL_GetTicks() - start;
    return tree;
}

#define GROW(arr, count, cap, init)                                       \
    do {                                                                  \
        if ((count) == (cap)) {                                           \
            (cap) = (cap) ? (cap) * 2 : (init);                           \
            (arr) = SDL_realloc((arr), sizeof(*(arr)) * (size_t)(cap));   \
        }                                                                 \
    } while (0)

/* ------------------------------------------------------------ strings -- */

static uint32_t str_begin(Document *doc) { return (uint32_t)doc->strings_len; }

static void str_append(Document *doc, const char *s, size_t n)
{
    if (doc->strings_len + n + 1 > doc->strings_cap) {
        size_t cap = doc->strings_cap ? doc->strings_cap : 4096;
        while (cap < doc->strings_len + n + 1) cap *= 2;
        doc->strings = SDL_realloc(doc->strings, cap);
        doc->strings_cap = cap;
    }
    SDL_memcpy(doc->strings + doc->strings_len, s, n);
    doc->strings_len += n;
}

static uint32_t str_end(Document *doc, uint32_t begin)
{
    uint32_t len = (uint32_t)doc->strings_len - begin;
    str_append(doc, "", 1);
    return len;
}

static uint32_t str_add(Document *doc, const char *s, size_t n, uint32_t *len)
{
    uint32_t off = str_begin(doc);
    str_append(doc, s, n);
    *len = str_end(doc, off);
    return off;
}

/* -------------------------------------------------------------- nodes -- */

static bool is(TSNode n, const char *type) { return SDL_strcmp(ts_node_type(n), type) == 0; }

static TSNode child_of_type(TSNode n, const char *type)
{
    uint32_t count = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < count; ++i) {
        TSNode c = ts_node_named_child(n, i);
        if (is(c, type)) return c;
    }
    TSNode none = {0};
    return none;
}

/* Copies the bytes of `n`, skipping nested block_continuation nodes (the
 * "> " or indentation repeated on each line of quoted / nested blocks).
 * Tabs become spaces in code (expand_tabs). */
static void append_text(Document *doc, TSNode n, bool expand_tabs)
{
    uint32_t pos = ts_node_start_byte(n);
    uint32_t end = ts_node_end_byte(n);
    uint32_t count = ts_node_child_count(n);
    uint32_t col = 0;
    for (uint32_t i = 0; i <= count; ++i) {
        uint32_t stop = end;
        TSNode c = {0};
        if (i < count) {
            c = ts_node_child(n, i);
            if (!is(c, "block_continuation")) continue;
            stop = ts_node_start_byte(c);
        }
        for (uint32_t p = pos; p < stop && p < end; ++p) {
            char ch = doc->source[p];
            if (ch == '\r') continue;
            if (ch == '\t' && expand_tabs) {
                do { str_append(doc, " ", 1); col++; } while (col % 4);
                continue;
            }
            col = ch == '\n' ? 0 : col + 1;
            str_append(doc, &ch, 1);
        }
        if (i < count) pos = ts_node_end_byte(c);
    }
}

static void trim_trailing(Document *doc, uint32_t begin)
{
    while (doc->strings_len > begin) {
        char ch = doc->strings[doc->strings_len - 1];
        if (ch != ' ' && ch != '\n' && ch != '\t') break;
        doc->strings_len--;
    }
}

static Block *push_block(Builder *bd, BlockKind kind, TSNode n, Ctx *ctx)
{
    Document *doc = bd->doc;
    GROW(doc->blocks, doc->block_count, doc->block_cap, 256);
    Block *b = &doc->blocks[doc->block_count++];
    SDL_zerop(b);
    b->kind = kind;
    b->list_depth = ctx->list_depth;
    b->quote_depth = ctx->quote_depth;
    b->details = bd->details;
    b->center = bd->center_from != 0;
    b->src_start = ts_node_start_byte(n);
    b->src_end = ts_node_end_byte(n);
    b->src_line = ts_node_start_point(n).row + 1;
    if (ctx->marker) {
        b->marker = str_add(doc, ctx->marker, ctx->marker_len, &b->marker_len);
        b->task = ctx->task;
        ctx->marker = NULL;
        ctx->task = TASK_NONE;
    }
    return b;
}

static void add_pending(Builder *bd, int block, uint32_t cell, uint32_t raw, uint32_t raw_len)
{
    GROW(bd->pending, bd->pending_count, bd->pending_cap, 256);
    Pending *p = &bd->pending[bd->pending_count++];
    p->block = block;
    p->cell = cell;
    p->raw = raw;
    p->raw_len = raw_len;
}

/* Block whose content is inline Markdown, parsed later. */
static void add_inline_block(Builder *bd, BlockKind kind, TSNode n, TSNode content, Ctx *ctx)
{
    Document *doc = bd->doc;
    push_block(bd, kind, n, ctx);
    uint32_t begin = str_begin(doc);
    if (!ts_node_is_null(content)) append_text(doc, content, false);
    trim_trailing(doc, begin);
    uint32_t len = str_end(doc, begin);
    int idx = doc->block_count - 1;
    doc->blocks[idx].text = begin;
    doc->blocks[idx].text_len = len;
    add_pending(bd, idx, 0, begin, len);
}

/* Block shown verbatim (code, HTML). */
static void add_raw_block(Builder *bd, BlockKind kind, TSNode n, TSNode content, Ctx *ctx)
{
    Document *doc = bd->doc;
    push_block(bd, kind, n, ctx);
    uint32_t begin = str_begin(doc);
    if (!ts_node_is_null(content)) append_text(doc, content, true);
    trim_trailing(doc, begin);
    uint32_t len = str_end(doc, begin);
    doc->blocks[doc->block_count - 1].text = begin;
    doc->blocks[doc->block_count - 1].text_len = len;
}

static bool starts_with_tag(const char *t, size_t n, const char *tag)
{
    const size_t k = SDL_strlen(tag);
    if (n < k + 2 || t[0] != '<' || SDL_strncasecmp(t + 1, tag, k) != 0) return false;
    const char c = t[k + 1];
    return c == '>' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/';
}

/* For text that starts with an HTML tag: the heading level of <h1>...<h6>
 * (else 0), and whether the first tag says align="center" (or is <center>). */
static void html_block_info(const char *t, size_t len, uint8_t *level, uint8_t *center)
{
    *level = 0;
    *center = 0;
    if (len > 3 && t[0] == '<' && (t[1] | 32) == 'h' && t[2] >= '1' && t[2] <= '6' &&
        starts_with_tag(t, len, (char[]){'h', t[2], 0})) {
        *level = (uint8_t)(t[2] - '0');
    }
    size_t gt = 0;
    while (gt < len && t[gt] != '>') gt++;
    for (size_t p = 0; p + 6 <= gt; ++p) {
        if (SDL_strncasecmp(t + p, "center", 6) == 0) { *center = 1; break; }
    }
}

static size_t count_tag(const char *t, size_t len, const char *tag)
{
    const size_t k = SDL_strlen(tag);
    size_t n = 0;
    for (size_t i = 0; i + k <= len; ++i) {
        if (t[i] == '<' && SDL_strncasecmp(t + i, tag, k) == 0) n++;
    }
    return n;
}

/* <div align="center"> on its own, Markdown blocks, then </div>: the
 * blocks in between are centred (GitHub READMEs do this for logos and
 * captions). Follows the open/close tags of div, p and center. */
static void track_center(Builder *bd, const char *t, size_t len)
{
    static const char *const tags[] = {"div", "p", "center"};
    for (size_t i = 0; i < len; ++i) {
        if (t[i] != '<') continue;
        const bool closing = i + 1 < len && t[i + 1] == '/';
        const char *name = t + i + (closing ? 2 : 1);
        const size_t left = len - (size_t)(name - t);
        for (size_t k = 0; k < SDL_arraysize(tags); ++k) {
            const size_t tl = SDL_strlen(tags[k]);
            if (left < tl + 1 || SDL_strncasecmp(name, tags[k], tl) != 0) continue;
            const char after = name[tl];
            if (after != '>' && after != ' ' && after != '\t' && after != '\n' && after != '\r' && after != '/') continue;
            if (closing) {
                if (bd->div_depth && bd->div_depth == bd->center_from) bd->center_from = 0;
                if (bd->div_depth) bd->div_depth--;
                break;
            }
            size_t gt = (size_t)(name - t);
            while (gt < len && t[gt] != '>') gt++;
            if (gt > 0 && t[gt - 1] == '/') break; /* <div/> */
            bool center = k == 2;
            for (size_t q = (size_t)(name - t); q + 6 <= gt && !center; ++q)
                center = SDL_strncasecmp(t + q, "center", 6) == 0;
            if (bd->div_depth < 255) bd->div_depth++;
            if (center && !bd->center_from) bd->center_from = bd->div_depth;
            break;
        }
    }
}

/* Blocks after a <details> (its summary is in the same block) up to the
 * matching </details> are indented under the summary. */
static void track_details(Builder *bd, const char *t, size_t len)
{
    int d = (int)bd->details + (int)count_tag(t, len, "<details") - (int)count_tag(t, len, "</details");
    bd->details = (uint8_t)SDL_clamp(d, 0, 8);
}

/* A paragraph that is really HTML (tree-sitter keeps <h2 ...>...</h2>, a
 * tag that is not alone on its line, in a paragraph): treated like an HTML
 * block. */
static void html_paragraph(Block *b, const char *t, size_t len)
{
    static const char *const tags[] = {"p", "div", "h1", "h2", "h3", "h4", "h5", "h6",
                                       "details", "summary", "center", "picture", "img", "a", "br"};
    if (len < 3 || t[0] != '<' || b->kind != BLOCK_PARAGRAPH || b->marker_len) return;
    bool any = false;
    for (size_t i = 0; i < SDL_arraysize(tags) && !any; ++i) any = starts_with_tag(t, len, tags[i]);
    if (!any) return;
    uint8_t level, center;
    html_block_info(t, len, &level, &center);
    b->html = 1;
    b->center |= center;
    if (level) {
        b->kind = BLOCK_HEADING;
        b->level = level;
    }
}

/* An HTML block. GitHub READMEs use simple HTML (<p align="center"><img>,
 * <details><summary>, <br>, <kbd>, <h1>): such a block becomes a paragraph
 * (a heading for <h1>...<h6>) whose tags are read by the inline pass
 * (html_tag). Comments, <script> and <style> are hidden; <pre>, <table>
 * and <svg>, which mdv cannot draw, stay shown as source. Blocks that come
 * out empty (<details>, </details> alone) are dropped after the inline
 * pass. */
static void add_html_block(Builder *bd, TSNode n, Ctx *ctx)
{
    Document *doc = bd->doc;
    const size_t mark = doc->strings_len;
    const uint32_t begin = str_begin(doc);
    append_text(doc, n, false);
    trim_trailing(doc, begin);
    str_append(doc, "", 1); /* NUL-terminated for SDL_strstr; taken back below */
    doc->strings_len--;
    const char *t = doc->strings + begin;
    size_t len = doc->strings_len - begin;
    size_t lead = 0;
    while (lead < len && (t[lead] == ' ' || t[lead] == '\t' || t[lead] == '\n')) lead++;
    t += lead;
    len -= lead;
    /* Only comments: nothing to show. */
    bool comments = len > 0;
    for (size_t k = 0; k < len && comments;) {
        if (t[k] == ' ' || t[k] == '\t' || t[k] == '\n') { k++; continue; }
        const char *end = len - k >= 4 && SDL_memcmp(t + k, "<!--", 4) == 0 ? SDL_strstr(t + k + 4, "-->") : NULL;
        if (!end) comments = false;
        else k = (size_t)(end - t) + 3;
    }
    if (comments || len == 0 || starts_with_tag(t, len, "script") || starts_with_tag(t, len, "style")) {
        doc->strings_len = mark;
        return;
    }
    if (starts_with_tag(t, len, "pre") || starts_with_tag(t, len, "table") || starts_with_tag(t, len, "svg")) {
        doc->strings_len = mark;
        add_raw_block(bd, BLOCK_HTML, n, n, ctx);
        return;
    }
    uint8_t level, center;
    html_block_info(t, len, &level, &center);
    const uint32_t len32 = str_end(doc, begin);
    Block *b = push_block(bd, level ? BLOCK_HEADING : BLOCK_PARAGRAPH, n, ctx);
    b->level = level;
    b->html = 1;
    b->center |= center;
    track_details(bd, doc->strings + begin, len32);
    track_center(bd, doc->strings + begin, len32);
    b->text = begin;
    b->text_len = len32;
    add_pending(bd, doc->block_count - 1, 0, begin, len32);
}

/* Lower-cased label with collapsed whitespace, for reference links. */
static uint32_t normalise_label(Document *doc, const char *s, size_t n, uint32_t *len)
{
    uint32_t off = str_begin(doc);
    bool space = false;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (c == '[' || c == ']') continue;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { space = true; continue; }
        if (space && doc->strings_len > off) str_append(doc, " ", 1);
        space = false;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        str_append(doc, &c, 1);
    }
    *len = str_end(doc, off);
    return off;
}

static void add_link_def(Builder *bd, TSNode n)
{
    Document *doc = bd->doc;
    TSNode label = child_of_type(n, "link_label");
    TSNode dest = child_of_type(n, "link_destination");
    if (ts_node_is_null(label) || ts_node_is_null(dest)) return;
    GROW(bd->defs, bd->def_count, bd->def_cap, 32);
    LinkDef *d = &bd->defs[bd->def_count++];
    uint32_t ls = ts_node_start_byte(label), le = ts_node_end_byte(label);
    d->label = normalise_label(doc, doc->source + ls, le - ls, &d->label_len);
    uint32_t us = ts_node_start_byte(dest), ue = ts_node_end_byte(dest);
    if (ue > us && doc->source[us] == '<') { us++; if (ue > us && doc->source[ue - 1] == '>') ue--; }
    d->url = str_add(doc, doc->source + us, ue - us, &d->url_len);
}

/* --------------------------------------------------------------- walk -- */

static void walk(Builder *bd, TSNode n, Ctx *ctx);

static void walk_children(Builder *bd, TSNode n, Ctx *ctx)
{
    uint32_t count = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < count; ++i) walk(bd, ts_node_named_child(n, i), ctx);
}

static void walk_list_item(Builder *bd, TSNode n, Ctx *parent)
{
    Document *doc = bd->doc;
    Ctx ctx = *parent;
    static const char bullet[] = "\xE2\x80\xA2"; /* U+2022 • */
    uint32_t count = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < count; ++i) {
        TSNode c = ts_node_named_child(n, i);
        const char *t = ts_node_type(c);
        if (SDL_strncmp(t, "list_marker_", 12) == 0) {
            if (is(c, "list_marker_dot") || is(c, "list_marker_parenthesis")) {
                uint32_t s = ts_node_start_byte(c), e = ts_node_end_byte(c);
                while (s < e && (doc->source[s] == ' ' || doc->source[s] == '\t')) s++;
                while (e > s && (doc->source[e - 1] == ' ' || doc->source[e - 1] == '\t')) e--;
                ctx.marker = doc->source + s;
                ctx.marker_len = e - s;
            } else {
                ctx.marker = bullet;
                ctx.marker_len = sizeof(bullet) - 1;
            }
        } else if (is(c, "task_list_marker_checked")) {
            ctx.task = TASK_CHECKED;
        } else if (is(c, "task_list_marker_unchecked")) {
            ctx.task = TASK_UNCHECKED;
        } else if (!is(c, "block_continuation")) {
            walk(bd, c, &ctx);
        }
    }
    if (ctx.marker) {
        TSNode none = {0};
        add_inline_block(bd, BLOCK_PARAGRAPH, n, none, &ctx);
    }
}

static void walk_table(Builder *bd, TSNode n, Ctx *ctx)
{
    Document *doc = bd->doc;
    push_block(bd, BLOCK_TABLE, n, ctx);
    int bi = doc->block_count - 1;
    doc->blocks[bi].cell_first = doc->cell_count;

    uint16_t row = 0, max_cols = 0;
    uint32_t count = ts_node_named_child_count(n);
    for (uint32_t i = 0; i < count; ++i) {
        TSNode r = ts_node_named_child(n, i);
        if (is(r, "pipe_table_delimiter_row")) {
            uint32_t aligns = 0, col = 0;
            uint32_t cc = ts_node_named_child_count(r);
            for (uint32_t k = 0; k < cc; ++k) {
                TSNode d = ts_node_named_child(r, k);
                if (!is(d, "pipe_table_delimiter_cell")) continue;
                bool left = !ts_node_is_null(child_of_type(d, "pipe_table_align_left"));
                bool right = !ts_node_is_null(child_of_type(d, "pipe_table_align_right"));
                uint32_t a = (left && right) ? ALIGN_CENTER : right ? ALIGN_RIGHT : ALIGN_LEFT;
                if (col < 16) aligns |= a << (2 * col);
                col++;
            }
            doc->blocks[bi].aligns = aligns;
            continue;
        }
        if (!is(r, "pipe_table_header") && !is(r, "pipe_table_row")) continue;
        uint16_t col = 0;
        uint32_t cc = ts_node_named_child_count(r);
        for (uint32_t k = 0; k < cc; ++k) {
            TSNode cell = ts_node_named_child(r, k);
            if (!is(cell, "pipe_table_cell")) continue;
            GROW(doc->cells, doc->cell_count, doc->cell_cap, 64);
            TableCell *tc = &doc->cells[doc->cell_count];
            SDL_zerop(tc);
            tc->row = row;
            tc->col = col++;
            uint32_t s = ts_node_start_byte(cell), e = ts_node_end_byte(cell);
            while (s < e && (doc->source[s] == ' ' || doc->source[s] == '\t')) s++;
            while (e > s && (doc->source[e - 1] == ' ' || doc->source[e - 1] == '\t')) e--;
            /* GFM: "\|" in a cell is a "|" that does not end the cell, even
             * inside a code span ("`a \| b`" shows "a | b"); the backslash
             * goes before the inline parse sees it. */
            tc->text = str_begin(doc);
            for (uint32_t p = s; p < e; ++p) {
                if (doc->source[p] == '\\' && p + 1 < e && doc->source[p + 1] == '|') continue;
                str_append(doc, doc->source + p, 1);
            }
            tc->text_len = str_end(doc, tc->text);
            add_pending(bd, bi, doc->cell_count + 1, tc->text, tc->text_len);
            doc->cell_count++;
        }
        if (col > max_cols) max_cols = col;
        row++;
    }
    doc->blocks[bi].rows = row;
    doc->blocks[bi].cols = max_cols;
    doc->blocks[bi].cell_count = doc->cell_count - doc->blocks[bi].cell_first;
}

/* ------------------------------------------------------ front matter -- */

/* YAML front matter (--- ... --- at the top of the file) is shown as a YAML
 * code block without the fences, highlighted like any fenced yaml block but
 * labelled "frontmatter" (an alias of yaml in highlight.c). */
static void walk_front_matter(Builder *bd, TSNode n, Ctx *ctx)
{
    Document *doc = bd->doc;
    uint32_t a = ts_node_start_byte(n), e = ts_node_end_byte(n);
    push_block(bd, BLOCK_CODE, n, ctx);
    Block *b = &doc->blocks[doc->block_count - 1];
    uint32_t begin = str_begin(doc);
    bool any = false;
    for (uint32_t p = a; p < e;) {
        uint32_t q = p;
        while (q < e && doc->source[q] != '\n') q++;
        uint32_t len = q - p;
        while (len && (doc->source[p + len - 1] == '\r' || doc->source[p + len - 1] == ' ')) len--;
        bool fence = len == 3 && (SDL_memcmp(doc->source + p, "---", 3) == 0 ||
                                  SDL_memcmp(doc->source + p, "...", 3) == 0);
        if (!fence) {
            if (any) str_append(doc, "\n", 1);
            str_append(doc, doc->source + p, len);
            any = true;
        }
        p = q + 1;
    }
    b = &doc->blocks[doc->block_count - 1];
    b->text = begin;
    b->text_len = str_end(doc, begin);
    b->lang = str_add(doc, "frontmatter", 11, &b->lang_len);
    b->autolink = 1;
}

/* GitHub alerts: "> [!NOTE]" (TIP, IMPORTANT, WARNING, CAUTION; any case)
 * alone on the first line of a top-level block quote. The marker line is
 * dropped from the first paragraph and every block of the quote is marked;
 * the view draws the coloured bar and the title. */
static void mark_alert(Builder *bd, int first)
{
    static const char *const names[] = {NULL, "note", "tip", "important", "warning", "caution"};
    Document *doc = bd->doc;
    if (first >= doc->block_count) return;
    Block *b = &doc->blocks[first];
    if (b->kind != BLOCK_PARAGRAPH || b->quote_depth != 1 || b->marker_len) return;
    const char *t = doc->strings + b->text;
    uint32_t n = b->text_len;
    if (n < 4 || t[0] != '[' || t[1] != '!') return;
    uint32_t close = 2;
    while (close < n && close < 16 && t[close] != ']') close++;
    if (close >= n || t[close] != ']') return;
    int kind = ALERT_NONE;
    for (int k = ALERT_NOTE; k < ALERT_COUNT; ++k) {
        size_t len = SDL_strlen(names[k]);
        if (close - 2 == len && SDL_strncasecmp(t + 2, names[k], len) == 0) kind = k;
    }
    if (kind == ALERT_NONE) return;
    uint32_t k = close + 1;
    while (k < n && (t[k] == ' ' || t[k] == '\t')) k++;
    if (k < n && t[k] != '\n') return; /* text after the marker: a plain quote */
    if (k < n) k++;
    b->text += k;
    b->text_len -= k;
    b->alert_title = 1;
    /* The title, drawn above the first paragraph: Octicons from the Nerd
     * Font, as on GitHub (info, light-bulb, report, alert, stop). */
    static const char *const titles[] = {NULL,
        "\xEF\x91\x89  Note", "\xEF\x90\x80  Tip", "\xEF\x94\x8A  Important",
        "\xEF\x90\xA1  Warning", "\xEF\x91\xAE  Caution"};
    b->lang = str_add(doc, titles[kind], SDL_strlen(titles[kind]), &b->lang_len);
    b = &doc->blocks[first];
    for (uint32_t i = bd->pending_count; i-- > 0;) {
        Pending *p = &bd->pending[i];
        if (p->block == first && !p->cell) {
            p->raw += k;
            p->raw_len -= k;
            break;
        }
    }
    for (int i = first; i < doc->block_count; ++i) doc->blocks[i].alert = (uint8_t)kind;
}

/* A paragraph that is only display math ($$ ... $$): centred. */
static bool display_math(const char *t, size_t n)
{
    if (n < 5 || t[0] != '$' || t[1] != '$' || t[n - 1] != '$' || t[n - 2] != '$') return false;
    for (size_t i = 2; i + 2 < n; ++i) if (t[i] == '$') return false;
    return true;
}

/* ```math (GitHub's other way to write display math). */
static bool fence_is_math(Document *doc, TSNode n)
{
    TSNode info = child_of_type(n, "info_string");
    if (ts_node_is_null(info)) return false;
    uint32_t a = ts_node_start_byte(info), e = ts_node_end_byte(info);
    while (a < e && doc->source[a] == ' ') a++;
    return e - a >= 4 && SDL_strncasecmp(doc->source + a, "math", 4) == 0 &&
           (e - a == 4 || doc->source[a + 4] == ' ' || doc->source[a + 4] == '\r' || doc->source[a + 4] == '\n');
}

/* The fence's content becomes a centred paragraph "$$ ... $$". */
static void add_math_block(Builder *bd, TSNode n, Ctx *ctx)
{
    Document *doc = bd->doc;
    push_block(bd, BLOCK_PARAGRAPH, n, ctx);
    const uint32_t begin = str_begin(doc);
    str_append(doc, "$$", 2);
    TSNode content = child_of_type(n, "code_fence_content");
    if (!ts_node_is_null(content)) append_text(doc, content, true);
    trim_trailing(doc, begin);
    str_append(doc, "$$", 2);
    const uint32_t len = str_end(doc, begin);
    Block *b = &doc->blocks[doc->block_count - 1];
    b->text = begin;
    b->text_len = len;
    b->center = 1;
    add_pending(bd, doc->block_count - 1, 0, begin, len);
}

static void walk(Builder *bd, TSNode n, Ctx *ctx)
{
    Document *doc = bd->doc;
    if (is(n, "document") || is(n, "section")) {
        walk_children(bd, n, ctx);
    } else if (is(n, "block_quote")) {
        Ctx inner = *ctx;
        inner.quote_depth++;
        const int first = doc->block_count;
        walk_children(bd, n, &inner);
        ctx->marker = inner.marker;
        ctx->task = inner.task;
        if (ctx->quote_depth == 0 && ctx->list_depth == 0) mark_alert(bd, first);
    } else if (is(n, "list")) {
        Ctx inner = *ctx;
        inner.list_depth++;
        inner.marker = NULL;
        uint32_t count = ts_node_named_child_count(n);
        for (uint32_t i = 0; i < count; ++i) {
            TSNode c = ts_node_named_child(n, i);
            if (is(c, "list_item")) walk_list_item(bd, c, &inner);
        }
    } else if (is(n, "atx_heading")) {
        uint8_t level = 1;
        uint32_t count = ts_node_named_child_count(n);
        for (uint32_t i = 0; i < count; ++i) {
            const char *ct = ts_node_type(ts_node_named_child(n, i));
            if (SDL_strncmp(ct, "atx_h", 5) == 0 && ct[5] >= '1' && ct[5] <= '6') {
                level = (uint8_t)(ct[5] - '0');
                break;
            }
        }
        add_inline_block(bd, BLOCK_HEADING, n, child_of_type(n, "inline"), ctx);
        doc->blocks[doc->block_count - 1].level = level;
    } else if (is(n, "setext_heading")) {
        uint8_t level = ts_node_is_null(child_of_type(n, "setext_h2_underline")) ? 1 : 2;
        TSNode para = child_of_type(n, "paragraph");
        TSNode content = ts_node_is_null(para) ? para : child_of_type(para, "inline");
        add_inline_block(bd, BLOCK_HEADING, n, content, ctx);
        doc->blocks[doc->block_count - 1].level = level;
    } else if (is(n, "paragraph")) {
        TSNode content = child_of_type(n, "inline");
        add_inline_block(bd, BLOCK_PARAGRAPH, n, ts_node_is_null(content) ? n : content, ctx);
        Block *b = &doc->blocks[doc->block_count - 1];
        html_paragraph(b, doc->strings + b->text, b->text_len);
        if (b->html) {
            track_details(bd, doc->strings + b->text, b->text_len);
            track_center(bd, doc->strings + b->text, b->text_len);
        }
        else if (display_math(doc->strings + b->text, b->text_len)) b->center = 1;
    } else if (is(n, "fenced_code_block") && fence_is_math(doc, n)) {
        add_math_block(bd, n, ctx);
    } else if (is(n, "fenced_code_block")) {
        add_raw_block(bd, BLOCK_CODE, n, child_of_type(n, "code_fence_content"), ctx);
        TSNode info = child_of_type(n, "info_string");
        if (!ts_node_is_null(info)) {
            TSNode lang = child_of_type(info, "language");
            TSNode src = ts_node_is_null(lang) ? info : lang;
            uint32_t off = str_begin(doc);
            append_text(doc, src, false);
            uint32_t len = str_end(doc, off);
            doc->blocks[doc->block_count - 1].lang = off;
            doc->blocks[doc->block_count - 1].lang_len = len;
        }
    } else if (is(n, "indented_code_block")) {
        add_raw_block(bd, BLOCK_CODE, n, n, ctx);
        /* The node starts at the line start; drop the first line's indent
         * (continuation lines already lost theirs). */
        Block *b = &doc->blocks[doc->block_count - 1];
        uint32_t k = 0;
        while (k < 4 && k < b->text_len && doc->strings[b->text + k] == ' ') k++;
        b->text += k;
        b->text_len -= k;
    } else if (is(n, "thematic_break")) {
        push_block(bd, BLOCK_RULE, n, ctx);
    } else if (is(n, "pipe_table")) {
        walk_table(bd, n, ctx);
    } else if (is(n, "html_block")) {
        add_html_block(bd, n, ctx);
    } else if (is(n, "link_reference_definition")) {
        add_link_def(bd, n);
    } else if (is(n, "minus_metadata")) {
        walk_front_matter(bd, n, ctx);
    } else if (is(n, "plus_metadata") || is(n, "block_continuation")) {
        /* not rendered */
    } else {
        walk_children(bd, n, ctx);
    }
}

/* ------------------------------------------------------------- inline -- */

/* Display text is built in a scratch buffer (urls of links are appended
 * to the document strings meanwhile) and copied out in one piece. */
typedef struct Inl {
    Builder *bd;
    int block;            /* the block being parsed (a cell's table) */
    TSParser *parser;     /* the inline parser, for re-parsing text that is not math after all */
    const char *raw;      /* copy of the raw inline text being parsed */
    char *buf;
    size_t len, cap;
    uint32_t span_first;
    /* Target of the link being emitted ([text](url) or <a href>), 0 len =
     * none: images inside it link there, bare URLs are not linked again. */
    uint32_t link, link_len;
    bool in_a;            /* the link is an inline HTML <a href> */
    uint16_t html_style;  /* ST_* from open inline HTML tags (<b>, <kbd>, <sub> ...) */
    uint8_t colors[16];   /* open <span> / <font> tags: 1 + index into Document.colors, 0 = no colour */
    uint8_t color_depth;
    bool want_break;      /* a block-level HTML tag ended a line: new line before more text */
    int depth;            /* emit_children nesting (see MAX_INLINE_DEPTH) */
} Inl;

/* "*****...x...*****" nests emphasis thousands deep; walking that by
 * recursion ran out of stack (a crash from a 40 KB line). Deeper than
 * this, a node's text is shown as it is written. */
#define MAX_INLINE_DEPTH 64

static void out_append(Inl *in, const char *s, size_t n)
{
    if (in->len + n > in->cap) {
        size_t cap = in->cap ? in->cap * 2 : 256;
        while (cap < in->len + n) cap *= 2;
        in->buf = SDL_realloc(in->buf, cap);
        in->cap = cap;
    }
    SDL_memcpy(in->buf + in->len, s, n);
    in->len += n;
}

static void push_span(Inl *in, uint32_t start, uint32_t len, uint16_t style, uint32_t url, uint32_t url_len)
{
    Document *doc = in->bd->doc;
    if (len == 0) return;
    style |= in->html_style;
    uint32_t href = 0, href_len = 0;
    if (in->link_len && (style & ST_IMAGE)) {
        style |= ST_LINK;
        href = in->link;
        href_len = in->link_len;
    } else if (in->link_len && !(style & ST_LINK)) { /* inside <a href> */
        style |= ST_LINK;
        url = in->link;
        url_len = in->link_len;
    }
    uint8_t color = 0;
    for (int k = SDL_min(in->color_depth, (uint8_t)SDL_arraysize(in->colors)); k-- > 0 && !color;) color = in->colors[k];
    if (color && !(style & (ST_LINK | ST_CODE))) style |= ST_COLOR;
    else color = 0;
    if (doc->span_count > in->span_first) {
        Span *last = &doc->spans[doc->span_count - 1];
        if (last->style == style && last->color == color && last->url == url && last->url_len == url_len &&
            last->start + last->len == start && !(style & (ST_IMAGE | ST_MATH))) {
            last->len += len;
            return;
        }
    }
    GROW(doc->spans, doc->span_count, doc->span_cap, 256);
    Span *s = &doc->spans[doc->span_count++];
    SDL_zerop(s);
    s->start = start;
    s->len = len;
    s->style = style;
    s->url = url;
    s->url_len = url_len;
    s->href = href;
    s->href_len = href_len;
    s->color = color;
}

/* A line break in the display text (hard break, <br>). */
static void emit_break(Inl *in, uint16_t style, uint32_t url, uint32_t url_len)
{
    while (in->len > 0 && in->buf[in->len - 1] == ' ') in->len--;
    /* Spans already pushed may cover the spaces just dropped: cut them
     * back, or they would reach into the text appended next (and split
     * its characters in the middle of a UTF-8 sequence). */
    Document *doc = in->bd->doc;
    for (uint32_t i = in->span_first; i < doc->span_count; ++i) {
        Span *sp = &doc->spans[i];
        if (sp->start >= in->len) sp->len = 0;
        else if (sp->start + sp->len > in->len) sp->len = (uint32_t)in->len - sp->start;
    }
    while (doc->span_count > in->span_first && doc->spans[doc->span_count - 1].len == 0) doc->span_count--;
    uint32_t start = (uint32_t)in->len;
    out_append(in, "\n", 1);
    push_span(in, start, 1, style, url, url_len);
}

/* Appends display text with the given style; soft line breaks -> space. */
static void emit(Inl *in, const char *s, size_t n, uint16_t style, uint32_t url, uint32_t url_len)
{
    if (in->want_break) {
        /* After </p>, <div>, </summary> ...: the whitespace around HTML
         * tags is dropped, the next text starts a new line. */
        size_t k = 0;
        while (k < n && (s[k] == ' ' || s[k] == '\n' || s[k] == '\t' || s[k] == '\r')) k++;
        if (k == n) return;
        s += k;
        n -= k;
        in->want_break = false;
        if (in->len > 0 && in->buf[in->len - 1] != '\n') emit_break(in, 0, 0, 0);
    }
    uint32_t start = (uint32_t)in->len;
    for (size_t i = 0; i < n; ++i) {
        char c = s[i];
        if (c == '\n') {
            /* drop trailing spaces before a soft break */
            while (in->len > start && in->buf[in->len - 1] == ' ') in->len--;
            c = ' ';
        }
        out_append(in, &c, 1);
    }
    uint32_t end = (uint32_t)in->len;
    if (end > start) push_span(in, start, end - start, style, url, url_len);
}

static void emit_utf8(Inl *in, uint32_t cp, uint16_t style, uint32_t url, uint32_t url_len)
{
    char buf[4];
    size_t n;
    if (cp < 0x80) { buf[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { buf[0] = (char)(0xC0 | (cp >> 6)); buf[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12)); buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18)); buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); buf[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
    }
    emit(in, buf, n, style, url, url_len);
}

/* HTML named character references: the HTML 4 set, the common HTML5 ones
 * (&check; &cross; &star; ...) and ASCII punctuation names. Sorted by
 * name (byte order) for the binary search; names are case-sensitive. */
static const struct { const char *name; uint32_t cp; } entities[] = {
    {"AElig", 0xC6}, {"Aacute", 0xC1}, {"Acirc", 0xC2}, {"Agrave", 0xC0}, {"Alpha", 0x391},
    {"Aring", 0xC5}, {"Atilde", 0xC3}, {"Auml", 0xC4}, {"Beta", 0x392}, {"Ccedil", 0xC7},
    {"Chi", 0x3A7}, {"Copf", 0x2102}, {"Dagger", 0x2021}, {"Delta", 0x394}, {"ETH", 0xD0},
    {"Eacute", 0xC9}, {"Ecirc", 0xCA}, {"Egrave", 0xC8}, {"Epsilon", 0x395}, {"Eta", 0x397},
    {"Euml", 0xCB}, {"Gamma", 0x393}, {"Hat", 0x5E}, {"Iacute", 0xCD}, {"Icirc", 0xCE},
    {"Igrave", 0xCC}, {"Iota", 0x399}, {"Iuml", 0xCF}, {"Kappa", 0x39A}, {"Lambda", 0x39B},
    {"Mu", 0x39C}, {"NewLine", 0xA}, {"Nopf", 0x2115}, {"Ntilde", 0xD1}, {"Nu", 0x39D},
    {"Oacute", 0xD3}, {"Ocirc", 0xD4}, {"Ograve", 0xD2}, {"Omega", 0x3A9}, {"Omicron", 0x39F},
    {"Oslash", 0xD8}, {"Otilde", 0xD5}, {"Ouml", 0xD6}, {"Phi", 0x3A6}, {"Pi", 0x3A0},
    {"Prime", 0x2033}, {"Psi", 0x3A8}, {"Qopf", 0x211A}, {"Rho", 0x3A1}, {"Ropf", 0x211D},
    {"Sigma", 0x3A3}, {"THORN", 0xDE}, {"Tau", 0x3A4}, {"Theta", 0x398}, {"Uacute", 0xDA},
    {"Ucirc", 0xDB}, {"Ugrave", 0xD9}, {"Upsilon", 0x3A5}, {"Uuml", 0xDC}, {"Xi", 0x39E},
    {"Yacute", 0xDD}, {"Zeta", 0x396}, {"Zopf", 0x2124}, {"aacute", 0xE1}, {"acirc", 0xE2},
    {"acute", 0xB4}, {"aelig", 0xE6}, {"agrave", 0xE0}, {"alpha", 0x3B1}, {"amp", 0x26},
    {"and", 0x2227}, {"ang", 0x2220}, {"angst", 0xC5}, {"apos", 0x27}, {"approx", 0x2248},
    {"aring", 0xE5}, {"ast", 0x2A}, {"asymp", 0x2248}, {"atilde", 0xE3}, {"auml", 0xE4},
    {"bdquo", 0x201E}, {"beta", 0x3B2}, {"bigstar", 0x2605}, {"blacksquare", 0x25AA},
    {"brvbar", 0xA6}, {"bsol", 0x5C}, {"bull", 0x2022}, {"cap", 0x2229}, {"ccedil", 0xE7},
    {"cedil", 0xB8}, {"cent", 0xA2}, {"centerdot", 0xB7}, {"check", 0x2713}, {"checkmark", 0x2713},
    {"chi", 0x3C7}, {"cir", 0x25CB}, {"circ", 0x2C6}, {"clubs", 0x2663}, {"colon", 0x3A},
    {"comma", 0x2C}, {"commat", 0x40}, {"compfn", 0x2218}, {"cong", 0x2245}, {"copy", 0xA9},
    {"crarr", 0x21B5}, {"cross", 0x2717}, {"cup", 0x222A}, {"curren", 0xA4}, {"dArr", 0x21D3},
    {"dagger", 0x2020}, {"darr", 0x2193}, {"dash", 0x2010}, {"deg", 0xB0}, {"delta", 0x3B4},
    {"diams", 0x2666}, {"div", 0xF7}, {"divide", 0xF7}, {"dollar", 0x24}, {"downarrow", 0x2193},
    {"eacute", 0xE9}, {"ecirc", 0xEA}, {"egrave", 0xE8}, {"empty", 0x2205}, {"emsp", 0x2003},
    {"emsp13", 0x2004}, {"emsp14", 0x2005}, {"ensp", 0x2002}, {"epsilon", 0x3B5}, {"equals", 0x3D},
    {"equiv", 0x2261}, {"eta", 0x3B7}, {"eth", 0xF0}, {"euml", 0xEB}, {"euro", 0x20AC},
    {"excl", 0x21}, {"exist", 0x2203}, {"female", 0x2640}, {"flat", 0x266D}, {"forall", 0x2200},
    {"frac12", 0xBD}, {"frac14", 0xBC}, {"frac34", 0xBE}, {"frasl", 0x2044}, {"frown", 0x2322},
    {"gamma", 0x3B3}, {"ge", 0x2265}, {"geq", 0x2265}, {"grave", 0x60}, {"gt", 0x3E},
    {"hArr", 0x21D4}, {"hairsp", 0x200A}, {"harr", 0x2194}, {"hearts", 0x2665}, {"hellip", 0x2026},
    {"horbar", 0x2015}, {"hyphen", 0x2010}, {"iacute", 0xED}, {"icirc", 0xEE}, {"iexcl", 0xA1},
    {"igrave", 0xEC}, {"infin", 0x221E}, {"int", 0x222B}, {"iota", 0x3B9},
    {"iquest", 0xBF}, {"isin", 0x2208}, {"iuml", 0xEF}, {"kappa", 0x3BA}, {"lArr", 0x21D0},
    {"lambda", 0x3BB}, {"lang", 0x27E8}, {"laquo", 0xAB}, {"larr", 0x2190}, {"lbrace", 0x7B},
    {"lbrack", 0x5B}, {"lceil", 0x2308}, {"lcub", 0x7B}, {"ldquo", 0x201C}, {"ldquor", 0x201E},
    {"le", 0x2264}, {"leftarrow", 0x2190}, {"leftrightarrow", 0x2194}, {"leq", 0x2264},
    {"lfloor", 0x230A}, {"lowast", 0x2217}, {"lowbar", 0x5F}, {"loz", 0x25CA}, {"lpar", 0x28},
    {"lrm", 0x200E}, {"lsaquo", 0x2039}, {"lsqb", 0x5B}, {"lsquo", 0x2018}, {"lsquor", 0x201A},
    {"lt", 0x3C}, {"macr", 0xAF}, {"male", 0x2642}, {"marker", 0x25AE}, {"mdash", 0x2014},
    {"micro", 0xB5}, {"mid", 0x2223}, {"middot", 0xB7}, {"minus", 0x2212}, {"mnplus", 0x2213},
    {"mu", 0x3BC}, {"nabla", 0x2207}, {"natural", 0x266E}, {"nbsp", 0xA0}, {"ndash", 0x2013},
    {"ne", 0x2260}, {"neq", 0x2260}, {"nexist", 0x2204}, {"ni", 0x220B}, {"nmid", 0x2224},
    {"not", 0xAC}, {"notin", 0x2209}, {"nsub", 0x2284}, {"ntilde", 0xF1}, {"nu", 0x3BD},
    {"num", 0x23}, {"numsp", 0x2007}, {"oacute", 0xF3}, {"ocirc", 0xF4}, {"ograve", 0xF2},
    {"ohm", 0x2126}, {"oline", 0x203E}, {"omega", 0x3C9}, {"omicron", 0x3BF}, {"oplus", 0x2295},
    {"or", 0x2228}, {"ordf", 0xAA}, {"ordm", 0xBA}, {"oslash", 0xF8}, {"otilde", 0xF5},
    {"otimes", 0x2297}, {"ouml", 0xF6}, {"para", 0xB6}, {"parallel", 0x2225}, {"part", 0x2202},
    {"percnt", 0x25}, {"period", 0x2E}, {"permil", 0x2030}, {"perp", 0x22A5}, {"phi", 0x3C6},
    {"phone", 0x260E}, {"pi", 0x3C0}, {"piv", 0x3D6}, {"plus", 0x2B}, {"plusmn", 0xB1},
    {"pm", 0xB1}, {"pound", 0xA3}, {"prime", 0x2032}, {"prod", 0x220F}, {"prop", 0x221D},
    {"psi", 0x3C8}, {"puncsp", 0x2008}, {"quest", 0x3F}, {"quot", 0x22}, {"rArr", 0x21D2},
    {"radic", 0x221A}, {"rang", 0x27E9}, {"raquo", 0xBB}, {"rarr", 0x2192}, {"rbrace", 0x7D},
    {"rbrack", 0x5D}, {"rceil", 0x2309}, {"rcub", 0x7D}, {"rdquo", 0x201D}, {"rdquor", 0x201D},
    {"rect", 0x25AD}, {"reg", 0xAE}, {"rfloor", 0x230B}, {"rho", 0x3C1}, {"rightarrow", 0x2192},
    {"rlm", 0x200F}, {"rpar", 0x29}, {"rsaquo", 0x203A}, {"rsqb", 0x5D}, {"rsquo", 0x2019},
    {"rsquor", 0x2019}, {"sbquo", 0x201A}, {"sdot", 0x22C5}, {"sect", 0xA7}, {"semi", 0x3B},
    {"setminus", 0x2216}, {"sharp", 0x266F}, {"shy", 0xAD}, {"sigma", 0x3C3}, {"sigmaf", 0x3C2},
    {"sim", 0x223C}, {"smile", 0x2323}, {"sol", 0x2F}, {"spades", 0x2660}, {"squ", 0x25A1},
    {"square", 0x25A1}, {"squf", 0x25AA}, {"star", 0x2606}, {"starf", 0x2605}, {"sub", 0x2282},
    {"sube", 0x2286}, {"sum", 0x2211}, {"sung", 0x266A}, {"sup", 0x2283}, {"sup1", 0xB9},
    {"sup2", 0xB2}, {"sup3", 0xB3}, {"supe", 0x2287}, {"szlig", 0xDF}, {"tab", 0x9}, {"tau", 0x3C4},
    {"there4", 0x2234}, {"theta", 0x3B8}, {"thetasym", 0x3D1}, {"thinsp", 0x2009}, {"thorn", 0xFE},
    {"tilde", 0x2DC}, {"times", 0xD7}, {"trade", 0x2122}, {"trie", 0x225C}, {"uArr", 0x21D1},
    {"uacute", 0xFA}, {"uarr", 0x2191}, {"ucirc", 0xFB}, {"ugrave", 0xF9}, {"uml", 0xA8},
    {"uparrow", 0x2191}, {"upsih", 0x3D2}, {"upsilon", 0x3C5}, {"uuml", 0xFC},
    {"varnothing", 0x2205}, {"verbar", 0x7C}, {"vert", 0x7C}, {"xi", 0x3BE}, {"yacute", 0xFD},
    {"yen", 0xA5}, {"yuml", 0xFF}, {"zeta", 0x3B6}, {"zwj", 0x200D}, {"zwnj", 0x200C},
};

/* Code point of the entity name[0, n), 0 if unknown. */
static uint32_t entity_lookup(const char *name, size_t n)
{
    size_t lo = 0, hi = SDL_arraysize(entities);
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        const char *e = entities[mid].name;
        int c = SDL_strncmp(e, name, n);
        if (c == 0 && e[n] != 0) c = 1;
        if (c == 0) return entities[mid].cp;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

static bool lookup_def(Builder *bd, const char *label, size_t n, uint32_t *url, uint32_t *url_len)
{
    Document *doc = bd->doc;
    size_t mark = doc->strings_len;
    uint32_t len;
    uint32_t off = normalise_label(doc, label, n, &len);
    bool found = false;
    for (uint32_t i = 0; i < bd->def_count; ++i) {
        LinkDef *d = &bd->defs[i];
        if (d->label_len == len && SDL_memcmp(doc->strings + d->label, doc->strings + off, len) == 0) {
            *url = d->url;
            *url_len = d->url_len;
            found = true;
            break;
        }
    }
    doc->strings_len = mark; /* discard the temporary */
    return found;
}

static void emit_node(Inl *in, TSNode n, uint16_t style, uint32_t url, uint32_t url_len);

/* The value of attribute `name` in the HTML tag t[s, e): true and its range
 * [*vs, *ve) when present. */
static bool html_attr(const char *t, uint32_t s, uint32_t e, const char *name, uint32_t *vs, uint32_t *ve)
{
    const size_t nl = SDL_strlen(name);
    for (uint32_t k = s + 2; k + nl < e; ++k) {
        if (!SDL_isspace((unsigned char)t[k - 1]) || SDL_strncasecmp(t + k, name, nl) != 0) continue;
        uint32_t q = k + (uint32_t)nl;
        while (q < e && SDL_isspace((unsigned char)t[q])) q++;
        if (q >= e || t[q] != '=') continue;
        q++;
        while (q < e && SDL_isspace((unsigned char)t[q])) q++;
        if (q < e && (t[q] == '"' || t[q] == '\'')) {
            char quote = t[q];
            *vs = ++q;
            while (q < e && t[q] != quote) q++;
        } else {
            *vs = q;
            while (q < e && !SDL_isspace((unsigned char)t[q]) && t[q] != '>' && t[q] != '/') q++;
        }
        *ve = q;
        return true;
    }
    return false;
}

/* The lower-case name of the HTML tag t[s, e) ("br", "kbd"), and whether it
 * is a closing tag. Empty for comments, <!DOCTYPE> and the like. */
static void html_tag_name(const char *t, uint32_t s, uint32_t e, char name[12], bool *closing)
{
    uint32_t k = s + 1;
    *closing = k < e && t[k] == '/';
    if (*closing) k++;
    size_t n = 0;
    while (k < e && n < 11 && (SDL_isalnum((unsigned char)t[k]))) {
        name[n++] = (char)SDL_tolower((unsigned char)t[k]);
        k++;
    }
    name[n] = 0;
}

static uint16_t html_number(const char *t, uint32_t s, uint32_t e, const char *attr)
{
    uint32_t vs, ve;
    if (!html_attr(t, s, e, attr, &vs, &ve) || ve <= vs) return 0;
    uint32_t v = 0;
    for (uint32_t k = vs; k < ve; ++k) {
        if (t[k] < '0' || t[k] > '9') return 0; /* "50%", "auto": not pixels */
        v = v * 10 + (uint32_t)(t[k] - '0');
        if (v > 8192) return 0;
    }
    return (uint16_t)v;
}

static void add_anchor(Document *doc, int block, const char *name, size_t n)
{
    GROW(doc->anchors, doc->anchor_count, doc->anchor_cap, 16);
    DocAnchor *a = &doc->anchors[doc->anchor_count++];
    a->name = str_add(doc, name, n, &a->name_len);
    a->block = block;
}

/* "red", "#f00", "#ff0000", "rgb(255, 0, 0)": RGBA, 0 if not understood. */
static uint32_t css_color(const char *v, size_t n)
{
    while (n && SDL_isspace((unsigned char)*v)) { v++; n--; }
    while (n && (SDL_isspace((unsigned char)v[n - 1]) || v[n - 1] == ';')) n--;
    if (n == 0) return 0;
    if (v[0] == '#') {
        uint32_t x = 0;
        for (size_t i = 1; i < n; ++i) {
            const char c = v[i];
            const int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
            if (d < 0) return 0;
            x = x * 16 + (uint32_t)d;
        }
        if (n == 4) return ((x >> 8 & 15) * 0x11u) << 24 | ((x >> 4 & 15) * 0x11u) << 16 | ((x & 15) * 0x11u) << 8 | 0xFF;
        if (n == 7) return x << 8 | 0xFF;
        return 0;
    }
    if (n > 4 && SDL_strncasecmp(v, "rgb", 3) == 0) {
        uint32_t c[3] = {0}, k = 0;
        size_t i = 3;
        while (i < n && v[i] != '(') i++;
        for (; i < n && k < 3; ++i) {
            if (!SDL_isdigit((unsigned char)v[i])) continue;
            uint32_t x = 0;
            while (i < n && SDL_isdigit((unsigned char)v[i])) x = x * 10 + (uint32_t)(v[i++] - '0');
            c[k++] = SDL_min(x, 255u);
        }
        return k == 3 ? c[0] << 24 | c[1] << 16 | c[2] << 8 | 0xFF : 0;
    }
    static const struct { const char *name; uint32_t rgb; } named[] = {
        {"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000}, {"green", 0x008000}, {"blue", 0x0000FF},
        {"yellow", 0xFFFF00}, {"orange", 0xFFA500}, {"purple", 0x800080}, {"gray", 0x808080}, {"grey", 0x808080},
        {"silver", 0xC0C0C0}, {"maroon", 0x800000}, {"olive", 0x808000}, {"lime", 0x00FF00}, {"aqua", 0x00FFFF},
        {"cyan", 0x00FFFF}, {"teal", 0x008080}, {"navy", 0x000080}, {"fuchsia", 0xFF00FF}, {"magenta", 0xFF00FF},
        {"pink", 0xFFC0CB}, {"brown", 0xA52A2A}, {"gold", 0xFFD700}, {"darkred", 0x8B0000}, {"darkgreen", 0x006400},
        {"darkblue", 0x00008B}, {"darkorange", 0xFF8C00}, {"crimson", 0xDC143C}, {"orangered", 0xFF4500},
        {"tomato", 0xFF6347}, {"limegreen", 0x32CD32}, {"forestgreen", 0x228B22}, {"seagreen", 0x2E8B57},
        {"royalblue", 0x4169E1}, {"steelblue", 0x4682B4}, {"dodgerblue", 0x1E90FF}, {"violet", 0xEE82EE},
        {"indigo", 0x4B0082}, {"darkgray", 0xA9A9A9}, {"darkgrey", 0xA9A9A9}, {"lightgray", 0xD3D3D3},
        {"lightgrey", 0xD3D3D3}, {"goldenrod", 0xDAA520}, {"chocolate", 0xD2691E}, {"salmon", 0xFA8072},
    };
    for (size_t i = 0; i < SDL_arraysize(named); ++i) {
        if (SDL_strlen(named[i].name) == n && SDL_strncasecmp(v, named[i].name, n) == 0) return named[i].rgb << 8 | 0xFF;
    }
    return 0;
}

/* The text colour of <span style="color: x"> or <font color="x">: 1 + an
 * index into doc->colors, 0 for none. */
static uint8_t html_color(Document *doc, const char *t, uint32_t s, uint32_t e, bool font)
{
    uint32_t vs = 0, ve = 0, rgba = 0;
    if (font) {
        if (html_attr(t, s, e, "color", &vs, &ve)) rgba = css_color(t + vs, ve - vs);
    } else if (html_attr(t, s, e, "style", &vs, &ve)) {
        /* "font-size: 90%; color: red" (not background-color) */
        for (uint32_t k = vs; k + 5 <= ve; ++k) {
            if (SDL_strncasecmp(t + k, "color", 5) != 0) continue;
            if (k > vs && (t[k - 1] == '-' || SDL_isalnum((unsigned char)t[k - 1]))) continue;
            uint32_t q = k + 5;
            while (q < ve && SDL_isspace((unsigned char)t[q])) q++;
            if (q >= ve || t[q] != ':') continue;
            uint32_t end = ++q;
            while (end < ve && t[end] != ';') end++;
            rgba = css_color(t + q, end - q);
            break;
        }
    }
    if (!rgba) return 0;
    for (uint32_t i = 0; i < doc->color_count; ++i) if (doc->colors[i] == rgba) return (uint8_t)(i + 1);
    if (doc->color_count >= SDL_arraysize(doc->colors)) return 0;
    doc->colors[doc->color_count++] = rgba;
    return (uint8_t)doc->color_count;
}

/* Inline HTML <a href="..."> ... </a>: the text between is a link. */
static void html_anchor(Inl *in, uint32_t s, uint32_t e, bool closing)
{
    if (closing) {
        if (in->in_a) {
            in->in_a = false;
            in->link = in->link_len = 0;
        }
        return;
    }
    uint32_t vs, ve;
    if (in->link_len || !html_attr(in->raw, s, e, "href", &vs, &ve) || ve <= vs) return;
    in->link = str_add(in->bd->doc, in->raw + vs, ve - vs, &in->link_len);
    in->in_a = true;
}

/* Simple inline HTML. The tags themselves are never shown: <a href>, <br>,
 * <img src alt width height>, text styles (<b> <strong> <i> <em> <s> <del>
 * <code> <kbd> <sub> <sup>), <summary> (bold, after a ▼), and block tags
 * (<p> <div> <details> <li> <hN> ...) that start a new line. Anything else,
 * comments included, is hidden. */
static void html_tag(Inl *in, uint32_t s, uint32_t e, uint16_t style, uint32_t url, uint32_t url_len)
{
    const char *t = in->raw;
    if (e - s < 3 || t[s + 1] == '!' || t[s + 1] == '?') return;
    char name[12];
    bool closing;
    html_tag_name(t, s, e, name, &closing);
    static const struct { const char *name; uint16_t style; } styles[] = {
        {"b", ST_BOLD}, {"strong", ST_BOLD}, {"i", ST_ITALIC}, {"em", ST_ITALIC},
        {"s", ST_STRIKE}, {"del", ST_STRIKE}, {"strike", ST_STRIKE}, {"code", ST_CODE},
        {"tt", ST_CODE}, {"kbd", ST_KBD}, {"sub", ST_SUB}, {"sup", ST_SUP},
        {"h1", ST_BOLD}, {"h2", ST_BOLD}, {"h3", ST_BOLD}, {"h4", ST_BOLD}, {"h5", ST_BOLD}, {"h6", ST_BOLD},
    };
    static const char *const blocks[] = {
        "p", "div", "details", "summary", "li", "ul", "ol", "dl", "dt", "dd", "tr", "table",
        "blockquote", "center", "section", "article", "header", "footer", "figure", "figcaption",
        "h1", "h2", "h3", "h4", "h5", "h6", "hr", "picture",
    };
    if (!closing) { /* jump targets: <a name="x">, id="x" on any tag */
        uint32_t vs = 0, ve = 0;
        if ((SDL_strcmp(name, "a") == 0 && html_attr(t, s, e, "name", &vs, &ve) && ve > vs) ||
            (html_attr(t, s, e, "id", &vs, &ve) && ve > vs)) {
            add_anchor(in->bd->doc, in->block, t + vs, ve - vs);
        }
    }
    if (SDL_strcmp(name, "a") == 0) {
        html_anchor(in, s, e, closing);
        return;
    }
    if (SDL_strcmp(name, "span") == 0 || SDL_strcmp(name, "font") == 0) {
        if (closing) {
            if (in->color_depth) in->color_depth--;
        } else if (t[e - 2] != '/') {
            const uint8_t c = html_color(in->bd->doc, t, s, e, name[0] == 'f');
            if (in->color_depth < SDL_arraysize(in->colors)) in->colors[in->color_depth] = c;
            if (in->color_depth < 255) in->color_depth++;
        }
        return;
    }
    if (SDL_strcmp(name, "br") == 0) {
        in->want_break = false;
        emit_break(in, style, url, url_len);
        return;
    }
    if (SDL_strcmp(name, "img") == 0 && !closing) {
        uint32_t vs, ve, as = 0, ae = 0;
        if (!html_attr(t, s, e, "src", &vs, &ve) || ve <= vs) return;
        Document *doc = in->bd->doc;
        uint32_t ul;
        uint32_t u = str_add(doc, t + vs, ve - vs, &ul);
        html_attr(t, s, e, "alt", &as, &ae);
        const uint32_t before = doc->span_count;
        if (ae > as) emit(in, t + as, ae - as, (uint16_t)(style | ST_IMAGE), u, ul);
        else emit(in, " ", 1, (uint16_t)(style | ST_IMAGE), u, ul);
        if (doc->span_count > before) {
            Span *sp = &doc->spans[doc->span_count - 1];
            sp->img_w = html_number(t, s, e, "width");
            sp->img_h = html_number(t, s, e, "height");
        }
        return;
    }
    for (size_t i = 0; i < SDL_arraysize(blocks); ++i) {
        if (SDL_strcmp(name, blocks[i]) == 0) {
            in->want_break = true;
            break;
        }
    }
    if (SDL_strcmp(name, "summary") == 0 && !closing) {
        emit(in, "\xE2\x96\xBC ", 4, style, url, url_len); /* ▼: shown open */
    }
    uint16_t bit = SDL_strcmp(name, "summary") == 0 ? ST_BOLD : 0;
    for (size_t i = 0; i < SDL_arraysize(styles) && !bit; ++i) {
        if (SDL_strcmp(name, styles[i].name) == 0) bit = styles[i].style;
    }
    if (closing) in->html_style &= (uint16_t)~bit;
    else if (t[e - 2] != '/') in->html_style |= bit;
}

static void emit_children(Inl *in, TSNode n, uint16_t style, uint32_t url, uint32_t url_len)
{
    uint32_t pos = ts_node_start_byte(n), end = ts_node_end_byte(n);
    if (in->depth >= MAX_INLINE_DEPTH) {
        if (end > pos) emit(in, in->raw + pos, end - pos, style, url, url_len);
        return;
    }
    in->depth++;
    uint32_t count = ts_node_child_count(n);
    for (uint32_t i = 0; i < count; ++i) {
        TSNode c = ts_node_child(n, i);
        uint32_t cs = ts_node_start_byte(c);
        if (cs > pos) emit(in, in->raw + pos, cs - pos, style, url, url_len);
        emit_node(in, c, style, url, url_len);
        pos = ts_node_end_byte(c);
    }
    if (end > pos) emit(in, in->raw + pos, end - pos, style, url, url_len);
    in->depth--;
}

static void node_range(TSNode n, uint32_t *s, uint32_t *e)
{
    *s = ts_node_start_byte(n);
    *e = ts_node_end_byte(n);
}

/* in->raw[s, e) parsed again on its own and emitted. */
static void emit_reparsed(Inl *in, uint32_t s, uint32_t e, uint16_t style, uint32_t url, uint32_t url_len)
{
    if (e <= s) return;
    TSTree *tree = in->parser ? parse_inline_bounded(in->bd, in->parser, in->raw + s, e - s) : NULL;
    if (!tree) {
        emit(in, in->raw + s, e - s, style, url, url_len);
        return;
    }
    const char *saved = in->raw;
    in->raw = saved + s;
    emit_children(in, ts_tree_root_node(tree), style, url, url_len);
    in->raw = saved;
    ts_tree_delete(tree);
}

/* $x$, $$x$$: the formula's source, delimiters included, as one ST_MATH
 * span; the view typesets it (texmath.c), copying it gives the LaTeX back.
 * A $...$ that GitHub would not take as math ("$env:PATH and $x",
 * "costs $5 and $10") is text: its first "$" is literal and the rest is
 * parsed again, so a later "$" can still start math. */
static void emit_math(Inl *in, TSNode n, uint16_t style, uint32_t url, uint32_t url_len)
{
    uint32_t s, e;
    node_range(n, &s, &e);
    uint32_t d = 0;
    while (s + d < e && in->raw[s + d] == '$') d++;
    const bool display = d >= 2;
    if (d == 0 || e - s <= 2 * d || (!display && !math_inline_ok(in->raw + s, e - s, d, in->raw[e]))) {
        emit(in, in->raw + s, d ? d : 1, style, url, url_len);
        emit_reparsed(in, s + (d ? d : 1), e, style, url, url_len);
        return;
    }
    if (in->want_break) {
        in->want_break = false;
        if (in->len > 0 && in->buf[in->len - 1] != '\n') emit_break(in, 0, 0, 0);
    }
    /* Copied as is: line breaks end % comments. */
    const uint32_t start = (uint32_t)in->len;
    out_append(in, in->raw + s, e - s);
    push_span(in, start, e - s, (uint16_t)(style | ST_MATH), url, url_len);
}

static void emit_node(Inl *in, TSNode n, uint16_t style, uint32_t url, uint32_t url_len)
{
    Document *doc = in->bd->doc;
    const char *t = ts_node_type(n);
    uint32_t s, e;
    node_range(n, &s, &e);

    if (!ts_node_is_named(n)) {
        emit(in, in->raw + s, e - s, style, url, url_len);
    } else if (is(n, "html_tag")) {
        html_tag(in, s, e, style, url, url_len); /* markup itself is hidden */
    } else if (is(n, "emphasis_delimiter") || is(n, "code_span_delimiter") ||
               is(n, "latex_span_delimiter")) {
        /* markup: hidden */
    } else if (is(n, "emphasis")) {
        emit_children(in, n, style | ST_ITALIC, url, url_len);
    } else if (is(n, "strong_emphasis")) {
        emit_children(in, n, style | ST_BOLD, url, url_len);
    } else if (is(n, "strikethrough")) {
        emit_children(in, n, style | ST_STRIKE, url, url_len);
    } else if (is(n, "code_span")) {
        uint32_t count = ts_node_child_count(n);
        if (count >= 2) {
            s = ts_node_end_byte(ts_node_child(n, 0));
            e = ts_node_start_byte(ts_node_child(n, count - 1));
        }
        /* One leading and trailing space is stripped when both exist. */
        if (e - s >= 2 && in->raw[s] == ' ' && in->raw[e - 1] == ' ') { s++; e--; }
        emit(in, in->raw + s, e > s ? e - s : 0, style | ST_CODE, url, url_len);
    } else if (is(n, "inline_link") || is(n, "full_reference_link") ||
               is(n, "collapsed_reference_link") || is(n, "shortcut_link")) {
        TSNode text = child_of_type(n, "link_text");
        uint32_t u = 0, ul = 0;
        bool ok = true;
        if (is(n, "inline_link")) {
            TSNode dest = child_of_type(n, "link_destination");
            if (!ts_node_is_null(dest)) {
                uint32_t ds, de;
                node_range(dest, &ds, &de);
                if (de > ds && in->raw[ds] == '<') { ds++; if (de > ds && in->raw[de - 1] == '>') de--; }
                u = str_add(doc, in->raw + ds, de - ds, &ul);
            }
        } else {
            TSNode label = is(n, "full_reference_link") ? child_of_type(n, "link_label") : text;
            uint32_t ls = 0, le = 0;
            if (!ts_node_is_null(label)) node_range(label, &ls, &le);
            ok = lookup_def(in->bd, in->raw + ls, le - ls, &u, &ul);
        }
        if (!ok) { /* unresolved reference: literal text */
            emit_children(in, n, style, url, url_len);
            return;
        }
        const uint32_t outer = in->link, outer_len = in->link_len;
        const bool outer_a = in->in_a;
        in->link = u;
        in->link_len = ul;
        in->in_a = false;
        if (!ts_node_is_null(text)) emit_children(in, text, style | ST_LINK, u, ul);
        in->link = outer;
        in->link_len = outer_len;
        in->in_a = outer_a;
    } else if (is(n, "image")) {
        TSNode desc = child_of_type(n, "image_description");
        TSNode dest = child_of_type(n, "link_destination");
        uint32_t u = 0, ul = 0;
        if (!ts_node_is_null(dest)) {
            uint32_t ds, de;
            node_range(dest, &ds, &de);
            if (de > ds && in->raw[ds] == '<') { ds++; if (de > ds && in->raw[de - 1] == '>') de--; }
            u = str_add(doc, in->raw + ds, de - ds, &ul);
        }
        uint32_t as = 0, ae = 0;
        if (!ts_node_is_null(desc)) {
            node_range(desc, &as, &ae);
            if (ae > as && in->raw[as] == '[') as++;
            if (ae > as && in->raw[ae - 1] == ']') ae--;
        }
        /* Always at least one character so the image has a span. */
        if (ae > as) emit(in, in->raw + as, ae - as, (uint16_t)(style | ST_IMAGE), u, ul);
        else emit(in, " ", 1, (uint16_t)(style | ST_IMAGE), u, ul);
    } else if (is(n, "uri_autolink") || is(n, "email_autolink")) {
        if (e - s >= 2) { s++; e--; } /* strip < > */
        uint32_t ul;
        uint32_t u;
        if (is(n, "email_autolink")) {
            uint32_t off = str_begin(doc);
            str_append(doc, "mailto:", 7);
            str_append(doc, in->raw + s, e - s);
            ul = str_end(doc, off);
            u = off;
        } else {
            u = str_add(doc, in->raw + s, e - s, &ul);
        }
        emit(in, in->raw + s, e - s, style | ST_LINK, u, ul);
    } else if (is(n, "backslash_escape")) {
        if (e - s >= 2) emit(in, in->raw + s + 1, e - s - 1, style, url, url_len);
    } else if (is(n, "hard_line_break")) {
        emit_break(in, style, url, url_len);
    } else if (is(n, "entity_reference")) {
        const char *name = in->raw + s + 1;
        size_t nl = e - s >= 2 ? e - s - 2 : 0;
        const uint32_t cp = entity_lookup(name, nl);
        if (cp) emit_utf8(in, cp, style, url, url_len);
        else emit(in, in->raw + s, e - s, style, url, url_len); /* unknown: shown as written */
    } else if (is(n, "numeric_character_reference")) {
        const char *p = in->raw + s + 2; /* after &# */
        uint32_t cp = 0;
        bool hex = *p == 'x' || *p == 'X';
        if (hex) p++;
        for (; p < in->raw + e && *p != ';'; ++p) {
            char c = *p;
            if (hex) cp = cp * 16 + (uint32_t)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
            else cp = cp * 10 + (uint32_t)(c - '0');
        }
        emit_utf8(in, cp && cp < 0x110000 ? cp : 0xFFFD, style, url, url_len);
    } else if (is(n, "latex_block")) {
        emit_math(in, n, style, url, url_len);
    } else if (ts_node_child_count(n) > 0) {
        (void)t;
        emit_children(in, n, style, url, url_len);
    } else {
        emit(in, in->raw + s, e - s, style, url, url_len);
    }
}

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
static void link_bare_urls(Document *doc, uint32_t text, uint32_t n, uint32_t span_first)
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

/* Parses one inline text; produces display text + spans. */
static void process_inline(Builder *bd, TSParser *parser, int block, uint32_t raw, uint32_t raw_len,
                           uint32_t *text, uint32_t *text_len, uint32_t *span_first, uint32_t *span_count)
{
    Document *doc = bd->doc;
    /* Copy: strings may be reallocated while emitting. */
    char *copy = SDL_malloc(raw_len + 1);
    SDL_memcpy(copy, doc->strings + raw, raw_len);
    copy[raw_len] = 0;

    Inl in = {.bd = bd, .block = block, .raw = copy, .span_first = doc->span_count, .parser = parser};
    TSTree *tree = parse_inline_bounded(bd, parser, copy, raw_len);
    if (tree) {
        emit_children(&in, ts_tree_root_node(tree), 0, 0, 0);
        ts_tree_delete(tree);
    } else {
        emit(&in, copy, raw_len, 0, 0, 0);
    }
    SDL_free(copy);

    /* Trim surrounding whitespace, shifting spans for the leading part. */
    size_t lead = 0;
    while (lead < in.len && (in.buf[lead] == ' ' || in.buf[lead] == '\n')) lead++;
    while (in.len > lead && (in.buf[in.len - 1] == ' ' || in.buf[in.len - 1] == '\n')) in.len--;
    uint32_t len = (uint32_t)(in.len - lead);
    *text = str_add(doc, in.buf ? in.buf + lead : "", len, text_len);
    SDL_free(in.buf);
    *span_first = in.span_first;
    *span_count = doc->span_count - in.span_first;
    for (uint32_t i = in.span_first; i < doc->span_count; ++i) {
        Span *sp = &doc->spans[i];
        uint32_t s0 = sp->start, e0 = sp->start + sp->len;
        s0 = s0 > lead ? s0 - (uint32_t)lead : 0;
        e0 = e0 > lead ? e0 - (uint32_t)lead : 0;
        if (e0 > len) e0 = len;
        if (s0 > e0) s0 = e0;
        sp->start = s0;
        sp->len = e0 - s0;
    }
    link_bare_urls(doc, *text, len, in.span_first);
    *span_count = doc->span_count - in.span_first;
}

/* -------------------------------------------------------------- public -- */

static Document *fail(Document *doc, const char *what)
{
    SDL_asprintf(&doc->error, "%s: %s", what, SDL_GetError());
    return doc;
}

/* ------------------------------------------------- code highlighting -- */

/* Syntax highlighting of fenced code (spans with colour classes). Most of
 * the time goes into compiling each language's highlight query once (35 ms
 * for C#), so the languages run in parallel: one thread per language, each
 * with its own span list, merged in block order at the end. doc->strings is
 * not modified meanwhile, so the threads can read it. */
typedef struct HlJob {
    Document *doc;
    const int16_t *owner; /* per block: index of the job that highlights it */
    int16_t self;
    Span *spans;
    uint32_t count, cap;
} HlJob;

static void highlight_job(HlJob *j)
{
    Document *doc = j->doc;
    for (int i = 0; i < doc->block_count; ++i) {
        Block *b = &doc->blocks[i];
        if (j->owner[i] != j->self) continue;
        /* Offsets into this job's span list until the merge. */
        b->span_first = j->count;
        highlight_code(document_str(doc, b->lang), b->lang_len,
                       document_str(doc, b->text), b->text_len,
                       &j->spans, &j->count, &j->cap);
        b->span_count = j->count - b->span_first;
        TIMING_MARK("highlight %.*s block (%u bytes)", (int)b->lang_len, document_str(doc, b->lang),
                    b->text_len);
    }
}

typedef struct HlPool {
    HlJob *jobs;
    int count;
    SDL_AtomicInt next;
} HlPool;

static void run_highlight_jobs(HlPool *pool)
{
    for (;;) {
        int k = SDL_AddAtomicInt(&pool->next, 1);
        if (k >= pool->count) break;
        highlight_job(&pool->jobs[k]);
    }
}

static int SDLCALL highlight_worker(void *arg)
{
    TIMING_THREAD("hl");
    run_highlight_jobs(arg);
    return 0;
}

static void highlight_blocks(Document *doc)
{
    /* One job per language the document's code blocks use, however many;
     * aliases ("cs", "csharp") share one, so its query compiles once.
     * Blocks in languages without highlighting ("math", "mermaid") get none. */
    const int nlang = highlight_lang_count();
    int16_t *job_of = SDL_malloc(sizeof(int16_t) * (size_t)nlang);
    int16_t *owner = SDL_malloc(sizeof(int16_t) * (size_t)(doc->block_count ? doc->block_count : 1));
    HlJob *jobs = SDL_calloc((size_t)nlang, sizeof(HlJob));
    SDL_Thread **threads = SDL_calloc((size_t)nlang, sizeof(SDL_Thread *));
    if (!job_of || !owner || !jobs || !threads) {
        SDL_free(job_of);
        SDL_free(owner);
        SDL_free(jobs);
        SDL_free(threads);
        return;
    }
    for (int k = 0; k < nlang; ++k) job_of[k] = -1;
    int njobs = 0;
    for (int i = 0; i < doc->block_count; ++i) {
        Block *b = &doc->blocks[i];
        owner[i] = -1;
        if (b->kind != BLOCK_CODE || !b->lang_len) continue;
        const int id = highlight_lang_id(document_str(doc, b->lang), b->lang_len);
        if (id < 0) continue;
        if (job_of[id] < 0) {
            jobs[njobs] = (HlJob){doc, owner, (int16_t)njobs, NULL, 0, 0};
            job_of[id] = (int16_t)njobs++;
        }
        owner[i] = job_of[id];
    }
    SDL_free(job_of);
    if (njobs == 0) {
        SDL_free(owner);
        SDL_free(jobs);
        SDL_free(threads);
        return;
    }

    /* A few workers take languages from the list until it is empty; the
     * loader is one of them. Not one thread per language: on a busy start
     * that would crowd out the font and main threads. */
    HlPool pool = {jobs, njobs, {0}};
    /* Main, font and unpack threads are busy too at this point. */
    int extra = SDL_clamp(SDL_GetNumLogicalCPUCores() - 3, 0, njobs - 1);
    for (int k = 0; k < extra; ++k) threads[k] = SDL_CreateThread(highlight_worker, "mdv-highlight", &pool);
    TIMING_MARK("start highlighting (%d languages, %d threads)", njobs, extra + 1);
    run_highlight_jobs(&pool);
    for (int k = 0; k < extra; ++k) {
        if (threads[k]) SDL_WaitThread(threads[k], NULL);
    }
    TIMING_MARK("wait for highlighting");

    /* Merge: every block's spans move to the end of doc->spans. */
    for (int i = 0; i < doc->block_count; ++i) {
        Block *b = &doc->blocks[i];
        if (owner[i] < 0) continue;
        const HlJob *j = &jobs[owner[i]];
        const uint32_t first = b->span_first, n = b->span_count;
        b->span_first = doc->span_count;
        b->span_count = 0;
        for (uint32_t s = 0; s < n; ++s) {
            GROW(doc->spans, doc->span_count, doc->span_cap, 256);
            doc->spans[doc->span_count++] = j->spans[first + s];
            b->span_count++;
        }
    }
    for (int k = 0; k < njobs; ++k) SDL_free(jobs[k].spans);
    SDL_free(jobs);
    SDL_free(threads);
    SDL_free(owner);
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
static void link_urls(Document *doc)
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

/* ------------------------------------------------- [[_TOC_]] -- */

/* The paragraph is the Azure DevOps wiki marker [[_TOC_]] alone. */
static bool is_toc_marker(const Document *doc, const Block *b)
{
    if (b->kind != BLOCK_PARAGRAPH || b->html || b->marker_len) return false;
    uint32_t a = b->src_start, e = b->src_end;
    while (a < e && SDL_isspace((unsigned char)doc->source[a])) a++;
    while (e > a && SDL_isspace((unsigned char)doc->source[e - 1])) e--;
    return e - a == 9 && SDL_strncasecmp(doc->source + a, "[[_TOC_]]", 9) == 0;
}

/* [[_TOC_]] becomes a nested list of links to the document's headings
 * (anchors as in outline.c: GitHub slugs, -1, -2 for repeats). */
static void build_toc(Document *doc)
{
    int markers = 0, headings = 0, min_level = 6;
    for (int i = 0; i < doc->block_count; ++i) {
        const Block *b = &doc->blocks[i];
        if (b->kind == BLOCK_HEADING) {
            headings++;
            if (b->level < min_level) min_level = b->level;
        } else if (is_toc_marker(doc, b)) {
            markers++;
        }
    }
    if (markers == 0) return;
    /* Anchors of all headings first, in document order. */
    uint32_t *url = SDL_calloc((size_t)(headings ? headings : 1), sizeof(uint32_t) * 2);
    char **slugs = SDL_calloc((size_t)(headings ? headings : 1), sizeof(char *));
    const int alloc = doc->block_count + markers * headings + 1;
    Block *out = SDL_malloc(sizeof(Block) * (size_t)alloc);
    int *shift = SDL_calloc((size_t)doc->block_count + 1, sizeof(int));
    if (!url || !slugs || !out || !shift) {
        SDL_free(url); SDL_free(slugs); SDL_free(out); SDL_free(shift);
        return;
    }
    int h = 0;
    for (int i = 0; i < doc->block_count; ++i) {
        const Block *b = &doc->blocks[i];
        if (b->kind != BLOCK_HEADING) continue;
        char *base = slug_from_title(document_str(doc, b->text), b->text_len);
        char *slug = base;
        for (int k = 1; slug; ++k) {
            bool taken = false;
            for (int j = 0; j < h && !taken; ++j) taken = slugs[j] && SDL_strcmp(slugs[j], slug) == 0;
            if (!taken) break;
            if (slug != base) SDL_free(slug);
            slug = NULL;
            SDL_asprintf(&slug, "%s-%d", base, k);
        }
        if (slug != base) SDL_free(base);
        slugs[h] = slug;
        const uint32_t off = str_begin(doc);
        str_append(doc, "#", 1);
        if (slug) str_append(doc, slug, SDL_strlen(slug));
        url[2 * h] = off;
        url[2 * h + 1] = str_end(doc, off);
        h++;
    }
    static const char bullet[] = "\xE2\x80\xA2";
    int n = 0;
    for (int i = 0; i < doc->block_count; ++i) {
        const Block *b = &doc->blocks[i];
        shift[i] = n - i;
        if (!is_toc_marker(doc, b)) { out[n++] = *b; continue; }
        h = 0;
        for (int j = 0; j < doc->block_count; ++j) {
            const Block *hb = &doc->blocks[j];
            if (hb->kind != BLOCK_HEADING) continue;
            Block *t = &out[n++];
            *t = *b;
            t->list_depth = (uint8_t)SDL_min(b->list_depth + hb->level - min_level + 1, 255);
            t->marker = str_add(doc, bullet, sizeof(bullet) - 1, &t->marker_len);
            /* Title on one line, as one link. */
            t->text = str_begin(doc);
            const char *title = document_str(doc, hb->text);
            for (uint32_t k = 0; k < hb->text_len; ++k) {
                char c = title[k] == '\n' ? ' ' : title[k];
                str_append(doc, &c, 1);
            }
            t->text_len = str_end(doc, t->text);
            GROW(doc->spans, doc->span_count, doc->span_cap, 256);
            Span *sp = &doc->spans[doc->span_count];
            SDL_zerop(sp);
            sp->len = t->text_len;
            sp->style = ST_LINK;
            sp->url = url[2 * h];
            sp->url_len = url[2 * h + 1];
            t->span_first = doc->span_count++;
            t->span_count = 1;
            h++;
        }
    }
    shift[doc->block_count] = n - doc->block_count;
    for (uint32_t k = 0; k < doc->anchor_count; ++k) {
        int bi = doc->anchors[k].block;
        if (bi >= 0 && bi <= doc->block_count) doc->anchors[k].block = bi + shift[bi];
    }
    SDL_free(doc->blocks);
    doc->blocks = out;
    doc->block_count = n;
    doc->block_cap = alloc;
    for (int j = 0; j < headings; ++j) SDL_free(slugs[j]);
    SDL_free(slugs);
    SDL_free(url);
    SDL_free(shift);
}

/* Length of the valid UTF-8 sequence at p (n bytes left), 0 if invalid:
 * no overlong forms, no surrogates, nothing above U+10FFFF. */
static size_t utf8_valid_len(const unsigned char *p, size_t n)
{
    const unsigned c = p[0];
    if (c < 0x80) return 1;
    if (c >= 0xC2 && c <= 0xDF) return n >= 2 && (p[1] & 0xC0) == 0x80 ? 2 : 0;
    if (c >= 0xE0 && c <= 0xEF) {
        if (n < 3 || (p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) return 0;
        if (c == 0xE0 && p[1] < 0xA0) return 0; /* overlong */
        if (c == 0xED && p[1] >= 0xA0) return 0; /* surrogate */
        return 3;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        if (n < 4 || (p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) return 0;
        if (c == 0xF0 && p[1] < 0x90) return 0; /* overlong */
        if (c == 0xF4 && p[1] >= 0x90) return 0; /* above U+10FFFF */
        return 4;
    }
    return 0;
}

/* Replaces each byte that is not part of valid UTF-8 with U+FFFD, as
 * browsers do. Text that is not UTF-8 (a stray Windows-1250 byte, a
 * truncated file) would otherwise reach code that trusts the encoding:
 * SDL_ttf reads up to 3 bytes past a lead byte at the end of a string. */
static bool utf8_repair(Document *doc)
{
    const unsigned char *src = (const unsigned char *)doc->source;
    const size_t n = doc->source_len;
    size_t bad = 0;
    for (size_t i = 0; i < n;) {
        size_t k = utf8_valid_len(src + i, n - i);
        if (k) i += k;
        else { ++bad; ++i; }
    }
    if (!bad) return true;
    if (n > SIZE_MAX / 2 - 2 * bad) return false;
    char *out = SDL_malloc(n + 2 * bad + 1);
    if (!out) return false;
    size_t w = 0;
    for (size_t i = 0; i < n;) {
        size_t k = utf8_valid_len(src + i, n - i);
        if (k) {
            SDL_memcpy(out + w, src + i, k);
            w += k;
            i += k;
        } else {
            SDL_memcpy(out + w, "\xEF\xBF\xBD", 3);
            w += 3;
            ++i;
        }
    }
    out[w] = 0;
    SDL_free(doc->source);
    doc->source = out;
    doc->source_len = w;
    return true;
}

void utf8_scrub(char *s)
{
    size_t n = SDL_strlen(s);
    for (size_t i = 0; i < n;) {
        size_t k = utf8_valid_len((const unsigned char *)s + i, n - i);
        if (k) i += k;
        else s[i++] = '?';
    }
}

static Document *parse(Document *doc)
{
    /* (Checked again after the repair, which may grow the text.) */
    if (doc->source_len > UINT32_MAX / 4 || !utf8_repair(doc) || doc->source_len > UINT32_MAX / 4) {
        SDL_asprintf(&doc->error, "File is too large");
        return doc;
    }
    /* The emoji font is big and only unpacked when needed: if this page
     * has emoji, start on it now, in parallel with parsing. */
    if (text_has_emoji(doc->source, doc->source_len)) {
        fonts_prefetch_emoji();
        TIMING_MARK("text has emoji: start unpacking the emoji font");
    }
    uint32_t src_len = (uint32_t)doc->source_len;
    /* Blank out a UTF-8 BOM (keeps byte offsets stable). */
    if (src_len >= 3 && (unsigned char)doc->source[0] == 0xEF &&
        (unsigned char)doc->source[1] == 0xBB && (unsigned char)doc->source[2] == 0xBF) {
        SDL_memset(doc->source, ' ', 3);
    }

    prefetch_inline_grammar();
    TSParser *parser = ts_parser_new();
    ts_parser_set_language(parser, tree_sitter_markdown());
    TIMING_MARK("(parser setup)");
    TSTree *tree = ts_parser_parse_string(parser, NULL, doc->source, src_len);
    TIMING_MARK("tree-sitter block parse (%u bytes)", src_len);
    if (!tree) {
        ts_parser_delete(parser);
        SDL_asprintf(&doc->error, "Cannot parse file");
        return doc;
    }

    Builder bd = {doc, NULL, 0, 0, NULL, 0, 0, 0, 0, 0, 0};
    Ctx ctx = {0};
    walk(&bd, ts_tree_root_node(tree), &ctx);
    ts_tree_delete(tree);
    TIMING_MARK("build block list (%d blocks)", doc->block_count);

    /* Inline pass, now that all link reference definitions are known. */
    ts_parser_set_language(parser, tree_sitter_markdown_inline());
    for (uint32_t i = 0; i < bd.pending_count; ++i) {
        Pending *p = &bd.pending[i];
        uint32_t text, len, sf, sc;
        process_inline(&bd, parser, p->block, p->raw, p->raw_len, &text, &len, &sf, &sc);
        if (!p->cell) {
            Block *b = &doc->blocks[p->block];
            b->text = text;
            b->text_len = len;
            b->span_first = sf;
            b->span_count = sc;
        } else {
            TableCell *c = &doc->cells[p->cell - 1];
            c->text = text;
            c->text_len = len;
            c->span_first = sf;
            c->span_count = sc;
        }
    }
    ts_parser_delete(parser);
    TIMING_MARK("inline parse (%u runs)", bd.pending_count);

    /* HTML blocks that showed nothing (<details>, </details>, a lone tag). */
    /* An anchor in a dropped block (<a name="x"></a> alone) points at the
     * next block that is kept: usually the heading below it. */
    int kept = 0;
    int *remap = doc->anchor_count ? SDL_malloc(sizeof(int) * (size_t)(doc->block_count + 1)) : NULL;
    for (int i = 0; i < doc->block_count; ++i) {
        const Block *b = &doc->blocks[i];
        if (remap) remap[i] = kept;
        if (b->html && b->text_len == 0 && !b->marker_len) continue;
        doc->blocks[kept++] = *b;
    }
    if (remap) {
        for (uint32_t k = 0; k < doc->anchor_count; ++k) {
            DocAnchor *a = &doc->anchors[k];
            a->block = a->block >= 0 && a->block < doc->block_count ? remap[a->block] : 0;
            if (a->block >= kept) a->block = kept > 0 ? kept - 1 : 0;
        }
        SDL_free(remap);
    }
    doc->block_count = kept;

    build_toc(doc);
    highlight_blocks(doc);
    TIMING_MARK("highlighting merged");
    link_urls(doc);
    TIMING_MARK("find links (URLs, e-mail addresses)");

    SDL_free(bd.pending);
    SDL_free(bd.defs);
    return doc;
}

Document *document_load(const char *path)
{
    Document *doc = SDL_calloc(1, sizeof(Document));
    doc->path = SDL_strdup(path);
    doc->source = SDL_LoadFile(path, &doc->source_len);
    TIMING_MARK("read file (%u bytes)", (unsigned)doc->source_len);
    if (!doc->source) return fail(doc, "Cannot open file");
    return parse(doc);
}

Document *document_parse(const char *path, char *text, size_t len)
{
    Document *doc = SDL_calloc(1, sizeof(Document));
    doc->path = SDL_strdup(path ? path : "");
    doc->source = text ? text : SDL_strdup("");
    doc->source_len = text ? len : 0;
    return parse(doc);
}

void document_free(Document *doc)
{
    if (!doc) return;
    SDL_free(doc->path);
    SDL_free(doc->source);
    SDL_free(doc->strings);
    SDL_free(doc->blocks);
    SDL_free(doc->spans);
    SDL_free(doc->cells);
    SDL_free(doc->anchors);
    SDL_free(doc->error);
    SDL_free(doc);
}
