/* The open files, one tab each: opening, switching, moving, closing. */
#include "tabs.h"
#include "app.h"
#include "editpane.h"
#include "loader.h"
#include "navigate.h"
#include "paths.h"
#include "watch.h"

Tab *tab_current(void)
{
    return app.tabs.v[app.tabs.active];
}

/* Opening a file in the tab on screen: through Neovim when it runs (the
 * preview follows the buffer), otherwise straight into the viewer. */
void tab_open_file(const char *path)
{
    Tab *t = tab_current();
    if (t->path != path) {
        char *p = SDL_strdup(path);
        SDL_free(t->path);
        t->path = p;
    }
    if (app.nvim_ok && app.nvim.attached) editpane_nvim_edit(t->path);
    else loader_load_tab(t);
    app.dirty = true;
}

Tab *tab_new(const char *path)
{
    Tab *t = SDL_calloc(1, sizeof(Tab));
    if (!t) return NULL;
    if (app.tabs.count == app.tabs.cap) {
        int cap = SDL_max(8, app.tabs.cap * 2);
        Tab **tabs = SDL_realloc(app.tabs.v, sizeof(Tab *) * (size_t)cap);
        if (!tabs) {
            SDL_free(t);
            return NULL;
        }
        app.tabs.v = tabs;
        app.tabs.cap = cap;
    }
    t->id = ++app.tabs.next_id;
    t->path = path ? SDL_strdup(path) : NULL;
    t->pending_scroll = -1;
    app.tabs.v[app.tabs.count++] = t;
    return t;
}

void tab_free(Tab *t)
{
    document_free(t->doc);
    history_clear(t->back, &t->back_count);
    history_clear(t->forward, &t->forward_count);
    SDL_free(t->pending_anchor);
    SDL_free(t->path);
    SDL_free(t);
}

/* The tab that has this file open, -1 if none. */
int tab_find(const char *path)
{
    for (int i = 0; i < app.tabs.count; ++i) {
        if (app.tabs.v[i]->path && path_same(app.tabs.v[i]->path, path)) return i;
    }
    return -1;
}

/* The file changed on disk since this document was read from it. */
bool tab_changed_since(const Tab *t, const Document *doc)
{
    SDL_PathInfo info;
    if (!t->path || !SDL_GetPathInfo(t->path, &info)) return doc->mtime != 0;
    return info.modify_time != doc->mtime;
}

/* Puts tab i on screen. The one that was there keeps its document and
 * scroll position. tell_nvim: Neovim switches to the tab's file too (not
 * when Neovim itself went there). */
void tab_activate(int i, bool tell_nvim)
{
    if (i < 0 || i >= app.tabs.count || i == app.tabs.active) return;
    if (app.search.active) search_end(false);
    view_select_clear(&app.view);
    view_set_highlight(&app.view, NULL);
    Tab *old = tab_current();
    old->scroll = app_unscaled_scroll();
    /* Take the document out of the view without freeing it. */
    document_free(old->doc);
    old->doc = app.view.doc;
    app.view.doc = NULL;

    app.tabs.active = i;
    Tab *t = tab_current();
    Document *doc = t->doc;
    t->doc = NULL;
    view_set_document(&app.view, doc, false);
    app.sweep_images = true;
    outline_sync(&app.outline, doc);
    if (doc && !doc->error) {
        if (t->pending_anchor || t->pending_scroll >= 0) {
            nav_apply_pending_position();
        } else {
            view_scroll_to(&app.view, t->scroll * app.view.scale);
        }
    } else if (!doc && t->scroll > 0 && t->pending_scroll < 0 && !t->pending_anchor) {
        t->pending_scroll = t->scroll; /* for when it has been read */
    }
    if (t->path) {
        watch_file(t->path, app.wake_event);
        if (app.nvim_ok && app.nvim.attached) {
            /* One Neovim, one buffer per tab: the preview follows it. */
            if (tell_nvim) editpane_nvim_edit(t->path);
        } else if (!doc || tab_changed_since(t, doc)) {
            /* Not read yet, or changed while parked: (re)read it, keeping
             * the scroll position. */
            loader_load_tab(t);
        }
    } else {
        watch_stop();
    }
    app_update_title();
    app.viewer_scrolled = true;
    app.dirty = true;
}

void tab_next(int step)
{
    if (app.tabs.count < 2) return;
    tab_activate(((app.tabs.active + step) % app.tabs.count + app.tabs.count) % app.tabs.count, true);
}

/* Ctrl+Shift+PgUp / PgDn and dragging: moves the tab on screen. */
void tab_move(int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= app.tabs.count || to >= app.tabs.count) return;
    Tab *t = app.tabs.v[from];
    if (from < to) SDL_memmove(&app.tabs.v[from], &app.tabs.v[from + 1], sizeof(Tab *) * (size_t)(to - from));
    else SDL_memmove(&app.tabs.v[to + 1], &app.tabs.v[to], sizeof(Tab *) * (size_t)(from - to));
    app.tabs.v[to] = t;
    if (app.tabs.active == from) app.tabs.active = to;
    else if (from < app.tabs.active && to >= app.tabs.active) --app.tabs.active;
    else if (from > app.tabs.active && to <= app.tabs.active) ++app.tabs.active;
    app.tabbar.shown_active = -1; /* keep it in view */
    app.dirty = true;
}

/* Ctrl+W, Ctrl+F4, the tab's close button, a middle click on it. */
void tab_close(int i)
{
    if (i < 0 || i >= app.tabs.count) return;
    Tab *t = app.tabs.v[i];
    if (app.tabs.count == 1) {
        /* The last one: back to the empty window (mdv stays open). */
        if (!t->path && !app.view.doc) return;
        if (app.search.active) search_end(false);
        view_set_document(&app.view, NULL, false);
        outline_sync(&app.outline, NULL);
        /* A fresh empty tab; a new id drops loads still under way. */
        document_free(t->doc);
        t->doc = NULL;
        history_clear(t->back, &t->back_count);
        history_clear(t->forward, &t->forward_count);
        SDL_free(t->pending_anchor);
        t->pending_anchor = NULL;
        t->pending_scroll = -1;
        SDL_free(t->path);
        t->path = NULL;
        t->requested = false;
        t->scroll = 0;
        t->id = ++app.tabs.next_id;
        watch_stop();
        app_update_title();
        tabbar_drop_texts(&app.tabbar);
        app_relayout();
        app.sweep_images = true;
        return;
    }
    char *path = t->path ? SDL_strdup(t->path) : NULL;
    if (i == app.tabs.active) tab_activate(i + 1 < app.tabs.count ? i + 1 : i - 1, true);
    SDL_memmove(&app.tabs.v[i], &app.tabs.v[i + 1], sizeof(Tab *) * (size_t)(app.tabs.count - i - 1));
    --app.tabs.count;
    if (i < app.tabs.active) --app.tabs.active;
    tab_free(t);
    /* Neovim forgets the file too, unless it has unsaved changes or
     * another tab still shows it. */
    if (path && app.nvim_ok && app.nvim.attached && tab_find(path) < 0) nvim_forget_file(&app.nvim, path);
    SDL_free(path);
    app.tabbar.shown_active = -1;
    tabbar_drop_texts(&app.tabbar);
    if (app.tabs.count == 1) app_relayout(); /* the strip goes away */
    app.sweep_images = true;
    app.dirty = true;
}

/* Opening files (command line, Ctrl+O, drag and drop, Ctrl+click): each
 * in a tab of its own. A file already open just has its tab shown, and
 * an empty window's tab is used for the first file. */
void tab_open(const char *path, bool activate, const char *anchor)
{
    int i = tab_find(path);
    if (i < 0 && !app_current_path() && !app.view.doc) {
        /* The empty tab on screen. */
        Tab *t = tab_current();
        SDL_free(t->pending_anchor);
        t->pending_anchor = anchor && anchor[0] ? SDL_strdup(anchor) : NULL;
        t->pending_scroll = -1;
        tab_open_file(path);
        app_update_title();
        return;
    }
    if (i < 0) {
        Tab *t = tab_new(path);
        if (!t) return;
        i = app.tabs.count - 1;
        t->pending_anchor = anchor && anchor[0] ? SDL_strdup(anchor) : NULL;
        if (app.tabs.count == 2) app_relayout(); /* the strip appears */
        /* Read it now: shown later, it is then ready at once. (Neovim
         * opens it when the tab is shown.) */
        if (!activate || !(app.nvim_ok && app.nvim.attached)) loader_load_tab(t);
    } else if (anchor && anchor[0]) {
        Tab *t = app.tabs.v[i];
        SDL_free(t->pending_anchor);
        t->pending_anchor = SDL_strdup(anchor);
        if (i == app.tabs.active) {
            nav_jump_to_anchor(anchor);
            SDL_free(t->pending_anchor);
            t->pending_anchor = NULL;
        }
    }
    if (activate) tab_activate(i, true);
    app.dirty = true;
}
