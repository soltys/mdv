#ifndef MDV_CHROME_H
#define MDV_CHROME_H

/* The window's own title bar ("chrome"), drawn by mdv in the theme's
 * colours instead of the generic Windows caption.
 *
 * Windows keeps doing the window management: the window stays a normal
 * captioned, resizable window, mdv only moves the client area up over the
 * system caption (WM_NCCALCSIZE) and tells Windows what is under the mouse
 * (WM_NCHITTEST). So dragging, Aero Snap, double-click to maximize, the
 * system menu, the Windows 11 Snap Layouts flyout on the maximize button,
 * rounded corners, the shadow and the resize borders all stay native.
 *
 * On other platforms (the Linux sanity build) the system title bar stays
 * and chrome_height() is 0. */

#include <stdbool.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "theme.h"

/* mdv's own buttons in the title bar. */
enum {
    CHROME_TOOL_NONE,
    CHROME_TOOL_COPY, /* after the title: copy the file's full path (F2) */
    CHROME_TOOL_FONT, /* "Aa" left of minimize: sans-serif / serif (F7) */
    CHROME_TOOL_THEME, /* sun / moon left of "Aa": light / dark theme (F8) */
    CHROME_TOOL_OPEN, /* "+" left of the theme button: open files in new tabs
                         (Ctrl+O); only while one file is open (the tab strip
                         has its own) */
    CHROME_TOOL_COUNT
};

/* Takes over the title bar of a (still hidden) window. changed() is called
 * on the main thread, from inside the window procedure, when the bar must
 * be redrawn (a button hovered or pressed); it should only post an event. */
void chrome_init(SDL_Window *window, bool dark, void (*changed)(void));

/* Windows: the window's normal (restored) place, in Windows' own terms
 * (GetWindowPlacement), and whether it is maximized; the round trip with
 * chrome_set_place is exact, frame included, and Windows moves a place
 * that is no longer on any screen back onto one. False elsewhere. */
bool chrome_get_place(int rect[4], bool *maximized);
/* Sets the normal place of the still hidden window (it stays hidden). */
bool chrome_set_place(const int rect[4]);

/* Height of the bar in pixels, at the window's current DPI; 0 when the
 * window has no custom title bar (other platforms, fullscreen). */
float chrome_height(void);

/* Light / dark window frame (border, shadow, system menu). */
void chrome_set_dark(bool dark);

/* Draws the bar across the top of the window, height pixels tall. title is
 * the document name (or NULL); active is whether the window has focus;
 * show_open adds the "+" button; dark picks the theme button's icon. */
void chrome_draw(SDL_Renderer *r, TTF_TextEngine *engine, const Theme *th, const char *title,
                 bool serif, bool dark, bool show_open, bool active, float width, float height, float scale);

/* mdv's own buttons in the bar: the one at client pixel (x, y), and which
 * one looks hovered (chrome_set_tool_hover returns true when that changed). */
int chrome_tool_at(float x, float y);
bool chrome_set_tool_hover(int tool);

/* Text of the tooltip for what the mouse is on in the bar, and the
 * button's rect (client pixels) to place it by; NULL when none. */
const char *chrome_tooltip(bool serif, bool dark, SDL_FRect *anchor);

#endif
