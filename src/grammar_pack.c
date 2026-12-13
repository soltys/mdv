#include "grammar_pack.h"
#include "timing.h"

#include <SDL3/SDL.h>
#include <zstd.h>

int mdv_grammar_unpack(MdGrammarPack *pack, size_t size)
{
    SDL_AtomicInt *state = &pack->state;
    for (int spins = 0;; ++spins) {
        int s = SDL_GetAtomicInt(state);
        if (s == 2) return 1;
        if (s == 3) return 0;
        if (s == 0 && SDL_CompareAndSwapAtomicInt(state, 0, 1)) break;
        /* Another thread is unpacking it, which takes well under a
         * millisecond: spin a little before sleeping (SDL_Delay can sleep
         * much longer than asked). */
        if (spins < 100000) SDL_CPUPauseInstruction();
        else SDL_Delay(1);
    }
    TIMING_MARK("(work before unpacking)");
    size_t total = 0;
    for (int i = 0; i < pack->count; ++i) total += pack->sizes[i];
    unsigned char *raw = SDL_malloc(total);
    size_t got = raw ? ZSTD_decompress(raw, total, pack->data, size) : 0;
    const int ok = raw && !ZSTD_isError(got) && got == total;
    if (ok) {
        const unsigned char *at = raw;
        for (int i = 0; i < pack->count; at += pack->sizes[i], ++i) {
            SDL_memcpy(pack->tables[i], at, pack->sizes[i]);
        }
    }
    SDL_free(raw);
    TIMING_EVENT("unpack %s tables (%.2f -> %.2f MB)", pack->name,
                 (double)size / (1024.0 * 1024.0), (double)total / (1024.0 * 1024.0));
    SDL_SetAtomicInt(state, ok ? 2 : 3);
    return ok;
}
