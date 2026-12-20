#ifndef MDV_APP_H
#define MDV_APP_H

/* The application: one window, the preview (view.c), the editor pane
 * (Neovim or Notepad) and the parts around them. The state is the global
 * `app`; the app-level modules below share it:
 *
 *   app.c       startup, event loop, pane layout, drawing a frame, settings
 *   input.c     keyboard and mouse: routes each event (keymap.c says which
 *               key does what)
 *   actions.c   what the shortcuts and title bar buttons do
 *   tabs.c      the open files, one tab each
 *   loader.c    worker threads that read and parse documents
 *   editpane.c  the editor pane: Neovim / Notepad, scroll sync
 *   navigate.c  following links, anchors, back / forward
 *   search.c    preview search (/ ? Ctrl+F, n N)
 *   help.c      the F1 overlay
 *   overlays.c  toast, link status bubble, tooltips
 *
 * Modules below them (view, document, fonts, chrome, tabbar, outline, ...)
 * do not know about `app`; they get what they need as arguments. */

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "autoscroll.h"
#include "editor.h"
#include "help.h"
#include "loader.h"
#include "nvim.h"
#include "outline.h"
#include "overlays.h"
#include "search.h"
#include "tabbar.h"
#include "tabs.h"
#include "view.h"

#define APP_NAME "mdv"

typedef enum Layout {
    LAYOUT_SPLIT,        /* editor + viewer */
    LAYOUT_VIEWER,       /* viewer only (split disabled) */
    LAYOUT_EDITOR,       /* editor only */
} Layout;

typedef enum Pane { PANE_EDITOR, PANE_VIEWER } Pane;

/* wake_event user codes (the user.code of an SDL event of type
 * app.wake_event). Code 0 is a plain wake-up; NOTEPAD_EVENT_CODE and
 * WATCH_EVENT_CODE come from notepad.h and watch.h. */
enum {
    WAKE_OPEN_FILE = 1,  /* data1: a file picked in the open dialog (SDL_free), data2: show it */
    WAKE_SAVE_PNG = 2,   /* data1: where F12 saves the picture (SDL_free) */
    WAKE_REDRAW = 3,     /* the title bar changed its look, a tooltip is due */
};

/* The editor pane's bookkeeping (editpane.c). */
typedef struct EditSync {
    bool force_notepad;  /* --notepad: the Notepad pane is the editor, never Neovim */
    bool nvim_started;   /* Neovim is launched on first use of the editor */
    bool nvim_starting;  /* launched, not yet waited for */
    /* Neovim was told to edit this file (tab switch, link): its buffer
     * texts for other files are stale until one for this file arrives. */
    char *expect;
    Uint64 expect_at;
    /* Scroll sync. The editor reports its top line (mdv_scroll); scrolling
     * the viewer sends one back. The echo of a line mdv sent is ignored. */
    int sent_top;
    Uint64 sent_at;
} EditSync;

/* Mouse gestures in progress (input.c). */
typedef struct MouseState {
    bool selecting;      /* left button went down in the viewer */
    bool dragged;        /* moved far enough to count as a drag */
    float press_x, press_y;
    bool in_editor;      /* the button went down in the editor pane */
    int tab_drag;        /* tab being dragged to a new place, -1 = none */
} MouseState;

typedef struct App {
    SDL_Window *window;
    SDL_Renderer *renderer;
    TTF_TextEngine *engine;
    Uint32 wake_event;   /* worker threads, timers and dialogs wake the main loop with it */
    bool fonts_ok;       /* the fonts loaded; nothing draws text before */
    bool window_shown;   /* the first frame is drawn before the window is shown */
    bool vsync;          /* on once the first full page is up (no waits before it) */

    View view;           /* the preview */
    Outline outline;     /* outline panel, left of the preview (Ctrl+Shift+T) */
    Editor editor;       /* draws Neovim's grid */
    Nvim nvim;
    bool nvim_ok;        /* Neovim started and running */
    bool np_ok;          /* the Notepad pane (notepad.c) is the editor */
    EditSync edit;

    Loader loader;
    Tabs tabs;           /* one per open file, at least one (possibly empty) */
    TabBar tabbar;       /* the strip under the title bar (2+ tabs) */
    int drop_count;      /* files of the current drag and drop so far */

    Layout layout;
    bool vertical;       /* true: side by side, false: stacked */
    bool editor_second;  /* editor on the right / bottom instead of left / top */
    Pane focus;
    SDL_FRect editor_rect, viewer_rect, outline_rect, tabbar_rect;
    float zoom;          /* preview zoom, 1.0 = 100% (Ctrl+wheel, Ctrl+= / - / 0) */
    float zoom_wheel;    /* fractional Ctrl+wheel steps (touchpad pinch) */
    bool viewer_scrolled; /* the preview moved: tell the editor (editpane_sync_to_viewer) */

    MouseState mouse;
    Autoscroll autoscroll; /* middle-click scrolling in the preview */
    Toast toast;
    /* Target of the link under the mouse, shown in the preview's bottom
     * corner like a browser's status bubble; "" = none. */
    char hover_url[1024];
    Help help;           /* F1 overlay */
    Search search;
    char title[1024];    /* full path of the document, shown in the title bar */

    bool dark;
    bool theme_forced;   /* --light / --dark: ignore the system theme */
    bool theme_changed;  /* F8 / the theme button was used: save the theme */
    bool font_changed;   /* F7 / the Aa button was used: save the font */
    /* The window's place when last neither maximized nor minimized, and
     * whether it is maximized: saved when mdv closes. */
    int win_x, win_y, win_w, win_h;
    bool win_known;

    bool dirty;          /* draw a frame once the events are handled */
    bool sweep_images;   /* the open documents changed: free unused images */
    bool quitting;

    /* How the main loop waits for the next event: SDL_WaitEvent unless a
     * test (tests/app) puts its own in before calling app_main. */
    bool (*wait_event)(SDL_Event *e);
} App;

extern App app;

/* Runs mdv: command line, window, event loop. Returns the exit code. */
int app_main(int argc, char **argv);

/* Wakes the main loop (from any thread). */
void app_wake(void);
/* A title bar button changed its look (from the window procedure). */
void app_chrome_changed(void);

float app_scale(void);           /* display scale of the window */
bool app_editor_visible(void);
bool app_viewer_visible(void);
/* Places the panes for the window size and layout, and lays out the preview. */
void app_relayout(void);
void app_set_layout(Layout layout);
/* The title bar and the window title show the file on screen. */
void app_update_title(void);
/* The open file's path as mdv knows it (may be relative), or NULL. */
const char *app_current_path(void);
/* The preview's scroll position without zoom and display scale, so it
 * means the same place after either changes. */
float app_unscaled_scroll(void);
/* Light / dark (the system theme, --light / --dark, or F8). */
void app_set_dark(bool dark);
/* Auto-reload: the watched file changed. */
void app_file_changed_on_disk(const char *path);
void app_save_png(const char *chosen);
void app_request_quit(void);
/* The window moved or was resized: its normal place, saved at exit. */
void app_remember_window_place(void);

/* Mouse coordinates are in window points; layout is in pixels. */
void app_to_pixels(float *x, float *y);
bool app_in_rect(const SDL_FRect *r, float x, float y);

#endif
