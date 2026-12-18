/* What the shortcuts and the title bar buttons do. */
#include "actions.h"
#include "app.h"
#include "clipboard.h"
#include "editpane.h"
#include "help.h"
#include "loader.h"
#include "navigate.h"
#include "search.h"
#include "notepad.h"
#include "overlays.h"
#include "paths.h"

/* Ctrl+C: rich text (HTML, plus plain text for apps without formatting).
 * Ctrl+Shift+C: plain text only. */
void action_copy_selection(bool rich)
{
    char *text = view_selection_text(&app.view);
    if (!text || !text[0]) {
        SDL_free(text);
        toast_show("Nothing selected");
        return;
    }
    size_t chars = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if ((*p & 0xC0) != 0x80) ++chars;
    }
    bool ok;
    char *html = rich ? view_selection_html(&app.view) : NULL;
    if (html) ok = clipboard_set_rich(app.window, html, text);
    else ok = SDL_SetClipboardText(text);
    char msg[128];
    if (ok) {
        SDL_snprintf(msg, sizeof msg, "Copied %zu character%s%s", chars, chars == 1 ? "" : "s",
                     html ? " as rich text" : " as plain text");
    } else {
        SDL_snprintf(msg, sizeof msg, "Could not copy: %s", SDL_GetError());
    }
    toast_show(msg);
    SDL_free(html);
    SDL_free(text);
}

/* The copy button of a code block: its raw code as plain text. */
void action_copy_code_block(int item)
{
    char *text = view_code_text(&app.view, item);
    if (!text) return;
    size_t lines = text[0] ? 1 : 0;
    for (const char *p = text; *p; ++p) lines += *p == '\n';
    char msg[128];
    if (SDL_SetClipboardText(text)) {
        SDL_snprintf(msg, sizeof msg, "Copied code block (%zu line%s)", lines, lines == 1 ? "" : "s");
        view_set_copied(&app.view, item);
    } else {
        SDL_snprintf(msg, sizeof msg, "Could not copy: %s", SDL_GetError());
    }
    toast_show(msg);
    SDL_free(text);
    app.dirty = true;
}

/* F8 or the sun / moon button: the other theme. mdv keeps it (also after
 * a restart) and stops following Windows, until a switch lands on the
 * theme Windows uses: then it follows Windows again. */
void action_toggle_theme(void)
{
    if (!app.fonts_ok) return;
    const SDL_SystemTheme sys = SDL_GetSystemTheme();
    app_set_dark(!app.dark);
    app.theme_forced = sys == SDL_SYSTEM_THEME_UNKNOWN || app.dark != (sys == SDL_SYSTEM_THEME_DARK);
    app.theme_changed = true;
    if (app.theme_forced) toast_show(app.dark ? "Dark theme" : "Light theme");
    else toast_show(app.dark ? "Dark theme (follows Windows)" : "Light theme (follows Windows)");
}

/* Sans-serif / serif body text: --serif, F7, or the "Aa" button. */
void action_toggle_serif(void)
{
    if (!app.fonts_ok) return;
    app.font_changed = true;
    view_set_serif(&app.view, !app.view.serif);
    toast_show(app.view.serif ? "Serif font (Source Serif 4)" : "Sans-serif font (Open Sans)");
    app.dirty = true;
}

/* F2 */
void action_copy_path(void)
{
    const char *p = app_current_path();
    if (!p) {
        toast_show("No file is open");
        return;
    }
    char *abs = path_absolute(p);
    char msg[160];
    if (abs && SDL_SetClipboardText(abs)) SDL_snprintf(msg, sizeof msg, "Copied the path of %s", path_base_name(abs));
    else SDL_snprintf(msg, sizeof msg, "Could not copy: %s", SDL_GetError());
    toast_show(msg);
    SDL_free(abs);
}

/* F5: through Neovim when it has the file (it keeps unsaved edits safe),
 * otherwise straight from disk; the scroll position is kept. */
void action_reload(void)
{
    if (app.np_ok && notepad_file()) {
        char msg[200];
        if (notepad_modified()) {
            toast_show("The editor has unsaved changes (Ctrl+S saves them)");
        } else if (notepad_reload()) {
            editpane_notepad_preview();
            SDL_snprintf(msg, sizeof msg, "Reloaded %s", path_base_name(notepad_file()));
            toast_show(msg);
        }
        return;
    }
    if (app.nvim_ok && app.nvim.attached) {
        nvim_reload(&app.nvim);
        return;
    }
    const char *p = app_current_path();
    if (!p) {
        toast_show("No file to reload");
        return;
    }
    loader_load_tab(tab_current());
    char msg[160];
    SDL_snprintf(msg, sizeof msg, "Reloaded %s", path_base_name(p));
    toast_show(msg);
}

/* Preview zoom, 50% to 300% in steps of 10%. */
void action_set_zoom(float zoom)
{
    zoom = SDL_clamp(SDL_roundf(zoom * 10.0f) / 10.0f, 0.5f, 3.0f);
    char msg[32];
    SDL_snprintf(msg, sizeof msg, "Zoom %d%%", (int)SDL_lroundf(zoom * 100.0f));
    toast_show(msg);
    if (zoom == app.zoom) return;
    app.zoom = zoom;
    app_relayout();
}

/* Ctrl+Shift+= / Ctrl+Shift+-: the preview's base text size, 10 to 32 px
 * in steps of 1 (saved); zoom multiplies it. */
void action_set_text_size(float px)
{
    const bool changed = view_set_body_px(&app.view, px);
    char msg[48];
    SDL_snprintf(msg, sizeof msg, "Text size %d px", (int)app.view.body_px);
    toast_show(msg);
    if (changed) app_relayout();
}

void action_toggle_outline(void)
{
    app.outline.visible = !app.outline.visible;
    app_relayout();
}

static void SDLCALL open_dialog_done(void *userdata, const char *const *files, int filter)
{
    (void)userdata;
    (void)filter;
    if (!files) return;
    /* Called on another thread on some platforms: hand over via events,
     * one per file; the first one picked becomes the tab on screen. */
    for (int i = 0; files[i]; ++i) {
        SDL_Event ev;
        SDL_zero(ev);
        char *copy = SDL_strdup(files[i]);
        ev.user.type = app.wake_event;
        ev.user.code = WAKE_OPEN_FILE;
        ev.user.data1 = copy;
        ev.user.data2 = (void *)(intptr_t)(i == 0);
        if (!SDL_PushEvent(&ev)) SDL_free(copy);
    }
}

void action_open_dialog(void)
{
    static const SDL_DialogFileFilter filters[] = {
        {"Markdown", "md;markdown;mdown;mkd;mkdn;txt"},
        {"All files", "*"},
    };
    /* Several files can be picked: each opens in a tab of its own. */
    SDL_ShowOpenFileDialog(open_dialog_done, NULL, app.window, filters, 2, NULL, true);
}

static void SDLCALL save_dialog_done(void *userdata, const char *const *files, int filter)
{
    (void)userdata;
    (void)filter;
    if (!files || !files[0]) return;
    SDL_Event ev;
    SDL_zero(ev);
    char *copy = SDL_strdup(files[0]);
    ev.user.type = app.wake_event;
    ev.user.code = WAKE_SAVE_PNG;
    ev.user.data1 = copy;
    if (!SDL_PushEvent(&ev)) SDL_free(copy);
}

/* F12: asks where to save, then app_save_png() does the work. */
void action_save_png_dialog(void)
{
    if (!app.fonts_ok || !app.view.doc || app.view.doc->error || app.view.doc->block_count == 0) {
        toast_show("Nothing to render");
        return;
    }
    static const SDL_DialogFileFilter filters[] = {{"PNG image", "png"}};
    char *def = NULL;
    const char *p = app_current_path();
    if (p) {
        char *abs = path_absolute(p);
        if (abs) {
            char *dot = SDL_strrchr(abs, '.');
            if (dot && dot > path_base_name(abs)) *dot = 0;
            SDL_asprintf(&def, "%s.png", abs);
            SDL_free(abs);
        }
    }
    SDL_ShowSaveFileDialog(save_dialog_done, NULL, app.window, filters, 1, def);
    SDL_free(def);
}

bool action_run(Action a, int arg)
{
    switch (a) {
    case ACT_HELP: help_toggle(); return true;
    case ACT_COPY_PATH: action_copy_path(); return true;
    case ACT_RELOAD: action_reload(); return true;
    case ACT_TOGGLE_SERIF: action_toggle_serif(); return true;
    case ACT_TOGGLE_THEME: action_toggle_theme(); return true;
    case ACT_SAVE_PNG: action_save_png_dialog(); return true;
    case ACT_QUIT: app_request_quit(); return true;
    case ACT_OPEN: action_open_dialog(); return true;
    case ACT_SEARCH: search_begin(false); return true; /* find, as everywhere on Windows (also / and ?) */
    case ACT_SEARCH_NEXT: search_next(false); return true;
    case ACT_SEARCH_PREV: search_next(true); return true;
    case ACT_ZOOM_IN: action_set_zoom(app.zoom + 0.1f); return true;
    case ACT_ZOOM_OUT: action_set_zoom(app.zoom - 0.1f); return true;
    case ACT_ZOOM_RESET: action_set_zoom(1.0f); return true;
    case ACT_TEXT_BIGGER: action_set_text_size(app.view.body_px + 1.0f); return true;
    case ACT_TEXT_SMALLER: action_set_text_size(app.view.body_px - 1.0f); return true;
    case ACT_TEXT_RESET: action_set_text_size(VIEW_BODY_PX_DEFAULT); return true;
    case ACT_SELECT_ALL:
        view_select_all(&app.view);
        app.dirty = true;
        return true;
    case ACT_COPY_RICH: action_copy_selection(true); return true;
    case ACT_COPY_PLAIN: action_copy_selection(false); return true;
    case ACT_TOGGLE_SPLIT: app_set_layout(LAYOUT_VIEWER); return true; /* off = viewer only */
    case ACT_TOGGLE_EDITOR_ONLY: app_set_layout(LAYOUT_EDITOR); return true;
    case ACT_TOGGLE_ORIENTATION:
        app.vertical = !app.vertical;
        app_relayout();
        return true;
    case ACT_SWAP_SIDES:
        app.editor_second = !app.editor_second;
        app_relayout();
        return true;
    case ACT_SWITCH_FOCUS:
        app.focus = app.focus == PANE_EDITOR ? PANE_VIEWER : PANE_EDITOR;
        app_relayout();
        return true;
    case ACT_TOGGLE_OUTLINE: action_toggle_outline(); return true;
    case ACT_BACK: nav_history(false); return true;
    case ACT_FORWARD: nav_history(true); return true;
    case ACT_TAB_NEXT: tab_next(1); return true;
    case ACT_TAB_PREV: tab_next(-1); return true;
    case ACT_TAB_MOVE_LEFT:
    case ACT_TAB_MOVE_RIGHT: {
        const int to = app.tabs.active + (a == ACT_TAB_MOVE_RIGHT ? 1 : -1);
        tab_move(app.tabs.active, SDL_clamp(to, 0, app.tabs.count - 1));
        return true;
    }
    case ACT_TAB_CLOSE: tab_close(app.tabs.active); return true;
    case ACT_TAB_GOTO:
        tab_activate(arg < 0 ? app.tabs.count - 1 : SDL_min(arg, app.tabs.count - 1), true);
        return true;
    case ACT_NOTEPAD_SAVE: editpane_notepad_save(); return true;
    case ACT_NONE:
    case ACT_COUNT:
        break;
    }
    return false;
}
