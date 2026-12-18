/* The shortcut tables (src/app/keymap.c): every bound action is explained in
 * the help, no key is bound twice for the same situation, and lookups
 * respect focus and modifiers. */
#include "test.h"
#include "keymap.h"

static bool overlap(Uint8 a, Uint8 b)
{
    if (a == KW_ANY || b == KW_ANY || a == b) return true;
    /* Disjoint pairs: both / one pane. Others may overlap (viewer + one pane). */
    if ((a == KW_BOTH_PANES && b == KW_ONE_PANE) || (a == KW_ONE_PANE && b == KW_BOTH_PANES)) return false;
    if ((a == KW_VIEWER && b == KW_NOTEPAD) || (a == KW_NOTEPAD && b == KW_VIEWER)) return false;
    return true;
}

void test_keymap(void)
{
    for (int i = 0; i < KEYMAP_BINDING_COUNT; ++i) {
        const KeyBinding *b = &KEYMAP_BINDINGS[i];
        bool documented = false;
        for (int h = 0; h < KEYMAP_HELP_COUNT && !documented; ++h) {
            for (int k = 0; k < 4; ++k) documented |= KEYMAP_HELP[h].acts[k] == (Action)b->action;
        }
        if (!documented) {
            fprintf(stderr, "binding %d (key 0x%x, action %d) is not in KEYMAP_HELP\n", i, (unsigned)b->key, b->action);
            ++test_failures;
        }
        for (int j = i + 1; j < KEYMAP_BINDING_COUNT; ++j) {
            const KeyBinding *o = &KEYMAP_BINDINGS[j];
            if (o->key == b->key && o->mods == b->mods && overlap(o->when, b->when)) {
                fprintf(stderr, "bindings %d and %d use the same key (0x%x) in the same situation\n", i, j,
                        (unsigned)b->key);
                ++test_failures;
            }
        }
    }

    const KeyContext viewer = {true, false, false}, editor_both = {false, true, false},
                     viewer_both = {true, true, false}, notepad = {false, true, true};
    const KeyBinding *b = keymap_find(SDLK_W, SDL_KMOD_LCTRL, &viewer);
    CHECK(b && b->action == ACT_TAB_CLOSE);
    CHECK(keymap_find(SDLK_W, SDL_KMOD_LCTRL, &editor_both) == NULL); /* Neovim's Ctrl+W */
    b = keymap_find(SDLK_TAB, SDL_KMOD_LCTRL | SDL_KMOD_RSHIFT, &viewer);
    CHECK(b && b->action == ACT_TAB_PREV);
    b = keymap_find(SDLK_TAB, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT, &viewer_both);
    CHECK(b && b->action == ACT_SWITCH_FOCUS);
    b = keymap_find(SDLK_9, SDL_KMOD_RCTRL, &viewer);
    CHECK(b && b->action == ACT_TAB_GOTO && b->arg == -1);
    b = keymap_find(SDLK_S, SDL_KMOD_LCTRL, &notepad);
    CHECK(b && b->action == ACT_NOTEPAD_SAVE);
    CHECK(keymap_find(SDLK_S, SDL_KMOD_LCTRL, &viewer) == NULL);
    /* AltGr (Ctrl+Alt on Windows) never matches a Ctrl shortcut. */
    CHECK(keymap_find(SDLK_A, SDL_KMOD_LCTRL | SDL_KMOD_RALT, &viewer) == NULL);
    CHECK(keymap_find(SDLK_F5, SDL_KMOD_LSHIFT, &viewer) == NULL);
    b = keymap_find(SDLK_F5, 0, &editor_both);
    CHECK(b && b->action == ACT_RELOAD);

    char *help = keymap_cli_help();
    CHECK(help && strstr(help, "    Ctrl+Shift+S        Editor beside the preview on / off"));
    CHECK(help && strstr(help, "PREVIEW: LINKS\n"));
    /* Nothing wider than 80 columns. */
    int col = 0;
    for (const char *p = help; p && *p; ++p) {
        if (*p == '\n') col = 0;
        else if (((unsigned char)*p & 0xC0) != 0x80 && ++col > 80) {
            fprintf(stderr, "--help line too long near: %.40s\n", p - 40);
            ++test_failures;
            break;
        }
    }
    SDL_free(help);
}
