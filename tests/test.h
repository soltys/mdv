/* A tiny test helper for mdv's CTest suites (tests/CMakeLists.txt).
 *
 * A failed CHECK prints file:line and the values, counts the failure and
 * carries on, so one run shows every broken expectation. A test's exit
 * code is the number of failures (0 = passed). */
#ifndef MDV_TEST_H
#define MDV_TEST_H

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

extern int test_failures;

#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);  \
            ++test_failures;                                                          \
        }                                                                             \
    } while (0)

#define CHECK_INT(got, want)                                                          \
    do {                                                                              \
        long long g_ = (long long)(got), w_ = (long long)(want);                      \
        if (g_ != w_) {                                                               \
            fprintf(stderr, "%s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, \
                    #got, g_, w_);                                                    \
            ++test_failures;                                                          \
        }                                                                             \
    } while (0)

/* NULL-safe; NULL only equals NULL. */
#define CHECK_STR(got, want)                                                          \
    do {                                                                              \
        const char *g_ = (got), *w_ = (want);                                         \
        if ((g_ == NULL) != (w_ == NULL) || (g_ && strcmp(g_, w_) != 0)) {            \
            fprintf(stderr, "%s:%d: %s is \"%s\", expected \"%s\"\n", __FILE__,       \
                    __LINE__, #got, g_ ? g_ : "(null)", w_ ? w_ : "(null)");          \
            ++test_failures;                                                          \
        }                                                                             \
    } while (0)

/* Checks an SDL_malloc'ed string and frees it. */
#define CHECK_STR_FREE(got, want)                                                     \
    do {                                                                              \
        char *s_ = (got);                                                             \
        CHECK_STR(s_, want);                                                          \
        SDL_free(s_);                                                                 \
    } while (0)

#endif
