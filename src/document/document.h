#ifndef MDV_DOCUMENT_H
#define MDV_DOCUMENT_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum BlockKind {
    BLOCK_PARAGRAPH,
    BLOCK_HEADING,
    BLOCK_CODE,
    BLOCK_RULE,
    BLOCK_TABLE,
    BLOCK_HTML,
} BlockKind;

enum { TASK_NONE, TASK_UNCHECKED, TASK_CHECKED };

/* GitHub alerts: a top-level block quote whose first line is [!NOTE] etc. */
enum { ALERT_NONE, ALERT_NOTE, ALERT_TIP, ALERT_IMPORTANT, ALERT_WARNING, ALERT_CAUTION, ALERT_COUNT };

/* Inline style bits. */
enum {
    ST_BOLD   = 1 << 0,
    ST_ITALIC = 1 << 1,
    ST_CODE   = 1 << 2,
    ST_STRIKE = 1 << 3,
    ST_LINK   = 1 << 4,
    ST_IMAGE  = 1 << 5,   /* text is the alt text, url the image source */
    ST_KBD    = 1 << 6,   /* <kbd>: a key cap */
    ST_SUB    = 1 << 7,   /* <sub> */
    ST_SUP    = 1 << 8,   /* <sup> */
    ST_COLOR  = 1 << 9,   /* <span style="color:..">, <font color>: Span.color is 1 + an index into Document.colors */
    ST_MATH   = 1 << 10,  /* LaTeX math: the text is the whole $x$ / $$..$$ (```math becomes $$..$$) */
};

enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT };

/* A styled range of a block's (or table cell's) display text. Offsets are
 * relative to the start of that text. */
typedef struct Span {
    uint32_t start, len;
    uint16_t style;
    uint8_t color;        /* syntax highlight class (code blocks), 0 = none; with ST_COLOR 1 + index into Document.colors */
    uint8_t pad;
    uint16_t img_w, img_h; /* <img width / height>, pixels at 100%; 0 = the image's own */
    uint32_t url, url_len; /* links and images, offset into Document.strings */
    uint32_t href, href_len; /* image inside a link: the link's target */
} Span;

typedef struct TableCell {
    uint32_t text, text_len;
    uint32_t span_first, span_count;
    uint16_t row, col;
} TableCell;

typedef struct Block {
    BlockKind kind;
    uint8_t level;        /* heading level 1-6 */
    uint8_t list_depth;   /* nesting of lists around this block */
    uint8_t quote_depth;  /* nesting of block quotes */
    uint8_t task;         /* TASK_* for the first block of a task item */
    uint8_t autolink;     /* code block whose http(s) URLs are links (front matter) */
    uint8_t alert;        /* ALERT_*: inside a GitHub alert (its outermost quote) */
    uint8_t alert_title;  /* first block of an alert: the title goes above it */
    uint8_t html;         /* paragraph / heading made from an HTML block */
    uint8_t center;       /* align="center" (HTML blocks): lines are centred */
    uint8_t details;      /* nesting of open <details>: its content is indented */
    uint32_t text;        /* display text offset in Document.strings */
    uint32_t text_len;
    uint32_t span_first, span_count;
    uint32_t marker;      /* list marker ("•", "1.") in strings; 0 len = none */
    uint32_t marker_len;
    uint32_t lang;        /* fenced code info string */
    uint32_t lang_len;
    uint32_t cell_first, cell_count; /* tables */
    uint16_t rows, cols;
    uint32_t aligns;      /* tables: 2 bits per column, first 16 columns */
    uint32_t src_start;   /* byte range in the source */
    uint32_t src_end;
    uint32_t src_line;    /* 1-based first source line */
} Block;

/* A jump target that is not a heading: <a name="x">, <a id="x">, any
 * HTML tag's id="x". */
typedef struct DocAnchor {
    uint32_t name, name_len;  /* in Document.strings, as written */
    int block;                /* the block it is in (or the next one shown) */
} DocAnchor;

typedef struct Document {
    char *path;
    char *source;
    size_t source_len;
    char *strings;        /* display text, NUL-separated */
    size_t strings_len, strings_cap;
    Block *blocks;
    int block_count, block_cap;
    Span *spans;
    uint32_t span_count, span_cap;
    TableCell *cells;
    uint32_t cell_count, cell_cap;
    DocAnchor *anchors;
    uint32_t anchor_count, anchor_cap;
    uint32_t colors[255]; /* RGBA (0xRRGGBBAA) of ST_COLOR spans */
    uint32_t color_count;
    char *error;          /* non-NULL when loading failed */
    /* Set by mdv around loading, not by the parser: */
    uint32_t tag;         /* id of the tab it was loaded for; 0 = the editor's buffer */
    int64_t mtime;        /* the file's modify time when it was read (0 = unknown) */
    struct Document *next_loaded; /* worker -> main thread hand-over list */
    /* document_load_plain: code colours still being computed (highlight.h);
     * document_take_colours applies them. NULL once applied, or when there
     * is no code to colour. */
    struct HighlightBatch *hl;
} Document;

/* Reads and parses a file. Thread-safe, intended for a worker thread.
 * Always returns a document; check ->error. */
/* Replaces, in place, each byte of s that is not valid UTF-8 with '?'
 * (text from percent-decoded URLs, cut strings) before it is drawn. */
void utf8_scrub(char *s);

Document *document_load(const char *path);

/* The same, but code blocks come without syntax colours: their colours are
 * left to doc->hl, which the caller computes (highlight_batch_run on
 * doc->hl, from any thread, even after handing doc on) so the page can be
 * shown first. */
Document *document_load_plain(const char *path);

/* Main thread: gives the code blocks their colours once doc->hl is done.
 * Returns true if it did (the document's layout is then out of date). */
bool document_take_colours(Document *doc);

/* Parses text already in memory; takes ownership of `text` (SDL_malloc). */
Document *document_parse(const char *path, char *text, size_t len);

void document_free(Document *doc);

static inline const char *document_str(const Document *doc, uint32_t off)
{
    return doc->strings + off;
}

static inline int table_align(const Block *b, int col)
{
    return col < 16 ? (int)((b->aligns >> (2 * col)) & 3) : ALIGN_LEFT;
}

#endif
