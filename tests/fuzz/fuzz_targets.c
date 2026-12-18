/* Fuzz targets for the parsers that read untrusted documents.
 *
 * With MDV_FUZZ=ON (Clang) each target is a libFuzzer binary:
 *   mdv_fuzz_document corpus/ -max_len=65536
 *   mdv_fuzz_mermaid  corpus/
 * Without it, the same code is built with a small main() that runs every
 * file named on the command line once: CTest replays the parse test cases
 * and tests/fuzz/corpus/ that way (fuzz.document, fuzz.mermaid), so inputs
 * that once crashed stay fixed. Save a crashing input into tests/fuzz/corpus
 * when you fix it. */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>

#include "document.h"
#include "mermaid_parse.h"

#if defined(MDV_FUZZ_DOCUMENT)
static void run_document(const uint8_t *data, size_t size)
{
    char *text = SDL_malloc(size + 1);
    if (!text) return;
    SDL_memcpy(text, data, size);
    text[size] = 0;
    document_free(document_parse("fuzz.md", text, size)); /* takes text */
}
#define RUN run_document
#elif defined(MDV_FUZZ_MERMAID)
static void run_mermaid(const uint8_t *data, size_t size)
{
    mermaid_doc_free(mermaid_parse((const char *)data, size));
}
#define RUN run_mermaid
#else
#error "define MDV_FUZZ_DOCUMENT or MDV_FUZZ_MERMAID"
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    RUN(data, size);
    return 0;
}

#ifndef MDV_LIBFUZZER
int main(int argc, char **argv)
{
    int ran = 0;
    for (int i = 1; i < argc; ++i) {
        size_t len = 0;
        void *data = SDL_LoadFile(argv[i], &len);
        if (!data) {
            fprintf(stderr, "cannot read %s: %s\n", argv[i], SDL_GetError());
            return 1;
        }
        RUN(data, len);
        SDL_free(data);
        ++ran;
    }
    printf("ran %d inputs\n", ran);
    SDL_Quit();
    return 0;
}
#endif
