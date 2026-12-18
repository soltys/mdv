/* GitHub heading anchors (src/document/slug.c). */
#include "test.h"
#include "slug.h"

static char *slug(const char *s) { return slug_from_title(s, strlen(s)); }

void test_slug(void)
{
    CHECK_STR_FREE(slug("Hello, World!"), "hello-world");
    CHECK_STR_FREE(slug("Install mdv"), "install-mdv");
    CHECK_STR_FREE(slug("  two  spaces "), "--two--spaces-");
    CHECK_STR_FREE(slug("C++ & C#"), "c--c");
    CHECK_STR_FREE(slug("snake_case-and-dash"), "snake_case-and-dash");
    CHECK_STR_FREE(slug("Zażółć Gęślą"), "zażółć-gęślą");
    CHECK_STR_FREE(slug("Emoji \xF0\x9F\x8E\x89 party"), "emoji--party");
    CHECK_STR_FREE(slug(""), "");

    CHECK_STR_FREE(slug_normalize("#Za%C5%BC"), "zaż");
    CHECK_STR_FREE(slug_normalize("Hello-World"), "hello-world");
    CHECK_STR_FREE(slug_normalize("#"), "");
}
