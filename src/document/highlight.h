#ifndef MDV_HIGHLIGHT_H
#define MDV_HIGHLIGHT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "document.h"

/* Syntax classes used for code block colouring: one per colour role in
 * Catppuccin's Neovim tree-sitter groups (lua/catppuccin/groups/treesitter.lua). */
enum {
    HL_NONE,              /* plain text, @variable */
    HL_KEYWORD,           /* mauve: @keyword.*, @type.builtin, @constant.macro */
    HL_STRING,            /* green */
    HL_COMMENT,           /* overlay2 */
    HL_NUMBER,            /* peach: numbers, booleans */
    HL_CONSTANT,          /* peach: @constant, @constant.builtin, @attribute */
    HL_FUNCTION,          /* blue: functions, methods, @string.special.url */
    HL_TYPE,              /* yellow: @type, @module, @constructor */
    HL_VARIABLE_BUILTIN,  /* red */
    HL_OPERATOR,          /* sky */
    HL_PUNCTUATION,       /* overlay2: brackets, delimiters */
    HL_PROPERTY,          /* lavender: @property, @variable.member */
    HL_TAG,               /* blue */
    HL_ATTRIBUTE,         /* yellow: @tag.attribute */
    HL_PARAMETER,         /* maroon: @variable.parameter */
    HL_FUNCTION_BUILTIN,  /* peach */
    HL_SPECIAL,           /* pink: escapes, regexps, macros, preprocessor, @punctuation.special */
    HL_CHARACTER,         /* teal: @character, @string.documentation, @tag.delimiter */
    HL_LABEL,             /* sapphire */
    HL_SYMBOL,            /* flamingo: @string.special.symbol */
    HL_COUNT
};

/* Appends colour spans (Span.color = HL_*) for `code` written in `lang`
 * (a fenced code block info string such as "c" or "python"). Does nothing
 * for unknown languages. Thread-safe. */
void highlight_code(const char *lang, size_t lang_len, const char *code, size_t len,
                    Span **spans, uint32_t *count, uint32_t *cap);

/* Which language a fenced code block info string names: an index below
 * highlight_lang_count(), the same for all its aliases ("cs", "csharp"),
 * or -1 when it is not highlighted. */
int highlight_lang_count(void);
int highlight_lang_id(const char *lang, size_t lang_len);

/* Highlights every fenced code block of doc whose language is known: the
 * block's spans become colour spans. Languages run in parallel on a few
 * worker threads (query compilation dominates). */
void highlight_document(Document *doc);

/* The same in steps, so a page can be shown before its code is coloured.
 * highlight_batch_new copies the code blocks of doc (NULL when none is
 * highlighted); run computes the colours on any thread, using a few worker
 * threads; apply (once done) gives doc's code blocks their colour spans:
 * doc must be the document the batch was made from. The batch is reference
 * counted (new returns one reference). */
typedef struct HighlightBatch HighlightBatch;
HighlightBatch *highlight_batch_new(const Document *doc);
void highlight_batch_run(HighlightBatch *b);
bool highlight_batch_done(HighlightBatch *b);
void highlight_batch_apply(HighlightBatch *b, Document *doc);
HighlightBatch *highlight_batch_retain(HighlightBatch *b);
void highlight_batch_release(HighlightBatch *b);

#endif
