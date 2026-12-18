/* mdv_unit NAME: runs the unit test NAME (one CTest test each, see
 * MDV_UNIT_TESTS in tests/CMakeLists.txt). mdv_unit alone runs them all. */
#include "test.h"
#include "unit_tests.h" /* generated: X(name) for every test */

int test_failures;

#define X(name) void test_##name(void);
MDV_UNIT_TEST_LIST
#undef X

static const struct {
    const char *name;
    void (*fn)(void);
} TESTS[] = {
#define X(name) {#name, test_##name},
    MDV_UNIT_TEST_LIST
#undef X
};

int main(int argc, char **argv)
{
    int ran = 0;
    for (size_t i = 0; i < SDL_arraysize(TESTS); ++i) {
        if (argc > 1 && strcmp(argv[1], TESTS[i].name) != 0) continue;
        const int before = test_failures;
        TESTS[i].fn();
        printf("%s: %s\n", TESTS[i].name, test_failures == before ? "ok" : "FAILED");
        ++ran;
    }
    if (ran == 0) {
        fprintf(stderr, "no unit test called %s\n", argc > 1 ? argv[1] : "?");
        return 2;
    }
    SDL_Quit();
    return test_failures ? 1 : 0;
}
