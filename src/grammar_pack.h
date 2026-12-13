#ifndef MDV_GRAMMAR_PACK_H
#define MDV_GRAMMAR_PACK_H

/* The tree-sitter grammars' data tables (parse tables, parse actions, lex
 * modes, symbol maps, ...; the Markdown grammars and the highlighting ones)
 * are stored zstd-compressed as one frame per grammar (see tools/ts_pack.c
 * and cmake/Grammars.cmake). Each grammar's tree_sitter_<id>() calls this
 * before returning its language: the first call unpacks the tables into
 * the grammar's (until then empty) arrays, later calls return at once.
 * Thread-safe. Returns 0 on failure. */
#include <stddef.h>
#include <SDL3/SDL_atomic.h>

typedef struct MdGrammarPack {
    SDL_AtomicInt state;        /* 0 = packed, 1 = unpacking, 2 = ready, 3 = failed */
    const unsigned char *data;  /* the zstd frame */
    void *const *tables;        /* destinations, filled in this order */
    const size_t *sizes;
    int count;
    const char *name;
} MdGrammarPack;

int mdv_grammar_unpack(MdGrammarPack *pack, size_t size);

#endif
