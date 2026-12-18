#ifndef MDV_APP_H
#define MDV_APP_H

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "editor.h"
#include "nvim.h"
#include "outline.h"
#include "tabs.h"
#include "view.h"

#define APP_NAME "mdv"

typedef enum Layout {
    LAYOUT_SPLIT,        /* editor + viewer */
    LAYOUT_VIEWER,       /* viewer only (split disabled) */
    LAYOUT_EDITOR,       /* editor only */
} Layout;

typedef enum Pane { PANE_EDITOR, PANE_VIEWER } Pane;

/* A place in the back / forward history: a file and how far down it was
 * scrolled. */
typedef struct HistoryEntry {
    char *path;
    float scroll;        /* pixels at zoom 1 */
} HistoryEntry;

#define HISTORY_MAX 64

/* One open file. The tab on screen has its document in App.view; the
 * others keep theirs here ("parked"), so switching back is instant. */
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

typedef struct App {
    SDL_Window *window;
    SDL_Renderer *renderer;
    TTF_TextEngine *engine;
    View view;
    Editor editor;
    Nvim nvim;
    bool force_notepad;  /* --notepad: Windows Notepad is the editor, never Neovim */
    bool nvim_started;   /* Neovim is launched on first use of the editor */
    bool nvim_starting;  /* launched, not yet waited for */
    bool np_ok;          /* the Notepad pane (notepad.c) is the editor */
    bool nvim_ok;        /* started and running */

    SDL_Thread *font_thread;
    bool fonts_ok;

    /* Documents finished by worker threads, not yet taken by the main
     * thread: a list through Document.next_loaded, newest first, pushed
     * and taken atomically. */
    void *loaded_doc;
    SDL_AtomicInt loads_pending;
    Uint32 wake_event;

    /* Live preview: at most one parse of editor text in flight. */
    bool preview_parsing;
    char *preview_pending_text;
    size_t preview_pending_len;
    char *preview_pending_name;

    Layout layout;
    bool vertical;       /* true: side by side, false: stacked */
    bool editor_second;  /* editor on the right / bottom instead of left / top */
    Pane focus;
    SDL_FRect editor_rect, viewer_rect;
    SDL_FRect outline_rect;  /* outline panel, left of the preview (Ctrl+Shift+T) */
    Outline outline;
    float zoom;              /* preview zoom, 1.0 = 100% (Ctrl+wheel, Ctrl+= / - / 0) */
    float zoom_wheel;        /* fractional Ctrl+wheel steps (touchpad pinch) */

    /* Tabs: one per open file, at least one (possibly empty). */
    Tab **tabs;
    int tab_count, tab_cap;
    int active;              /* the tab on screen */
    Uint32 next_tab_id;
    TabBar tabbar;           /* the strip under the title bar (2+ tabs) */
    SDL_FRect tabbar_rect;
    int tab_drag;            /* tab being dragged to a new place, -1 = none */
    bool preloaded;          /* the other command-line files were queued */
    int drop_count;          /* files of the current drag and drop so far */
    /* Neovim was told to edit this file (tab switch, link): its buffer
     * texts for other files are stale until one for this file arrives. */
    char *nvim_expect;
    Uint64 nvim_expect_at;
    bool mouse_down_editor;

    /* Scroll sync. The editor reports its top line (mdv_scroll); scrolling
     * the viewer sends one back. The echo of a line mdv sent is ignored. */
    bool viewer_scrolled;
    int sent_top;
    Uint64 sent_at;

    /* Viewer text selection by mouse. */
    bool selecting;      /* left button went down in the viewer */
    bool sel_dragged;    /* moved far enough to count as a drag */
    float press_x, press_y;

    /* Middle-click autoscroll, like a browser: the preview scrolls at a
     * speed set by how far the mouse is above / below the origin mark. */
    bool autoscroll;
    bool autoscroll_held;  /* the middle button is still down since it began */
    bool autoscroll_dragged; /* ... and the mouse left the dead zone meanwhile */
    float autoscroll_x, autoscroll_y; /* origin, window pixels */
    Uint64 autoscroll_start, autoscroll_tick; /* SDL_GetTicksNS() */

    /* Short status message ("Copied ...") drawn over the viewer. */
    char toast[160];
    Uint64 toast_until;  /* SDL_GetTicks() deadline */

    /* Target of the link under the mouse, shown in the preview's bottom
     * corner like a browser's status bubble; "" = none. */
    char hover_url[1024];

    bool show_help;      /* F1 overlay */
    float help_scroll;   /* its body's scroll offset in px (small windows) */
    float help_max;      /* largest help_scroll, set when it is drawn */
    char title[1024];    /* full path of the document, shown in the title bar */

    /* Preview search: "/" or "?" then text, Enter / Esc; n / N repeat. */
    bool searching;
    bool search_back, search_found;
    int search_index, search_total; /* "3 of 12" for the current match */
    char search[256];
    char last_search[256];
    bool last_search_back;
    SelPos search_origin;
    float search_scroll0;
    bool dark;
    bool theme_forced;        /* --light / --dark: ignore the system theme */
    bool theme_changed;       /* F8 / the theme button was used: save the theme */
    bool font_changed;        /* F7 / the Aa button was used: save the font */
    /* The window's place when last neither maximized nor minimized, and
     * whether it is maximized: saved when mdv closes. */
    int win_x, win_y, win_w, win_h;
    bool win_known;
    bool dirty;
    bool sweep_images;   /* the open documents changed: free unused images */
    bool quitting;
} App;

#endif
