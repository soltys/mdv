/* The editor pane: Neovim or the Notepad pane, and keeping it and the
 * preview on the same place. */
#include "editpane.h"
#include "app.h"
#include "loader.h"
#include "notepad.h"
#include "overlays.h"
#include "paths.h"
#include "timing.h"

/* Neovim was asked to edit path: until its buffer text for that file
 * arrives, texts for other files are from before and must not be shown. */
void editpane_nvim_edit(const char *path)
{
    char *p = SDL_strdup(path);
    SDL_free(app.edit.expect);
    app.edit.expect = p;
    app.edit.expect_at = SDL_GetTicks();
    nvim_edit_file(&app.nvim, path);
}

/* Editor -> preview: the same top line, or the end when the editor shows
 * the end of the file (the preview is taller, a top line alone would leave
 * the last part off screen). */
void editpane_follow(void)
{
    if (app.nvim.at_end) view_scroll_to_end(&app.view);
    else view_scroll_to_line(&app.view, app.nvim.top_line);
}

void editpane_pump_nvim(void)
{
    Nvim *nv = &app.nvim;
    if (!app.nvim_ok) return;
    if (nvim_process(nv)) {
        if (nv->flushed) {
            nv->flushed = false;
            app.dirty = true;
#if MDV_TIMING
            static bool first_flush = true;
            if (first_flush) TIMING_EVENT("Neovim first redraw received");
            first_flush = false;
#endif
        }
        if (nv->text_changed) nvim_request_text(nv);
        if (nv->buf_ready) {
            nv->buf_ready = false;
            loader_parse_preview(nv->buf_name, nv->buf_text, nv->buf_text_len);
            nv->buf_name = nv->buf_text = NULL;
        }
        if (nv->notice[0]) {
            toast_show_ms(nv->notice, 2000);
            nv->notice[0] = 0;
        }
        if (nv->scrolled) {
            nv->scrolled = false;
            /* Skip the echo of a scroll mdv itself asked for. */
            bool echo = nv->top_line == app.edit.sent_top ||
                        SDL_GetTicks() - app.edit.sent_at < 250;
            if (app_viewer_visible() && !echo) {
                editpane_follow();
                app.dirty = true;
            }
        }
    }
}

static const char *special_key_name(SDL_Keycode key)
{
    switch (key) {
    case SDLK_RETURN: case SDLK_KP_ENTER: return "CR";
    case SDLK_ESCAPE:    return "Esc";
    case SDLK_BACKSPACE: return "BS";
    case SDLK_TAB:       return "Tab";
    case SDLK_DELETE:    return "Del";
    case SDLK_INSERT:    return "Insert";
    case SDLK_UP:        return "Up";
    case SDLK_DOWN:      return "Down";
    case SDLK_LEFT:      return "Left";
    case SDLK_RIGHT:     return "Right";
    case SDLK_HOME:      return "Home";
    case SDLK_END:       return "End";
    case SDLK_PAGEUP:    return "PageUp";
    case SDLK_PAGEDOWN:  return "PageDown";
    case SDLK_F1: return "F1";   case SDLK_F2: return "F2";   case SDLK_F3: return "F3";
    case SDLK_F4: return "F4";   case SDLK_F5: return "F5";   case SDLK_F6: return "F6";
    case SDLK_F7: return "F7";   case SDLK_F8: return "F8";   case SDLK_F9: return "F9";
    case SDLK_F10: return "F10"; case SDLK_F11: return "F11"; case SDLK_F12: return "F12";
    default: return NULL;
    }
}

/* Key presses that do not produce SDL text input: special keys and
 * Ctrl/Alt chords. Plain text (including AltGr characters such as Polish
 * ą ś ó) arrives through SDL_EVENT_TEXT_INPUT instead. */
void editpane_key(const SDL_KeyboardEvent *k)
{
    const bool altgr = (k->mod & SDL_KMOD_RALT) != 0;
    const bool ctrl = (k->mod & SDL_KMOD_CTRL) != 0 && !altgr;
    const bool alt = (k->mod & SDL_KMOD_LALT) != 0;
    const bool shift = (k->mod & SDL_KMOD_SHIFT) != 0;

    char mods[16] = "";
    if (ctrl) SDL_strlcat(mods, "C-", sizeof(mods));
    if (alt) SDL_strlcat(mods, "A-", sizeof(mods));

    char keys[48];
    const char *name = special_key_name(k->key);
    if (name) {
        SDL_snprintf(keys, sizeof(keys), "<%s%s%s>", shift ? "S-" : "", mods, name);
        nvim_input(&app.nvim, keys);
        return;
    }
    if (!(ctrl || alt)) return; /* text input handles it */

    SDL_Keycode key = k->key;
    if (key == SDLK_SPACE) {
        SDL_snprintf(keys, sizeof(keys), "<%sSpace>", mods);
    } else if (key >= 0x21 && key < 0x7f) {
        char ch = (char)key;
        if (shift && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        if (ch == '<') SDL_snprintf(keys, sizeof(keys), "<%slt>", mods);
        else if (ch == '\\') SDL_snprintf(keys, sizeof(keys), "<%sBslash>", mods);
        else SDL_snprintf(keys, sizeof(keys), "<%s%c>", mods, ch);
    } else {
        return;
    }
    nvim_input(&app.nvim, keys);
}

void editpane_text(const char *text)
{
    /* nvim_input treats "<" as the start of a key name. */
    char buf[256];
    size_t n = 0;
    for (const char *p = text; *p && n + 5 < sizeof(buf); ++p) {
        if (*p == '<') { SDL_memcpy(buf + n, "<lt>", 4); n += 4; }
        else buf[n++] = *p;
    }
    buf[n] = 0;
    nvim_input(&app.nvim, buf);
}

/* Neovim starts only when the editor is first asked for. Spawning the
 * process is quick; nvim's own startup runs while mdv keeps going, and the
 * pane fills in once it draws. */
void editpane_begin_nvim(const char *file)
{
    app.edit.nvim_started = true;
    app.edit.nvim_starting = true;
    nvim_start_async(&app.nvim, file, app.wake_event);
}

bool editpane_ensure_nvim(void)
{
    if (!app.edit.nvim_started) {
        if (!app.fonts_ok) return false;
        editpane_begin_nvim(app_current_path()); /* the tab on screen; others follow when shown */
    }
    if (!app.edit.nvim_starting) return app.nvim_ok;
    app.edit.nvim_starting = false;
    app.nvim.wake_event = app.wake_event;
    app.nvim_ok = app.fonts_ok && nvim_wait_started(&app.nvim);
    TIMING_MARK("wait for Neovim start thread");
    if (app.nvim_ok) {
        editor_init(&app.editor, app.engine, &app.nvim);
        TIMING_MARK("editor_init");
    } else if (!notepad_available()) { /* else ensure_notepad says it */
        char msg[160];
        SDL_snprintf(msg, sizeof msg, "Could not start Neovim%s%s",
                     app.nvim.error ? ": " : "", app.nvim.error ? app.nvim.error : "");
        toast_show_ms(msg, 4000);
    }
    return app.nvim_ok;
}

/* The editor's text -> the preview, as Neovim's buffer goes. */
void editpane_notepad_preview(void)
{
    const char *path = notepad_file();
    size_t len = 0;
    char *text = path ? notepad_text(&len) : NULL;
    if (text) loader_parse_preview(SDL_strdup(path), text, len);
}

/* Without Neovim (not installed, or it failed to start), or always with
 * --notepad, the editor is a Notepad-style pane in mdv's own window: a
 * Windows rich edit control (notepad.c). Created on first use. */
bool editpane_ensure_notepad(void)
{
    if (app.np_ok) return true;
    if (!notepad_available() || !app.fonts_ok) return false;
    const char *path = app_current_path();
    if (!path) {
        toast_show("Open a file to edit it");
        return false;
    }
    if (!notepad_create(app.window, app.wake_event)) {
        toast_show_ms("Could not create the editor", 4000);
        return false;
    }
    app.np_ok = true;
    notepad_set_colors(app.view.theme.bg, app.view.theme.text, app.dark);
    notepad_open_file(path);
    editpane_notepad_preview();
    if (app.nvim.too_old) {
        char msg[160];
        nvim_version_error(msg, sizeof msg, app.nvim.version);
        SDL_strlcat(msg, ": editing in the Notepad editor", sizeof msg);
        toast_show_ms(msg, 6000);
    } else if (!app.edit.force_notepad) {
        toast_show_ms("Neovim not found: editing in the Notepad editor", 4000);
    }
    return true;
}

/* Once per batch of events: the pane's place, which file it shows (the
 * tab on screen) and keyboard focus. Help (F1) is drawn by mdv and would
 * be under the pane, so the pane steps aside meanwhile. */
void editpane_sync_notepad(void)
{
    if (!app.np_ok) return;
    const bool shown = app_editor_visible() && !app.help.shown;
    notepad_set_rect(shown ? &app.editor_rect : NULL);
    const char *p = app_current_path();
    if (p && (!notepad_file() || !path_same(p, notepad_file()))) {
        notepad_open_file(p);
        editpane_notepad_preview();
    }
    notepad_focus(shown && app.focus == PANE_EDITOR);
}

void editpane_notepad_save(void)
{
    const char *p = notepad_file();
    if (!p) return;
    char msg[200];
    SDL_snprintf(msg, sizeof msg, notepad_save() ? "Saved %s" : "Could not save %s", path_base_name(p));
    toast_show(msg);
}

/* What the pane reported: focus from a click, new text, scrolling. */
void editpane_notepad_events(void)
{
    static int last_top = -1;
    static bool last_end;
    int ev = notepad_take_events();
    if (!app.np_ok) return;
    if ((ev & NOTEPAD_FOCUSED) && app_editor_visible() && app.focus != PANE_EDITOR) {
        app.focus = PANE_EDITOR;
        app.dirty = true;
    }
    if (ev & NOTEPAD_CHANGED) editpane_notepad_preview();
    if ((ev & NOTEPAD_SCROLLED) && app_editor_visible() && app_viewer_visible()) {
        bool at_end;
        int top = notepad_top_line(&at_end);
        if (top == last_top && at_end == last_end) return;
        last_top = top;
        last_end = at_end;
        if (SDL_GetTicks() - app.edit.sent_at < 250) return; /* the echo of the preview's scroll */
        if (at_end) view_scroll_to_end(&app.view);
        else view_scroll_to_line(&app.view, top);
        app.dirty = true;
    }
}

static const char *mouse_mods(void)
{
    SDL_Keymod m = SDL_GetModState();
    static char buf[8];
    buf[0] = 0;
    if (m & SDL_KMOD_CTRL) SDL_strlcat(buf, "C", sizeof(buf));
    if (m & SDL_KMOD_SHIFT) SDL_strlcat(buf, "S", sizeof(buf));
    if (m & SDL_KMOD_ALT) SDL_strlcat(buf, "A", sizeof(buf));
    return buf;
}

void editpane_mouse(const char *button, const char *action, float x, float y)
{
    int row, col;
    editor_cell_at(&app.editor, x - app.editor_rect.x, y - app.editor_rect.y, &row, &col);
    nvim_input_mouse(&app.nvim, button, action, mouse_mods(), row, col);
}

/* Viewer -> editor scroll sync, once per batch of input events. */
void editpane_sync_to_viewer(void)
{
    app.viewer_scrolled = false;
    if (app.np_ok && app_editor_visible() && app_viewer_visible()) {
        app.edit.sent_at = SDL_GetTicks();
        notepad_scroll_to_line(view_at_end(&app.view) ? 0 : view_top_line(&app.view));
        return;
    }
    if (!app_editor_visible() || !app_viewer_visible() || !app.nvim.attached) return;
    int line = view_at_end(&app.view) ? 0 : view_top_line(&app.view);
    if (line == app.edit.sent_top && (line == 0 ? app.nvim.at_end : line == app.nvim.top_line)) return;
    app.edit.sent_top = line;
    app.edit.sent_at = SDL_GetTicks();
    if (line > 0) app.nvim.top_line = line;
    app.nvim.at_end = line == 0;
    nvim_scroll_to_line(&app.nvim, line);
}

/* The Notepad pane has unsaved text: Save / Don't save / Cancel. */
static void ask_save_then_quit(void)
{
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Save"},
        {0, 2, "Don't save"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    char msg[300];
    int n = notepad_unsaved_count();
    if (n == 1 && notepad_modified()) {
        SDL_snprintf(msg, sizeof msg, "Save changes to %s?", path_base_name(notepad_file()));
    } else {
        SDL_snprintf(msg, sizeof msg, "%d files have unsaved changes. Save them?", n);
    }
    SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, app.window, APP_NAME, msg,
                              SDL_arraysize(buttons), buttons, NULL};
    int choice = 0;
    if (!SDL_ShowMessageBox(&box, &choice) || choice == 0) return;
    if (choice == 1 && !notepad_save_all()) {
        toast_show_ms("Could not save every file", 4000);
        return;
    }
    app.quitting = true;
}

bool editpane_quit_needs_confirmation(void)
{
    if (app.nvim_ok && app.nvim.attached && !nvim_has_exited(&app.nvim)) {
        /* Let Neovim decide (it refuses with unsaved changes); mdv exits when
         * nvim does. */
        if (app.layout == LAYOUT_VIEWER) {
            app.layout = LAYOUT_SPLIT;
            app.focus = PANE_EDITOR;
            app_relayout();
        }
        nvim_request_quit(&app.nvim);
        return true;
    }
    if (app.np_ok && notepad_unsaved_count() > 0) {
        ask_save_then_quit();
        return true;
    }
    return false;
}
