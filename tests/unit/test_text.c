/* UTF-8 helpers and emoji clusters (src/render/emoji.c, src/document/document.c). */
#include "test.h"
#include "document.h"
#include "emoji.h"

static size_t cluster(const char *s) { return emoji_cluster(s, strlen(s)); }

void test_text(void)
{
    uint32_t cp = 0;
    CHECK_INT(utf8_decode("A", 1, &cp), 1);
    CHECK_INT(cp, 'A');
    CHECK_INT(utf8_decode("\xC5\xBC", 2, &cp), 2);
    CHECK_INT(cp, 0x17C);
    CHECK_INT(utf8_decode("\xF0\x9F\x8E\x89", 4, &cp), 4);
    CHECK_INT(cp, 0x1F389);

    CHECK_INT(cluster("\xF0\x9F\x8E\x89 party"), 4);                 /* 🎉 */
    CHECK_INT(cluster("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD"), 8);      /* 👍🏽 skin tone */
    CHECK_INT(cluster("\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x92\xBB"), 11); /* 👨‍💻 ZWJ */
    CHECK_INT(cluster("\xF0\x9F\x87\xB5\xF0\x9F\x87\xB1"), 8);      /* 🇵🇱 flag */
    CHECK_INT(cluster("1\xEF\xB8\x8F\xE2\x83\xA3"), 7);             /* 1️⃣ keycap */
    CHECK_INT(cluster("abc"), 0);
    CHECK_INT(cluster("1 2"), 0);
    CHECK(text_has_emoji("so \xE2\x9C\x85 done", 12));
    CHECK(!text_has_emoji("plain text", 10));

    char bad[] = "ok \xC3 \xFF end";
    utf8_scrub(bad);
    CHECK_STR(bad, "ok ? ? end");
    char good[] = "zażółć";
    utf8_scrub(good);
    CHECK_STR(good, "zażółć");
}
