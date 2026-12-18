#ifndef MDV_KEYMAP_H
#define MDV_KEYMAP_H

/* mdv's keyboard shortcuts in one place:
 *   KEYMAP_BINDINGS  which key does what (input.c looks keys up here)
 *   KEYMAP_HELP      how they are explained, in the F1 panel (help.c) and
 *                    in mdv --help (cli.c)
 * A new shortcut is a row in each table and a case in action_run()
 * (actions.c); the unit test keymap checks that every bound action is in
 * the help. The Vim-style preview keys with counts (5j, gg, 42G) are
 * handled in input.c and only described here. */

#include <SDL3/SDL.h>
#include <stdbool.h>

typedef enum Action {
    ACT_NONE,
    ACT_HELP,               /* F1 */
    ACT_COPY_PATH,          /* F2 */
    ACT_RELOAD,             /* F5 */
    ACT_TOGGLE_SERIF,       /* F7 */
    ACT_TOGGLE_THEME,       /* F8 */
    ACT_SAVE_PNG,           /* F12 */
    ACT_QUIT,
    ACT_OPEN,               /* open files in new tabs (file dialog) */
    ACT_SEARCH,
    ACT_SEARCH_NEXT,        /* F3 */
    ACT_SEARCH_PREV,        /* Shift+F3 */
    ACT_ZOOM_IN,
    ACT_ZOOM_OUT,
    ACT_ZOOM_RESET,
    ACT_TEXT_BIGGER,
    ACT_TEXT_SMALLER,
    ACT_TEXT_RESET,
    ACT_SELECT_ALL,
    ACT_COPY_RICH,
    ACT_COPY_PLAIN,
    ACT_TOGGLE_SPLIT,       /* editor beside the preview on / off */
    ACT_TOGGLE_EDITOR_ONLY,
    ACT_TOGGLE_ORIENTATION,
    ACT_SWAP_SIDES,
    ACT_SWITCH_FOCUS,
    ACT_TOGGLE_OUTLINE,
    ACT_BACK,
    ACT_FORWARD,
    ACT_TAB_NEXT,
    ACT_TAB_PREV,
    ACT_TAB_MOVE_LEFT,
    ACT_TAB_MOVE_RIGHT,
    ACT_TAB_CLOSE,
    ACT_TAB_GOTO,           /* arg: tab index from 0, -1 = the last tab */
    ACT_NOTEPAD_SAVE,       /* Ctrl+S in the Notepad pane */
    ACT_COUNT
} Action;

/* Modifiers of a binding; they must match exactly (left or right key).
 * AltGr is Ctrl+Alt on Windows, so it never matches a Ctrl binding. */
enum { KM_CTRL = 1, KM_SHIFT = 2, KM_ALT = 4 };

/* When a binding applies. */
typedef enum KeyWhen {
    KW_ANY,                 /* whichever pane has the focus */
    KW_VIEWER,              /* the preview has the focus */
    KW_BOTH_PANES,          /* editor and preview are both shown */
    KW_ONE_PANE,            /* only one of them is shown */
    KW_NOTEPAD,             /* the Notepad pane has the focus */
} KeyWhen;

typedef struct KeyBinding {
    SDL_Keycode key;
    Uint8 mods;             /* KM_* */
    Uint8 when;             /* KeyWhen */
    Uint8 action;           /* Action */
    Sint8 arg;              /* ACT_TAB_GOTO: the tab */
} KeyBinding;

/* What the window looks like when a key is pressed. */
typedef struct KeyContext {
    bool viewer_focused;
    bool both_panes;
    bool notepad_focused;
} KeyContext;

/* The binding for this key press, or NULL. */
const KeyBinding *keymap_find(SDL_Keycode key, SDL_Keymod mod, const KeyContext *ctx);

/* A row of the shortcut help. A row with keys NULL starts a section (text
 * is its F1 title, more its --help title); a row with keys and text NULL
 * starts the second F1 column. In keys, [Ctrl] is drawn as a key cap in
 * F1; other text (mouse actions, ", ", " / ") as plain words. */
typedef struct KeyHelp {
    const char *keys;
    const char *text;       /* F1 (NULL: only in --help) */
    const char *more;       /* --help, when it says more than text (NULL: text) */
    Action acts[4];         /* the actions it explains (for the keymap test) */
} KeyHelp;

extern const KeyHelp KEYMAP_HELP[];
extern const int KEYMAP_HELP_COUNT;
extern const KeyBinding KEYMAP_BINDINGS[];
extern const int KEYMAP_BINDING_COUNT;

/* The shortcut sections of mdv --help, wrapped to 80 columns. SDL_free. */
char *keymap_cli_help(void);

#endif
