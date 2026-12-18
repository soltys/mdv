#ifndef MDV_TABS_H
#define MDV_TABS_H

/* The open files, one tab each (the strip that shows them is tabbar.c).
 * The tab on screen has its document in app.view; the others keep theirs
 * ("parked"), so switching back is instant. */

#include <SDL3/SDL.h>
#include <stdbool.h>
#include "document.h"

/* A place in the back / forward history: a file and how far down it was
 * scrolled. */
typedef struct HistoryEntry {
    char *path;
    float scroll;        /* pixels at zoom 1 */
} HistoryEntry;

#define HISTORY_MAX 64

typedef struct Tab {
    Uint32 id;           /* tags the documents loaded for it */
    char *path;          /* NULL: an empty tab (nothing opened yet) */
    Document *doc;       /* parked document; NULL while on screen or not loaded yet */
    bool requested;      /* a load from disk was started */
    float scroll;        /* where it was scrolled, pixels at zoom 1 */
    /* Back / forward (Alt+Left / Alt+Right, mouse side buttons). */
    HistoryEntry back[HISTORY_MAX], forward[HISTORY_MAX];
    int back_count, forward_count;
    /* Applied to the next document of this tab that is not the one on
     * screen: an anchor from "other.md#heading", or the scroll position to
     * return to. */
    char *pending_anchor;
    float pending_scroll;    /* < 0: none */
} Tab;

typedef struct Tabs {
    Tab **v;
    int count, cap;
    int active;              /* the tab on screen */
    Uint32 next_id;
    bool preloaded;          /* the other command-line files were queued */
} Tabs;

Tab *tab_new(const char *path);
void tab_free(Tab *t);
Tab *tab_current(void);
/* The tab that has this file open, -1 if none. */
int tab_find(const char *path);
/* Puts tab i on screen. tell_nvim: Neovim switches to the tab's file too
 * (not when Neovim itself went there). */
void tab_activate(int i, bool tell_nvim);
/* step tabs to the right (negative: left), wrapping around. */
void tab_next(int step);
void tab_move(int from, int to);
/* Ctrl+W, Ctrl+F4, the tab's close button, a middle click on it. */
void tab_close(int i);
/* Opening files (command line, Ctrl+O, drag and drop, Ctrl+click): each
 * in a tab of its own; a file already open just has its tab shown. */
void tab_open(const char *path, bool activate, const char *anchor);
/* A file in the tab on screen (through Neovim when it runs). */
void tab_open_file(const char *path);
/* The file changed on disk since this document was read from it. */
bool tab_changed_since(const Tab *t, const Document *doc);

#endif
