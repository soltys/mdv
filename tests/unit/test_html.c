#include "../test.h"
#include "html.h"

#include <SDL3/SDL.h>

void test_html(void)
{
    CHECK(html_starts_with_tag("<div align=center>", 18, "div"));
    CHECK(html_starts_with_tag("<DIV>", 5, "div"));
    CHECK(!html_starts_with_tag("<divx>", 6, "div"));

    uint8_t level = 9, center = 9;
    html_block_info("<h2 align=\"center\">x</h2>", 25, &level, &center);
    CHECK_INT(level, 2);
    CHECK_INT(center, 1);
    html_block_info("<p>x</p>", 8, &level, &center);
    CHECK_INT(level, 0);
    CHECK_INT(center, 0);

    CHECK_INT((int)html_count_tag("<details><details></details>", 28, "<details"), 2);

    CHECK_INT((int)html_entity("amp", 3), '&');
    CHECK_INT((int)html_entity("AElig", 5), 0xC6);
    CHECK_INT((int)html_entity("aelig", 5), 0xE6);
    CHECK_INT((int)html_entity("nosuch", 6), 0);

    const char *tag = "<img src=\"a.png\" width=120 height='50%'>";
    const uint32_t e = (uint32_t)SDL_strlen(tag);
    uint32_t vs, ve;
    CHECK(html_attr(tag, 0, e, "src", &vs, &ve));
    CHECK_INT((int)(ve - vs), 5);
    CHECK(!html_attr(tag, 0, e, "alt", &vs, &ve));
    CHECK_INT(html_number(tag, 0, e, "width"), 120);
    CHECK_INT(html_number(tag, 0, e, "height"), 0);

    char name[12];
    bool closing = false;
    html_tag_name("</SPAN>", 0, 7, name, &closing);
    CHECK_STR(name, "span");
    CHECK(closing);

    CHECK_INT((int)html_css_color("#f00", 4), (int)0xff0000ffu);
    CHECK_INT((int)html_css_color("nonsense", 8), 0);
}
