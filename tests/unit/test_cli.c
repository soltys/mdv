/* Command line parsing (src/app/cli.c). Every case names a FILE, so cli_parse
 * never reads file names from stdin. */
#include "test.h"
#include "cli.h"

static int parse(CliOptions *o, int argc, const char **argv)
{
    SDL_zerop(o);
    return cli_parse(argc, (char **)argv, o);
}

void test_cli(void)
{
    CliOptions o;
    const char *a1[] = {"mdv", "-e", "--dark", "a.md", "b.md"};
    CHECK_INT(parse(&o, 5, a1), -1);
    CHECK(o.edit);
    CHECK(o.theme_set);
    CHECK_INT(o.theme, CLI_THEME_DARK);
    CHECK_INT(o.file_count, 2);
    CHECK_STR(o.file, "a.md");
    CHECK_STR(o.files[1], "b.md");
    CHECK(!o.png);
    SDL_free(o.files);

    /* The last theme / font option wins; "--opt value" and "--opt=value". */
    const char *a2[] = {"mdv", "--light", "--theme", "system", "--sans", "--font=serif", "x.md"};
    CHECK_INT(parse(&o, 7, a2), -1);
    CHECK_INT(o.theme, CLI_THEME_SYSTEM);
    CHECK(o.serif && o.serif_set);
    SDL_free(o.files);

    /* -o implies --png. */
    const char *a3[] = {"mdv", "x.md", "-o", "out.png", "--width=700", "--scale", "2"};
    CHECK_INT(parse(&o, 7, a3), -1);
    CHECK(o.png);
    CHECK_STR(o.output, "out.png");
    CHECK(o.width == 700.0f);
    CHECK(o.scale == 2.0f);
    SDL_free(o.files);

    /* After --, everything is a file. */
    const char *a4[] = {"mdv", "--", "-e", "--dark"};
    CHECK_INT(parse(&o, 4, a4), -1);
    CHECK(!o.edit);
    CHECK_INT(o.file_count, 2);
    CHECK_STR(o.file, "-e");
    SDL_free(o.files);

    const char *a6[] = {"mdv", "--renderer", "software", "x.md"};
    CHECK_INT(parse(&o, 4, a6), -1);
    CHECK_STR(o.renderer, "software");
    SDL_free(o.files);

    /* A bad option stops with exit code 2 (the message goes to stderr). */
    const char *a7[] = {"mdv", "--no-such-option", "x.md"};
    CHECK_INT(parse(&o, 3, a7), 2);
    SDL_free(o.files);
}
