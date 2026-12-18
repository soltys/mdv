/* Where links point and which ones need a yes (src/document/links.c). */
#include "test.h"
#include "links.h"

/* A repository in the build folder: <tmp>/repo/.git and <tmp>/repo/docs/. */
static char *make_repo(void)
{
    char *cwd = SDL_GetCurrentDirectory();
    char *root = NULL, *dir = NULL;
    SDL_asprintf(&root, "%sunit-links-repo", cwd ? cwd : "");
    SDL_free(cwd);
    SDL_asprintf(&dir, "%s/.git", root);
    SDL_CreateDirectory(dir);
    SDL_free(dir);
    SDL_asprintf(&dir, "%s/docs/deep", root);
    SDL_CreateDirectory(dir);
    SDL_free(dir);
    return root;
}

void test_links(void)
{
    /* Relative to the document's folder. */
    CHECK_STR_FREE(link_resolve("notes/a.md", "b.md"), "notes/b.md");
    CHECK_STR_FREE(link_resolve("notes/a.md", "../img/x.png"), "notes/../img/x.png");
    /* A document without a folder: as written. */
    CHECK_STR_FREE(link_resolve("a.md", "b.md"), "b.md");
    /* Absolute, drive and UNC paths: as written. */
    CHECK_STR_FREE(link_resolve("notes/a.md", "C:/x/y.md"), "C:/x/y.md");
    CHECK_STR_FREE(link_resolve("notes/a.md", "//server/share/y.md"), "//server/share/y.md");

    /* "/docs/x.md": from the repository root (the folder with .git). */
    char *root = make_repo();
    char *doc = NULL, *want = NULL;
    SDL_asprintf(&doc, "%s/docs/deep/page.md", root);
    SDL_asprintf(&want, "%s/README.md", root);
    CHECK_STR_FREE(link_resolve(doc, "/README.md"), want);
    SDL_free(doc);
    SDL_free(want);
    SDL_free(root);

    CHECK_INT(link_line_anchor("L45"), 45);
    CHECK_INT(link_line_anchor("L45-L50"), 45);
    CHECK_INT(link_line_anchor("L7C3"), 7);
    CHECK_INT(link_line_anchor("heading"), 0);
    CHECK_INT(link_line_anchor(NULL), 0);

    CHECK(link_is_program("setup.exe"));
    CHECK(link_is_program("C:/x/run.BAT"));
    CHECK(link_is_program("script.ps1"));
    CHECK(link_is_program("evil.exe."));
    CHECK(link_is_program("file.txt:stream"));
    CHECK(!link_is_program("notes.md"));
    CHECK(!link_is_program("picture.png"));

    CHECK(link_is_safe_scheme("https://example.com"));
    CHECK(link_is_safe_scheme("HTTP://example.com"));
    CHECK(link_is_safe_scheme("mailto:someone@example.com"));
    CHECK(!link_is_safe_scheme("ms-msdt:/id"));
    CHECK(!link_is_safe_scheme("file:///C:/x"));

    CHECK(link_is_unc("\\\\server\\share\\x.md"));
    CHECK(link_is_unc("//server/x"));
    CHECK(!link_is_unc("C:\\x.md"));
    CHECK(!link_is_unc("/home/x.md"));
    CHECK(!link_is_foreign_unc("\\\\server\\share\\a.md", "\\\\server\\share\\b.md"));
    CHECK(link_is_foreign_unc("\\\\server\\share\\a.md", "\\\\other\\share\\b.md"));
    CHECK(link_is_foreign_unc("C:/docs/a.md", "\\\\other\\share\\b.md"));
}
