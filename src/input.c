/* Keyboard and mouse: which part of mdv gets each event. */
#include "input.h"
#include "actions.h"
#include "app.h"
#include "chrome.h"
#include "editpane.h"
#include "images.h"
#include "loader.h"
#include "navigate.h"
#include "notepad.h"
#include "overlays.h"
#include "timing.h"
#include "watch.h"

static void update_autoscroll_cursor(void);

/* Vim-style keys for the preview: [count]j/k, gg, [count]G, Ctrl+d/u
 * (half page), Ctrl+f/b (page). Counts are typed as digits first. */
static void viewer_key(const SDL_KeyboardEvent *k)
{
    View *v = &app.view;
    const float line = view_line_height(v);
    const float page = SDL_max(v->height - 2 * line, line);
    const bool ctrl = (k->mod & SDL_KMOD_CTRL) != 0;
    const bool shift = (k->mod & SDL_KMOD_SHIFT) != 0;
    const bool alt = (k->mod & SDL_KMOD_ALT) != 0;
    static int count;          /* pending [count] */
    static Uint64 g_pressed;   /* time of a first 'g', for "gg" */

    if (!ctrl && !alt && !shift && k->key >= SDLK_0 && k->key <= SDLK_9 &&
        (count > 0 || k->key != SDLK_0)) {
        count = SDL_min(count * 10 + (int)(k->key - SDLK_0), 1000000);
        return;
    }
    const int n = count > 0 ? count : 1;
    const bool had_count = count > 0;
    count = 0;
    if (k->key != SDLK_G || shift || ctrl) g_pressed = 0;

    switch (k->key) {
    case SDLK_UP:       view_scroll_by(v, -line); break;
    case SDLK_DOWN:     view_scroll_by(v, line); break;
    case SDLK_PAGEUP:   view_scroll_by(v, -page); break;
    case SDLK_PAGEDOWN: view_scroll_by(v, page); break;
    case SDLK_SPACE:    view_scroll_by(v, shift ? -page : page); break;
    case SDLK_HOME:     view_scroll_to(v, 0); break;
    case SDLK_END:      view_scroll_to_end(v); break;
    case SDLK_N:
        if (ctrl || alt) return;
        search_next(shift);
        return;
    case SDLK_ESCAPE: /* like Vim's :nohlsearch */
        if (ctrl || alt || shift || !v->hl_query[0]) return;
        view_set_highlight(v, NULL);
        view_select_clear(v);
        app.dirty = true;
        return;
    case SDLK_J:
        if (ctrl || alt) return;
        view_scroll_by(v, (float)n * line);
        break;
    case SDLK_K:
        if (ctrl || alt) return;
        view_scroll_by(v, -(float)n * line);
        break;
    case SDLK_D: case SDLK_U:
        if (!ctrl || shift || alt) return;
        view_scroll_by(v, (k->key == SDLK_D ? 1.0f : -1.0f) * (float)n * SDL_floorf(v->height * 0.5f));
        break;
    case SDLK_B: /* Ctrl+b: a page up (Ctrl+F is find, not vim's page down) */
        if (!ctrl || shift || alt) return;
        view_scroll_by(v, -(float)n * page);
        break;
    case SDLK_F3: /* F3 / Shift+F3: next / previous match */
        if (ctrl || alt) return;
        search_next(shift);
        return;
    case SDLK_G:
        if (ctrl || alt) return;
        if (shift) { /* G: end, or [count]G: that source line */
            if (had_count) view_scroll_to_line(v, n);
            else view_scroll_to_end(v);
        } else if (g_pressed && SDL_GetTicks() - g_pressed < 1000) {
            g_pressed = 0; /* gg: start, or [count]gg: that source line */
            if (had_count) view_scroll_to_line(v, n);
            else view_scroll_to(v, 0);
        } else {
            g_pressed = SDL_GetTicks();
            if (had_count) count = n; /* keep it for the second g */
            return;
        }
        break;
    default:            return;
    }
    app.viewer_scrolled = true;
    app.dirty = true;
}

/* App shortcuts use Ctrl+Shift so they never collide with AltGr letters
 * (AltGr = Ctrl+Alt on Windows) or with Neovim's own Ctrl mappings. */
static bool app_shortcut(const SDL_KeyboardEvent *k)
{
    const bool ctrl = (k->mod & SDL_KMOD_CTRL) != 0;
    const bool shift = (k->mod & SDL_KMOD_SHIFT) != 0;
    const bool alt = (k->mod & SDL_KMOD_ALT) != 0;
    if (!ctrl || !shift || alt) {
        if (!ctrl || shift || alt || app.focus != PANE_VIEWER) return false;
        switch (k->key) {
        case SDLK_O:
            action_open_dialog();
            return true;
        case SDLK_F: /* find, as everywhere else on Windows (also / and ?) */
            search_begin(false);
            return true;
        case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS:
            action_set_zoom(app.zoom + 0.1f);
            return true;
        case SDLK_MINUS: case SDLK_KP_MINUS:
            action_set_zoom(app.zoom - 0.1f);
            return true;
        case SDLK_0: case SDLK_KP_0:
            action_set_zoom(1.0f);
            return true;
        case SDLK_A:
            view_select_all(&app.view);
            app.dirty = true;
            return true;
        case SDLK_C:
        case SDLK_INSERT:
            action_copy_selection(true);
            return true;
        default:
            return false;
        }
    }
    switch (k->key) {
    /* The preview's base text size (zoom is the same keys without Shift). */
    case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS:
        action_set_text_size(app.view.body_px + 1.0f);
        return true;
    case SDLK_MINUS: case SDLK_KP_MINUS:
        action_set_text_size(app.view.body_px - 1.0f);
        return true;
    case SDLK_0: case SDLK_KP_0:
        action_set_text_size(VIEW_BODY_PX_DEFAULT);
        return true;
    case SDLK_T: /* outline panel on/off */
        action_toggle_outline();
        return true;
    case SDLK_C: /* copy the preview selection as plain text */
        if (app.focus != PANE_VIEWER) return false;
        action_copy_selection(false);
        return true;
    case SDLK_X: /* swap which side the editor is on */
        app.editor_second = !app.editor_second;
        app_relayout();
        return true;
    case SDLK_O: /* split orientation */
        app.vertical = !app.vertical;
        app_relayout();
        return true;
    case SDLK_S: /* split on/off (off = viewer only) */
        app_set_layout(LAYOUT_VIEWER);
        return true;
    case SDLK_E: /* editor only on/off */
        app_set_layout(LAYOUT_EDITOR);
        return true;
    case SDLK_TAB: /* move keyboard focus between panes */
        if (app_editor_visible() && app_viewer_visible()) {
            app.focus = app.focus == PANE_EDITOR ? PANE_VIEWER : PANE_EDITOR;
            app_relayout();
        }
        return true;
    case SDLK_N: /* new file / open dialog */
        action_open_dialog();
        return true;
    default:
        return false;
    }
}

void input_set_cursor(SDL_SystemCursor id)
{
    static SDL_Cursor *cursors[SDL_SYSTEM_CURSOR_COUNT];
    static int current = -1;
    if ((int)id == current) return;
    if (!cursors[id]) cursors[id] = SDL_CreateSystemCursor(id);
    SDL_SetCursor(cursors[id]);
    current = (int)id;
}

void input_set_hand_cursor(bool hand)
{
    input_set_cursor(hand ? SDL_SYSTEM_CURSOR_POINTER : SDL_SYSTEM_CURSOR_DEFAULT);
}

/* Mouse at window pixel (x, y): the copy button of the code block under it
 * and the hand cursor over links and that button. */
static void viewer_hover(float x, float y)
{
    if (app.autoscroll.active) { /* no buttons, links or URL while it scrolls */
        update_autoscroll_cursor();
        return;
    }
    bool inside = app_viewer_visible() && !app.help.shown && app_in_rect(&app.viewer_rect, x, y);
    float vx = x - app.viewer_rect.x, vy = y - app.viewer_rect.y;
    if (view_hover(&app.view, inside ? vx : -1, vy)) app.dirty = true;
    const char *url = NULL;
    size_t len = 0;
    const bool on_button = app.view.hover_button || app.view.hover_diagram || app.view.hover_toggle;
    const bool on_link = inside && !app.view.hover_scrollbar && !on_button &&
                         view_link_at(&app.view, vx, vy, &url, &len);
    input_set_hand_cursor(inside && !app.view.hover_scrollbar && (on_button || on_link));
    link_status_set(on_link ? url : NULL, on_link ? len : 0);
}

/* After scrolling, the content under a still mouse has changed. */
void input_hover_at_mouse(void)
{
    float x, y;
    SDL_GetMouseState(&x, &y);
    app_to_pixels(&x, &y);
    viewer_hover(x, y);
}

/* Ctrl+Tab and friends. Returns true when the key was a tab shortcut. */
static bool tab_shortcut(const SDL_KeyboardEvent *k)
{
    const bool ctrl = (k->mod & SDL_KMOD_CTRL) != 0;
    const bool shift = (k->mod & SDL_KMOD_SHIFT) != 0;
    const bool alt = (k->mod & SDL_KMOD_ALT) != 0;
    if (!ctrl || alt) return false;
    switch (k->key) {
    case SDLK_TAB:
        if (!shift) {
            tab_next(1);
            return true;
        }
        /* Ctrl+Shift+Tab moves the focus between the panes while both are
         * shown; with one pane it goes to the previous tab. */
        if (app_editor_visible() && app_viewer_visible()) return false;
        tab_next(-1);
        return true;
    case SDLK_PAGEDOWN:
    case SDLK_PAGEUP: {
        const int step = k->key == SDLK_PAGEDOWN ? 1 : -1;
        if (shift) tab_move(app.tabs.active, SDL_clamp(app.tabs.active + step, 0, app.tabs.count - 1));
        else tab_next(step);
        return true;
    }
    case SDLK_F4:
        if (shift) return false;
        tab_close(app.tabs.active);
        return true;
    case SDLK_W:
        if (shift || app.focus != PANE_VIEWER) return false;
        tab_close(app.tabs.active);
        return true;
    default:
        /* Ctrl+1 ... Ctrl+8: that tab, Ctrl+9: the last one. */
        if (!shift && app.focus == PANE_VIEWER && k->key >= SDLK_1 && k->key <= SDLK_9) {
            int n = (int)(k->key - SDLK_1);
            tab_activate(k->key == SDLK_9 ? app.tabs.count - 1 : SDL_min(n, app.tabs.count - 1), true);
            return true;
        }
        return false;
    }
}

static void update_autoscroll_cursor(void)
{
    input_set_cursor(autoscroll_cursor(&app.autoscroll, app.window, app_scale()));
}

/* Middle click at window pixel (x, y) in the preview. */
static bool begin_autoscroll(float x, float y)
{
    if (!autoscroll_start(&app.autoscroll, &app.view, x, y)) return false;
    view_hover(&app.view, -1, 0); /* no copy button while scrolling */
    link_status_set(NULL, 0);
    update_autoscroll_cursor();
    app.dirty = true;
    return true;
}

/* It stopped: the mark goes, and the hand comes back over a link. */
static void autoscroll_ended(void)
{
    input_set_cursor(SDL_SYSTEM_CURSOR_DEFAULT);
    app.dirty = true;
    float x, y;
    SDL_GetMouseState(&x, &y);
    app_to_pixels(&x, &y);
    viewer_hover(x, y);
}

/* Once a frame while it is on. */
void input_step_autoscroll(void)
{
    if (!app_viewer_visible() || !app.view.doc || app.help.shown) {
        autoscroll_stop(&app.autoscroll);
        autoscroll_ended();
        return;
    }
    const float dy = autoscroll_step(&app.autoscroll, app.window, app_scale());
    update_autoscroll_cursor();
    const float before = app.view.scroll;
    if (dy != 0) view_scroll_by(&app.view, dy);
    if (app.view.scroll != before) {
        app.viewer_scrolled = true;
        app.dirty = true;
    }
}

void input_draw_autoscroll(SDL_Renderer *r)
{
    autoscroll_draw(&app.autoscroll, r, &app.view.theme, app.window, app_scale());
}

bool input_event(const SDL_Event *e)
{
    if (app.autoscroll.active) {
        const bool used = autoscroll_event(&app.autoscroll, e);
        if (!app.autoscroll.active) autoscroll_ended();
        else if (e->type == SDL_EVENT_MOUSE_MOTION) update_autoscroll_cursor();
        if (used) return true;
    }
    switch (e->type) {
    case SDL_EVENT_QUIT:
        app_request_quit();
        break;
    case SDL_EVENT_KEY_DOWN:
        if (e->key.key == SDLK_F1 && !(e->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
            help_toggle();
            break;
        }
        if (app.help.shown) {
            help_key(e->key.key);
            break;
        }
        if (app.search.active) {
            search_key(&e->key);
            break;
        }
        if (!(e->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI))) {
            if (e->key.key == SDLK_F2) { action_copy_path(); break; }
            if (e->key.key == SDLK_F5) { action_reload(); break; }
            if (e->key.key == SDLK_F8) { action_toggle_theme(); break; }
            if (e->key.key == SDLK_F7) { action_toggle_serif(); break; }
            if (e->key.key == SDLK_F12) { action_save_png_dialog(); break; }
        }
        if ((e->key.mod & SDL_KMOD_LALT) && !(e->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT)) &&
            (e->key.key == SDLK_LEFT || e->key.key == SDLK_RIGHT) && app.focus == PANE_VIEWER) {
            nav_history(e->key.key == SDLK_RIGHT);
            break;
        }
        if (app.np_ok && app.focus == PANE_EDITOR && app_editor_visible() && e->key.key == SDLK_S &&
            (e->key.mod & SDL_KMOD_CTRL) && !(e->key.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT))) {
            editpane_notepad_save(); /* Ctrl+S, handed over by the Notepad pane */
            break;
        }
        if (tab_shortcut(&e->key)) break;
        if (app_shortcut(&e->key)) break;
        if ((e->key.mod & SDL_KMOD_CTRL) && !(e->key.mod & SDL_KMOD_RALT) &&
            (e->key.key == SDLK_Q) && app.focus == PANE_VIEWER) {
            app_request_quit();
            break;
        }
        if (app.focus == PANE_EDITOR && app.nvim_ok) editpane_key(&e->key);
        else if (app.focus == PANE_EDITOR && app.np_ok) break; /* the pane has its own keys */
        else viewer_key(&e->key);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (app.help.shown) break;
        if (app.search.active) {
            search_text(e->text.text);
            break;
        }
        if (app.focus == PANE_VIEWER || !app.nvim_ok) {
            if (SDL_strcmp(e->text.text, "/") == 0) search_begin(false);
            else if (SDL_strcmp(e->text.text, "?") == 0) search_begin(true);
            break;
        }
        if (app.focus == PANE_EDITOR && app.nvim_ok) editpane_text(e->text.text);
        break;
    case SDL_EVENT_MOUSE_WHEEL: {
        if (app.help.shown) {
            help_scroll_by(-e->wheel.y * 3.0f * 26.0f * app_scale());
            break;
        }
        float x = e->wheel.mouse_x, y = e->wheel.mouse_y;
        app_to_pixels(&x, &y);
        if (app.tabs.count > 1 && app_in_rect(&app.tabbar_rect, x, y)) {
            /* Many tabs: the wheel scrolls the row. */
            tabbar_scroll_by(&app.tabbar, -(e->wheel.y - e->wheel.x) * 40.0f * app_scale());
            app.dirty = true;
        } else if (app_in_rect(&app.outline_rect, x, y)) {
            outline_scroll_by(&app.outline, &app.outline_rect, -e->wheel.y * 3 * 26.0f * app_scale(),
                              app_scale());
            app.dirty = true;
        } else if ((SDL_GetModState() & SDL_KMOD_CTRL) && !(SDL_GetModState() & SDL_KMOD_RALT) &&
                   app_viewer_visible() && app_in_rect(&app.viewer_rect, x, y)) {
            /* Ctrl+wheel (and a touchpad pinch): zoom in steps of 10%. */
            app.zoom_wheel += e->wheel.y;
            int steps = (int)app.zoom_wheel;
            if (steps != 0) {
                app.zoom_wheel -= (float)steps;
                action_set_zoom(app.zoom + 0.1f * (float)steps);
            }
        } else if (app_editor_visible() && app_in_rect(&app.editor_rect, x, y)) {
            const char *dir = e->wheel.y > 0 ? "up" : "down";
            int steps = (int)SDL_ceilf(SDL_fabsf(e->wheel.y));
            for (int i = 0; i < steps && i < 10; ++i) editpane_mouse("wheel", dir, x, y);
        } else {
            /* Sideways: a horizontal wheel / touchpad swipe, or Shift+wheel,
             * scrolls the code block under the mouse. */
            const float step = 3 * view_line_height(&app.view);
            float hx = e->wheel.x;
            if (SDL_GetModState() & SDL_KMOD_SHIFT) hx = -e->wheel.y;
            float vx = x - app.viewer_rect.x, vy = y - app.viewer_rect.y;
            bool sideways = hx != 0 && (SDL_GetModState() & SDL_KMOD_SHIFT || SDL_fabsf(e->wheel.x) >= SDL_fabsf(e->wheel.y));
            if (sideways) {
                if (view_hscroll_at(&app.view, vx, vy, hx * step)) app.dirty = true;
            } else {
                view_scroll_by(&app.view, -e->wheel.y * 3 * view_line_height(&app.view));
                app.viewer_scrolled = true;
                app.dirty = true;
            }
        }
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) tooltip_hide_for_click();
        if (app.help.shown) {
            if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                app.help.shown = false;
                app.dirty = true;
            }
            break;
        }
        float x = e->button.x, y = e->button.y;
        app_to_pixels(&x, &y);
        bool down = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        const int tool = app.view.scrollbar_drag || app.mouse.selecting ? CHROME_TOOL_NONE
                                                                  : chrome_tool_at(x, y);
        if (tool != CHROME_TOOL_NONE) {
            /* mdv's buttons in the title bar: copy path (F2), theme (F8),
             * font (F7), open files (Ctrl+O). */
            if (down && e->button.button == SDL_BUTTON_LEFT) {
                if (tool == CHROME_TOOL_COPY) action_copy_path();
                else if (tool == CHROME_TOOL_OPEN) action_open_dialog();
                else if (tool == CHROME_TOOL_THEME) action_toggle_theme();
                else action_toggle_serif();
            }
            break;
        }
        if (!down && app.mouse.tab_drag >= 0) { /* a tab dragged to its new place */
            app.mouse.tab_drag = -1;
            break;
        }
        if (app.tabs.count > 1 && !app.mouse.selecting && !app.view.scrollbar_drag &&
            app_in_rect(&app.tabbar_rect, x, y)) {
            /* The tab strip: click a tab to show it (and drag it to move
             * it), its x or a middle click closes it, + opens files. */
            int tab = -1;
            const int part = tabbar_hit(&app.tabbar, x, y, &tab);
            if (down && e->button.button == SDL_BUTTON_LEFT) {
                if (part == TABPART_PLUS) {
                    action_open_dialog();
                } else if (part == TABPART_CLOSE) {
                    tab_close(tab);
                } else if (part == TABPART_TAB) {
                    tab_activate(tab, true);
                    app.mouse.tab_drag = app.tabs.active;
                }
            } else if (down && e->button.button == SDL_BUTTON_MIDDLE && tab >= 0) {
                tab_close(tab);
            }
            break;
        }
        if (e->button.button == SDL_BUTTON_X1 || e->button.button == SDL_BUTTON_X2) {
            /* The mouse's back / forward buttons. */
            if (down) nav_history(e->button.button == SDL_BUTTON_X2);
            break;
        }
        if (!app.mouse.selecting && !app.view.scrollbar_drag && app_in_rect(&app.outline_rect, x, y)) {
            if (down && e->button.button == SDL_BUTTON_LEFT) {
                int entry = outline_hit(&app.outline, &app.outline_rect, x, y, app_scale());
                if (entry >= 0) {
                    nav_remember_location();
                    nav_jump_to_block(app.outline.entries[entry].block);
                }
                if (app.focus != PANE_VIEWER) {
                    app.focus = PANE_VIEWER;
                    app_relayout();
                }
            }
            break;
        }
        float vx = x - app.viewer_rect.x, vy = y - app.viewer_rect.y;
        if (e->button.button == SDL_BUTTON_LEFT && !down && app.view.scrollbar_drag) {
            view_scrollbar_release(&app.view);
            viewer_hover(x, y);
            app.dirty = true;
            break;
        }
        if (e->button.button == SDL_BUTTON_LEFT && !down && app.mouse.selecting) {
            /* A click (no drag) on a link opens it; otherwise it just
             * clears the selection. */
            app.mouse.selecting = false;
            if (!app.mouse.dragged) {
                const char *url;
                size_t len;
                view_select_clear(&app.view);
                app.dirty = true;
                if (app_in_rect(&app.viewer_rect, x, y) && view_link_at(&app.view, vx, vy, &url, &len)) {
                    /* Ctrl+click: a Markdown file in a new tab. */
                    nav_open_link(url, len, (SDL_GetModState() & SDL_KMOD_CTRL) != 0);
                }
            }
            break;
        }
        if (down && e->button.button == SDL_BUTTON_MIDDLE && app_viewer_visible() &&
            app_in_rect(&app.viewer_rect, x, y)) {
            /* Middle click on a link: in a new tab, like a browser. */
            const char *url;
            size_t len;
            if (view_link_at(&app.view, vx, vy, &url, &len)) {
                nav_open_link(url, len, true);
                break;
            }
            /* Elsewhere: scroll by moving the mouse (autoscroll). */
            if (!app.mouse.selecting && !app.view.scrollbar_drag && begin_autoscroll(x, y)) {
                if (app.focus != PANE_VIEWER) {
                    app.focus = PANE_VIEWER;
                    app_relayout();
                }
                break;
            }
        }
        const bool left_in_viewer = down && e->button.button == SDL_BUTTON_LEFT && app_viewer_visible() &&
                                    app_in_rect(&app.viewer_rect, x, y);
        int copy_item = left_in_viewer ? view_copy_button_at(&app.view, vx, vy) : -1;
        int diagram_item = left_in_viewer && copy_item < 0 ? view_diagram_button_at(&app.view, vx, vy) : -1;
        int toggle_item = left_in_viewer && copy_item < 0 && diagram_item < 0 ? view_toggle_button_at(&app.view, vx, vy) : -1;
        if (left_in_viewer && view_scrollbar_press(&app.view, vx, vy)) {
            app.viewer_scrolled = true;
            app.dirty = true;
        } else if (copy_item >= 0) {
            action_copy_code_block(copy_item);
        } else if (diagram_item >= 0) {
            nav_open_diagram(diagram_item);
        } else if (toggle_item >= 0) {
            view_toggle_code(&app.view, toggle_item);
            view_hover(&app.view, vx, vy);
            app.dirty = true;
        } else if (down && e->button.button == SDL_BUTTON_LEFT && app_viewer_visible() &&
            app_in_rect(&app.viewer_rect, x, y)) {
            if ((SDL_GetModState() & SDL_KMOD_SHIFT) && app.view.has_sel) {
                view_select_extend(&app.view, vx, vy);
                app.mouse.dragged = true;
            } else {
                view_select_start(&app.view, vx, vy);
                app.mouse.dragged = false;
            }
            app.mouse.selecting = true;
            app.mouse.press_x = x;
            app.mouse.press_y = y;
            app.dirty = true;
        }
        if (down) {
            Pane target = app_editor_visible() && app_in_rect(&app.editor_rect, x, y) ? PANE_EDITOR : PANE_VIEWER;
            if (target != app.focus) {
                app.focus = target;
                app_relayout();
            }
            app.mouse.in_editor = target == PANE_EDITOR;
        }
        if (app.mouse.in_editor && e->button.button <= SDL_BUTTON_RIGHT) {
            const char *btn = e->button.button == SDL_BUTTON_LEFT ? "left"
                            : e->button.button == SDL_BUTTON_RIGHT ? "right" : "middle";
            editpane_mouse(btn, down ? "press" : "release", x, y);
        }
        if (!down) app.mouse.in_editor = false;
        break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        float mx = e->motion.x, my = e->motion.y;
        app_to_pixels(&mx, &my);
        const int tool = app.mouse.selecting || app.view.scrollbar_drag ? CHROME_TOOL_NONE
                                                                  : chrome_tool_at(mx, my);
        if (chrome_set_tool_hover(tool)) app.dirty = true;
        if (tool != CHROME_TOOL_NONE) {
            input_set_hand_cursor(true);
            break;
        }
        if (app.mouse.tab_drag >= 0) {
            /* Dragging a tab: it takes the place of the one under the mouse. */
            if (e->motion.state & SDL_BUTTON_LMASK) {
                const int slot = tabbar_slot_at(&app.tabbar, mx);
                if (slot >= 0 && slot != app.mouse.tab_drag) {
                    tab_move(app.mouse.tab_drag, slot);
                    app.mouse.tab_drag = slot;
                }
            } else {
                app.mouse.tab_drag = -1;
            }
            break;
        }
        const bool on_tabs = app.tabs.count > 1 && !app.mouse.selecting && !app.view.scrollbar_drag &&
                             app_in_rect(&app.tabbar_rect, mx, my);
        int hover_tab = -1;
        const int part = on_tabs ? tabbar_hit(&app.tabbar, mx, my, &hover_tab) : TABPART_NONE;
        if (tabbar_set_hover(&app.tabbar, hover_tab, part)) app.dirty = true;
        if (on_tabs) {
            input_set_hand_cursor(false);
            break;
        }
        const bool on_outline = !app.mouse.selecting && !app.view.scrollbar_drag && app_in_rect(&app.outline_rect, mx, my);
        const int entry = on_outline ? outline_hit(&app.outline, &app.outline_rect, mx, my, app_scale()) : -1;
        if (outline_set_hover(&app.outline, entry)) app.dirty = true;
        if (on_outline) {
            input_set_hand_cursor(entry >= 0);
            break;
        }
    }
        if (app.view.scrollbar_drag) {
            float x = e->motion.x, y = e->motion.y;
            app_to_pixels(&x, &y);
            view_scrollbar_drag(&app.view, y - app.viewer_rect.y);
            app.viewer_scrolled = true;
            app.dirty = true;
            break;
        }
        if (app_viewer_visible()) {
            float x = e->motion.x, y = e->motion.y;
            app_to_pixels(&x, &y);
            /* No button while dragging a selection over a block. */
            if (app.mouse.selecting && app.mouse.dragged) x = -1;
            viewer_hover(x, y);
        }
        if (app.mouse.selecting && (e->motion.state & SDL_BUTTON_LMASK)) {
            float x = e->motion.x, y = e->motion.y;
            app_to_pixels(&x, &y);
            float slop = 4 * app_scale();
            if (!app.mouse.dragged &&
                (SDL_fabsf(x - app.mouse.press_x) > slop || SDL_fabsf(y - app.mouse.press_y) > slop)) {
                app.mouse.dragged = true;
            }
            if (app.mouse.dragged) {
                /* Dragging past the top/bottom edge scrolls. */
                const SDL_FRect *vr = &app.viewer_rect;
                if (y < vr->y || y > vr->y + vr->h) {
                    view_scroll_by(&app.view, y < vr->y ? y - vr->y : y - (vr->y + vr->h));
                    app.viewer_scrolled = true;
                }
                view_select_extend(&app.view, x - vr->x, y - vr->y);
                app.dirty = true;
            }
        }
        if (app.mouse.in_editor && (e->motion.state & SDL_BUTTON_LMASK)) {
            float x = e->motion.x, y = e->motion.y;
            app_to_pixels(&x, &y);
            editpane_mouse("left", "drag", x, y);
        }
        break;
    case SDL_EVENT_DROP_BEGIN:
    case SDL_EVENT_DROP_COMPLETE:
        app.drop_count = 0;
        break;
    case SDL_EVENT_DROP_FILE:
        /* Each dropped file in its own tab; the first one is shown. */
        if (e->drop.data) tab_open(e->drop.data, app.drop_count++ == 0, NULL);
        break;
    case SDL_EVENT_WINDOW_MOVED:
    case SDL_EVENT_WINDOW_RESIZED:
        app_remember_window_place();
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        app_relayout();
        break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_FOCUS_GAINED: /* the title bar dims when inactive */
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_MAXIMIZED:    /* maximize / restore button glyph */
    case SDL_EVENT_WINDOW_RESTORED:
        app.dirty = true;
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        if (view_hover(&app.view, -1, 0)) app.dirty = true;
        if (outline_set_hover(&app.outline, -1)) app.dirty = true;
        if (chrome_set_tool_hover(CHROME_TOOL_NONE)) app.dirty = true;
        if (tabbar_set_hover(&app.tabbar, -1, TABPART_NONE)) app.dirty = true;
        link_status_set(NULL, 0);
        break;
    case SDL_EVENT_SYSTEM_THEME_CHANGED: {
        if (!app.theme_forced) app_set_dark(SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
        chrome_set_dark(app.dark); /* SDL resets the frame to the system theme */
        break;
    }
    default:
        if (e->type == app.wake_event) {
            if (e->user.code == 1 && e->user.data1) { /* file dialog result: new tabs */
                tab_open(e->user.data1, e->user.data2 != NULL, NULL);
                SDL_free(e->user.data1);
            } else if (e->user.code == 2 && e->user.data1) { /* save dialog: F12 */
                app_save_png(e->user.data1);
                SDL_free(e->user.data1);
            } else if (e->user.code == 3) { /* title bar button hovered / pressed */
                app.dirty = true;
            } else if (e->user.code == NOTEPAD_EVENT_CODE) {
                editpane_notepad_events();
            } else if (e->user.code == WATCH_EVENT_CODE && e->user.data1) {
                app_file_changed_on_disk(e->user.data1);
                SDL_free(e->user.data1);
            }
            if (app.toast.text[0] && SDL_GetTicks() >= app.toast.until) app.dirty = true;
            loader_take_documents();
            editpane_pump_nvim();
            if (app.fonts_ok && images_pump(app.renderer)) {
                TIMING_EVENT("upload decoded images to GPU");
                view_relayout(&app.view);
                TIMING_EVENT("relayout for image sizes");
                app.dirty = true;
                if (images_sweep_due()) app.sweep_images = true;
            }
            if (app.nvim_ok && nvim_has_exited(&app.nvim)) return false;
        }
        break;
    }
    return !app.quitting;
}
