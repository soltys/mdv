#include "document.h"
#include "emoji.h"
#include "fonts.h"
#include "autolink.h"
#include "highlight.h"
#include "html.h"
#include "texmath.h"
#include "slug.h"
#include "timing.h"

#include <SDL3/SDL.h>
#include <tree_sitter/api.h>

const TSLanguage *tree_sitter_markdown(void);
const TSLanguage *tree_sitter_markdown_inline(void);

/* The Markdown grammars' parse tables are stored zstd-compressed and
 * unpacked on first use (src/render/grammar_pack.c). The first document load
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

#include "document_internal.h"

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
    int d = (int)bd->details + (int)html_count_tag(t, len, "<details") - (int)html_count_tag(t, len, "</details");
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
    for (size_t i = 0; i < SDL_arraysize(tags) && !any; ++i) any = html_starts_with_tag(t, len, tags[i]);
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
    if (comments || len == 0 || html_starts_with_tag(t, len, "script") || html_starts_with_tag(t, len, "style")) {
        doc->strings_len = mark;
        return;
    }
    if (html_starts_with_tag(t, len, "pre") || html_starts_with_tag(t, len, "table") || html_starts_with_tag(t, len, "svg")) {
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

static void add_anchor(Document *doc, int block, const char *name, size_t n)
{
    GROW(doc->anchors, doc->anchor_count, doc->anchor_cap, 16);
    DocAnchor *a = &doc->anchors[doc->anchor_count++];
    a->name = str_add(doc, name, n, &a->name_len);
    a->block = block;
}

/* The text colour of <span style="color: x"> or <font color="x">: 1 + an
 * index into doc->colors, 0 for none. */
static uint8_t html_color(Document *doc, const char *t, uint32_t s, uint32_t e, bool font)
{
    uint32_t vs = 0, ve = 0, rgba = 0;
    if (font) {
        if (html_attr(t, s, e, "color", &vs, &ve)) rgba = html_css_color(t + vs, ve - vs);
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
            rgba = html_css_color(t + q, end - q);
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
        const uint32_t cp = html_entity(name, nl);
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
    autolink_bare_urls(doc, *text, len, in.span_first);
    *span_count = doc->span_count - in.span_first;
}

/* -------------------------------------------------------------- public -- */

static Document *fail(Document *doc, const char *what)
{
    SDL_asprintf(&doc->error, "%s: %s", what, SDL_GetError());
    return doc;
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

static Document *parse(Document *doc, bool plain)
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
    if (plain) {
        doc->hl = highlight_batch_new(doc); /* coloured later */
        TIMING_MARK("copy code blocks for later highlighting");
    } else {
        highlight_document(doc);
        TIMING_MARK("highlighting merged");
    }
    autolink_front_matter(doc);
    TIMING_MARK("find links (URLs, e-mail addresses)");

    SDL_free(bd.pending);
    SDL_free(bd.defs);
    return doc;
}

static Document *load(const char *path, bool plain)
{
    Document *doc = SDL_calloc(1, sizeof(Document));
    doc->path = SDL_strdup(path);
    doc->source = SDL_LoadFile(path, &doc->source_len);
    TIMING_MARK("read file (%u bytes)", (unsigned)doc->source_len);
    if (!doc->source) return fail(doc, "Cannot open file");
    return parse(doc, plain);
}

Document *document_load(const char *path) { return load(path, false); }
Document *document_load_plain(const char *path) { return load(path, true); }

bool document_take_colours(Document *doc)
{
    if (!doc || !highlight_batch_done(doc->hl)) return false;
    highlight_batch_apply(doc->hl, doc);
    highlight_batch_release(doc->hl);
    doc->hl = NULL;
    autolink_front_matter(doc); /* its links over the new colours */
    return true;
}

Document *document_parse(const char *path, char *text, size_t len)
{
    Document *doc = SDL_calloc(1, sizeof(Document));
    doc->path = SDL_strdup(path ? path : "");
    doc->source = text ? text : SDL_strdup("");
    doc->source_len = text ? len : 0;
    return parse(doc, false);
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
    highlight_batch_release(doc->hl);
    SDL_free(doc);
}
