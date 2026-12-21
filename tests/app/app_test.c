/* mdv_app_test FILE1.md FILE2.md
 *
 * Runs the whole app (app_main) in an offscreen window with the software
 * renderer and drives it with synthetic input through the real event loop:
 * tabs, help, search, zoom, outline, theme, links and history, scrolling,
 * reload, resize. After each step it checks the app's state. It goes round
 * the steps MDV_APP_CYCLES times (default 2), so with the linux-asan preset
 * leaks and growth show up too. Exit code: the number of failed checks.
 *
 * Steps run only when the app is idle (fonts in, nothing loading, layout
 * done), so the checks see the result of the step before. */
#include "test.h"
#include "app.h"
#include "images.h"
#include "navigate.h"
#include "theme.h"

int test_failures;

static const char *files[2];
static int step, cycle, cycles = 2, idle_ticks;

static Uint32 window_id(void) { return SDL_GetWindowID(app.window); }

static void key(SDL_Keycode k, SDL_Keymod mod)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_KEY_DOWN;
    ev.key.key = k;
    ev.key.mod = mod;
    ev.key.down = true;
    ev.key.windowID = window_id();
    SDL_PushEvent(&ev);
    ev.type = SDL_EVENT_KEY_UP;
    ev.key.down = false;
    SDL_PushEvent(&ev);
}

static void text(const char *s) /* s must stay valid: string literals only */
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_TEXT_INPUT;
    ev.text.text = s;
    ev.text.windowID = window_id();
    SDL_PushEvent(&ev);
}

static void drop(const char *path)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_DROP_BEGIN;
    SDL_PushEvent(&ev);
    ev.type = SDL_EVENT_DROP_FILE;
    ev.drop.data = path;
    ev.drop.windowID = window_id();
    SDL_PushEvent(&ev);
    ev.type = SDL_EVENT_DROP_COMPLETE;
    SDL_PushEvent(&ev);
}

static bool idle(void)
{
    return app.fonts_ok && loader_idle() && !loader_colours_pending() && !view_layout_pending(&app.view) &&
           !images_loading();
}

static bool ends_with(const char *s, const char *tail)
{
    const size_t n = s ? strlen(s) : 0, t = strlen(tail);
    return n >= t && strcmp(s + n - t, tail) == 0;
}

static const char *view_path(void) { return app.view.doc ? app.view.doc->path : NULL; }

static void do_step(void)
{
    const SDL_Keymod CTRL = SDL_KMOD_LCTRL, SHIFT = SDL_KMOD_LSHIFT, ALT = SDL_KMOD_LALT;
    switch (step++) {
    case 0: /* started with FILE1 */
        CHECK_INT(app.tabs.count, 1);
        CHECK(app.view.doc && app.view.doc->block_count > 0);
        CHECK(ends_with(app.title, "page.md"));
        drop(files[1]);
        break;
    case 1: /* FILE2 in a tab of its own, shown */
        CHECK_INT(app.tabs.count, 2);
        CHECK_INT(app.tabs.active, 1);
        CHECK(ends_with(view_path(), "code.md"));
        key(SDLK_TAB, CTRL);
        break;
    case 2:
        CHECK_INT(app.tabs.active, 0);
        CHECK(ends_with(view_path(), "page.md"));
        key(SDLK_F1, 0);
        break;
    case 3:
        CHECK(app.help.shown);
        key(SDLK_EQUALS, CTRL); /* zoom keys resize the help, not close it */
        break;
    case 4:
        CHECK(app.help.shown);
        CHECK(SDL_fabsf(app.zoom - 1.1f) < 0.01f);
        CHECK(SDL_fabsf(help_scale() - 1.1f * app_scale()) < 0.01f);
        key(SDLK_0, CTRL);
        key(SDLK_ESCAPE, 0); /* any other key closes it */
        break;
    case 5:
        CHECK(!app.help.shown);
        key(SDLK_F, CTRL);
        text("i");
        text("t");
        text("e");
        text("m");
        key(SDLK_RETURN, 0);
        break;
    case 6:
        CHECK(!app.search.active);
        CHECK_STR(app.search.last, "item");
        CHECK(app.search.found);
        CHECK(app.search.total >= 2);
        key(SDLK_N, 0);
        key(SDLK_ESCAPE, 0);
        break;
    case 7:
        CHECK(app.view.hl_query[0] == 0); /* Esc stopped tinting the matches */
        key(SDLK_EQUALS, CTRL);
        key(SDLK_EQUALS, CTRL);
        key(SDLK_EQUALS, CTRL);
        break;
    case 8:
        CHECK(SDL_fabsf(app.zoom - 1.3f) < 0.01f);
        key(SDLK_0, CTRL);
        key(SDLK_EQUALS, CTRL | SHIFT); /* text size + 1 */
        break;
    case 9:
        CHECK(SDL_fabsf(app.zoom - 1.0f) < 0.01f);
        CHECK(app.view.body_px == VIEW_BODY_PX_DEFAULT + 1.0f);
        key(SDLK_0, CTRL | SHIFT);
        key(SDLK_T, CTRL | SHIFT);
        break;
    case 10:
        CHECK(app.view.body_px == VIEW_BODY_PX_DEFAULT);
        CHECK(app.outline.visible);
        CHECK(app.outline_rect.w > 0);
        key(SDLK_T, CTRL | SHIFT);
        key(SDLK_F8, 0);
        break;
    case 11:
        CHECK(!app.outline.visible);
        CHECK(app.dark); /* started with --light */
        CHECK(app.view.theme.bg.r == THEME_DARK.bg.r);
        key(SDLK_F8, 0);
        key(SDLK_F7, 0);
        break;
    case 12:
        CHECK(!app.dark);
        CHECK(app.view.serif); /* started with --sans */
        key(SDLK_F7, 0);
        key(SDLK_END, 0);
        break;
    case 13:
        CHECK(app.view.scroll > 0);
        key(SDLK_HOME, 0);
        break;
    case 14:
        CHECK(app.view.scroll == 0);
        /* A link to another file, then back and forward. */
        nav_to_file(files[1], "code-math-and-diagrams");
        break;
    case 15:
        CHECK(ends_with(view_path(), "code.md"));
        CHECK_INT(app.tabs.v[app.tabs.active]->back_count, 1);
        key(SDLK_LEFT, ALT);
        break;
    case 16:
        CHECK(ends_with(view_path(), "page.md"));
        key(SDLK_RIGHT, ALT);
        break;
    case 17:
        CHECK(ends_with(view_path(), "code.md"));
        key(SDLK_LEFT, ALT);
        key(SDLK_F5, 0);
        break;
    case 18:
        CHECK(ends_with(view_path(), "page.md"));
        SDL_SetWindowSize(app.window, cycle % 2 ? 900 : 1200, 700);
        key(SDLK_A, CTRL); /* select all */
        break;
    case 19:
        CHECK(view_has_selection(&app.view));
        key(SDLK_W, CTRL); /* close the tab on screen */
        break;
    case 20:
        CHECK_INT(app.tabs.count, 1);
        CHECK(ends_with(view_path(), "code.md"));
        key(SDLK_W, CTRL); /* the last tab: back to the empty window */
        break;
    case 21:
        CHECK_INT(app.tabs.count, 1);
        CHECK(app.view.doc == NULL);
        CHECK(app_current_path() == NULL);
        drop(files[0]); /* the next cycle starts as the first did */
        break;
    default:
        step = 0;
        printf("cycle %d: %d failed checks so far\n", cycle, test_failures);
        if (++cycle >= cycles) {
            SDL_Event q;
            SDL_zero(q);
            q.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&q);
        }
        break;
    }
}

static bool test_wait(SDL_Event *e)
{
    if (SDL_WaitEventTimeout(e, 5)) return true;
    if (cycle < cycles && idle() && ++idle_ticks > 2) {
        idle_ticks = 0;
        do_step();
    }
    SDL_zerop(e);
    e->type = app.wake_event; /* back to the loop: it draws what changed */
    return true;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: mdv_app_test FILE1.md FILE2.md\n");
        return 2;
    }
    files[0] = argv[1];
    files[1] = argv[2];
    const char *c = SDL_getenv("MDV_APP_CYCLES");
    if (c) cycles = SDL_max(1, SDL_atoi(c));
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    app.wait_event = test_wait;
    char *args[] = {argv[0], "--renderer=software", "--light", "--sans", (char *)files[0], NULL};
    const int status = app_main(5, args);
    if (status != 0) {
        fprintf(stderr, "app_main returned %d\n", status);
        return 100 + status;
    }
    if (cycle < cycles) {
        fprintf(stderr, "the app quit after %d of %d cycles\n", cycle, cycles);
        ++test_failures;
    }
    return test_failures > 99 ? 99 : test_failures;
}
