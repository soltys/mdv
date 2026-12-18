/* The #match? regex subset (src/document/regex.c). */
#include "test.h"
#include "regex.h"

static int rx(const char *pattern, const char *text) { return regex_search(pattern, text, strlen(text)); }

void test_regex(void)
{
    CHECK_INT(rx("^[A-Z][A-Z_0-9]*$", "MAX_SIZE"), 1);
    CHECK_INT(rx("^[A-Z][A-Z_0-9]*$", "MaxSize"), 0);
    CHECK_INT(rx("^_", "_private"), 1);
    CHECK_INT(rx("^_", "public_"), 0);
    CHECK_INT(rx("\\d+", "abc123"), 1);
    CHECK_INT(rx("^\\d+$", "abc123"), 0);
    CHECK_INT(rx("^\\w+$", "word_1"), 1);
    CHECK_INT(rx("a\\sb", "a b"), 1);
    CHECK_INT(rx("colou?r", "color"), 1);
    CHECK_INT(rx("colou?r", "colour"), 1);
    CHECK_INT(rx("^[^a-z]+$", "ABC"), 1);
    CHECK_INT(rx("^[^a-z]+$", "AbC"), 0);
    CHECK_INT(rx("x.z", "xyz"), 1);
    CHECK_INT(rx("^$", ""), 1);
    /* The match is limited to len, not the NUL. */
    CHECK_INT(regex_search("^ab$", "abc", 2), 1);
    /* Unsupported: groups and alternation. */
    CHECK_INT(rx("(a|b)", "a"), -1);
}
