/* Following links, #anchors and the back / forward history. */
#include "navigate.h"
#include "app.h"
#include "editpane.h"
#include "links.h"
#include "nvim.h"
#include "overlays.h"
#include "paths.h"

void history_push(HistoryEntry *stack, int *count, const char *path, float scroll)
{
    if (*count == HISTORY_MAX) { /* forget the oldest */
        SDL_free(stack[0].path);
        SDL_memmove(stack, stack + 1, sizeof(HistoryEntry) * (HISTORY_MAX - 1));
        --*count;
    }
    stack[*count].path = SDL_strdup(path);
    stack[*count].scroll = scroll;
    ++*count;
}

void history_clear(HistoryEntry *stack, int *count)
{
    for (int i = 0; i < *count; ++i) SDL_free(stack[i].path);
    *count = 0;
}

/* Before following a link: where to come back to. */
void nav_remember_location(void)
{
    const char *p = app_current_path();
    if (!p || !app.view.doc) return;
    Tab *t = tab_current();
    history_push(t->back, &t->back_count, p, app_unscaled_scroll());
    history_clear(t->forward, &t->forward_count);
}

void nav_jump_to_block(int block)
{
    view_scroll_to_item(&app.view, block);
    app.viewer_scrolled = true;
    app.dirty = true;
}

/* "#heading" in the document on screen. */
void nav_jump_to_anchor(const char *anchor)
{
    int block = outline_find(&app.outline, anchor);
    if (block < 0) {
        char *shown = SDL_strdup(anchor[0] == '#' ? anchor + 1 : anchor);
        if (shown) link_percent_decode(shown);
        char msg[160];
        SDL_snprintf(msg, sizeof msg, "No heading for #%s", shown ? shown : "");
        SDL_free(shown);
        toast_show(msg);
        return;
    }
    nav_remember_location();
    nav_jump_to_block(block);
}

/* Following a link, dropping a file or picking one in the open dialog:
 * the place left behind goes on the back list. */
void nav_to_file(const char *path, const char *anchor)
{
    const char *cur = app_current_path();
    if (cur && app.view.doc && path_same(cur, path)) {
        if (anchor && anchor[0]) nav_jump_to_anchor(anchor);
        return;
    }
    nav_remember_location();
    Tab *t = tab_current();
    SDL_free(t->pending_anchor);
    t->pending_anchor = anchor && anchor[0] ? SDL_strdup(anchor) : NULL;
    t->pending_scroll = -1;
    tab_open_file(path);
}

/* Alt+Left / Alt+Right, the mouse's back / forward buttons. */
void nav_history(bool forward)
{
    Tab *t = tab_current();
    HistoryEntry *from = forward ? t->forward : t->back;
    int *from_count = forward ? &t->forward_count : &t->back_count;
    HistoryEntry *to = forward ? t->back : t->forward;
    int *to_count = forward ? &t->back_count : &t->forward_count;
    if (*from_count == 0) {
        toast_show(forward ? "Nothing to go forward to" : "Nothing to go back to");
        return;
    }
    HistoryEntry e = from[--*from_count];
    const char *cur = app_current_path();
    if (cur && app.view.doc) history_push(to, to_count, cur, app_unscaled_scroll());
    if (cur && app.view.doc && path_same(cur, e.path)) {
        view_scroll_to(&app.view, e.scroll * app.view.scale);
        app.viewer_scrolled = true;
        app.dirty = true;
    } else {
        SDL_free(t->pending_anchor);
        t->pending_anchor = NULL;
        t->pending_scroll = e.scroll;
        tab_open_file(e.path);
    }
    SDL_free(e.path);
}

/* After following a link to another file (or going back to one): its
 * #anchor, or where it was scrolled to before. */
void nav_apply_pending_position(void)
{
    Tab *t = tab_current();
    if (t->pending_anchor) {
        int block = outline_find(&app.outline, t->pending_anchor);
        if (block >= 0) nav_jump_to_block(block);
    } else if (t->pending_scroll >= 0) {
        view_scroll_to(&app.view, t->pending_scroll * app.view.scale);
        app.viewer_scrolled = true;
    }
    SDL_free(t->pending_anchor);
    t->pending_anchor = NULL;
    t->pending_scroll = -1;
}

/* The diagram of a ```mermaid / ```plantuml / ... block, in the browser. */
void nav_open_diagram(int item)
{
    char *url = view_diagram_url(&app.view, item);
    const char *site = view_diagram_site(&app.view, item);
    char msg[96];
    if (url && SDL_OpenURL(url)) SDL_snprintf(msg, sizeof msg, "Opened the diagram on %s", site);
    else SDL_snprintf(msg, sizeof msg, "Cannot open the diagram on %s", site ? site : "the web");
    toast_show(msg);
    SDL_free(url);
}

/* A link from the document wants to do something a click on a link should
 * not do silently (run a program, reach another computer, start another
 * app). The document may come from anyone, so the user decides; Cancel is
 * the default for Enter and Esc. */
static bool confirm_link(const char *why, const char *target)
{
    const SDL_MessageBoxButtonData buttons[] = {
        {0, 1, "Open"},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    char *msg = NULL;
    SDL_asprintf(&msg, "%s\n\n%s\n\nOnly open it if you trust this document.", why, target);
    SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, app.window, APP_NAME, msg ? msg : why,
                              SDL_arraysize(buttons), buttons, NULL};
    int choice = 0;
    bool yes = SDL_ShowMessageBox(&box, &choice) && choice == 1;
    SDL_free(msg);
    return yes;
}

/* A local file or folder in its default app / the file manager. */
static bool open_in_os(const char *path)
{
    /* Programs and scripts run when "opened": only on a yes. */
    SDL_PathInfo info;
    const bool folder = SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
    if (!folder && link_is_program(path) && !confirm_link("This link runs a program or script:", path))
        return false;
    char *file_url = NULL;
    SDL_asprintf(&file_url, "file:///%s", path[0] == '/' ? path + 1 : path);
    bool ok = file_url && SDL_OpenURL(file_url);
    SDL_free(file_url);
    if (!ok) {
        char msg[200];
        SDL_snprintf(msg, sizeof msg, "Cannot open %s", path_base_name(path));
        toast_show(msg);
    }
    return ok;
}

/* file.cs#L45: Neovim at that line in a console window of its own (Neovim
 * is mdv's editor); without Neovim 0.12+ the file opens in its default app. */
static void open_at_line(const char *path, int line)
{
    char msg[200];
    const int version = nvim_path_version();
    if (version > 0 && version < NVIM_MIN_VERSION) {
        if (open_in_os(path)) {
            char why[96];
            nvim_version_error(why, sizeof why, version);
            SDL_snprintf(msg, sizeof msg, "Opened %s without line %d: %s", path_base_name(path), line, why);
            toast_show_ms(msg, 6000);
        }
    } else if (version > 0 && link_open_in_nvim(path, line)) {
        SDL_snprintf(msg, sizeof msg, "Opened %s at line %d in Neovim", path_base_name(path), line);
        toast_show(msg);
    } else if (open_in_os(path)) {
        SDL_snprintf(msg, sizeof msg, "Opened %s (line %d needs Neovim on PATH)", path_base_name(path), line);
        toast_show(msg);
    }
}

/* new_tab: Ctrl+click or middle click, a Markdown file opens in a new tab
 * behind the one on screen. */
void nav_open_link(const char *url, size_t len, bool new_tab)
{
    char *u = SDL_strndup(url, len);
    if (u[0] == '#') { /* a heading in this document */
        if (u[1]) nav_jump_to_anchor(u);
        SDL_free(u);
        return;
    }
    char *local = u;
    if (SDL_strncasecmp(u, "file://", 7) == 0) {
        /* file:///C:/x.md and file:///home/x.md: local files like any other. */
        local = u + 7;
        if (local[0] == '/' && local[1] && local[2] == ':') ++local;
    } else if (link_has_scheme(u)) { /* https:, mailto:, tel:, ... */
        /* Other schemes start whatever app registered them (ms-msdt:,
         * search-ms:, ...), some of which run code: ask first. */
        if (link_is_safe_scheme(u) || confirm_link("This link opens another app:", u)) SDL_OpenURL(u);
        SDL_free(u);
        return;
    } else if (SDL_strncasecmp(u, "www.", 4) == 0) { /* [x](www.example.com) */
        char *web = NULL;
        SDL_asprintf(&web, "http://%s", u);
        if (web) SDL_OpenURL(web);
        SDL_free(web);
        SDL_free(u);
        return;
    }
    char *hash = SDL_strchr(local, '#');
    char *anchor = hash && hash[1] ? SDL_strdup(hash + 1) : NULL;
    char *query = SDL_strpbrk(local, "#?");
    if (query) *query = 0;
    link_percent_decode(local);
    if (!local[0]) { SDL_free(anchor); SDL_free(u); return; }

    const char *doc_path = app.view.doc ? app.view.doc->path : NULL;
    if (!doc_path || !doc_path[0]) doc_path = app_current_path();
    /* "/docs/x.md" starts at the repository root (the folder with .git). */
    char *path = link_resolve(doc_path, local);
    /* Another computer's share: even looking at it sends the Windows
     * sign-in (NTLM) to that server, so ask before touching it at all. */
    if (path && link_is_foreign_unc(doc_path, path) &&
        !confirm_link("This link opens a file on another computer:", path)) {
        SDL_free(anchor);
        SDL_free(path);
        SDL_free(u);
        return;
    }
    /* A folder: its README in mdv, else the folder in the file manager. */
    SDL_PathInfo info;
    if (path && SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        size_t n = SDL_strlen(path);
        while (n > 1 && (path[n - 1] == '/' || path[n - 1] == '\\')) path[--n] = 0;
        static const char *const readmes[] = {"README.md", "readme.md", "Readme.md", "index.md"};
        for (size_t i = 0; i < SDL_arraysize(readmes); ++i) {
            char *readme = NULL;
            SDL_asprintf(&readme, "%s/%s", path, readmes[i]);
            if (readme && SDL_GetPathInfo(readme, &info) && info.type == SDL_PATHTYPE_FILE) {
                SDL_free(path);
                path = readme;
                break;
            }
            SDL_free(readme);
        }
    }
    const int line = link_line_anchor(anchor);
    if (line > 0 && !link_is_markdown(path)) { /* source.cs#L45 */
        open_at_line(path, line);
    } else if (link_is_markdown(path)) {
        if (new_tab) {
            tab_open(path, false, anchor);
            char msg[160];
            SDL_snprintf(msg, sizeof msg, "Opened %s in a new tab", path_base_name(path));
            toast_show(msg);
        } else {
            nav_to_file(path, anchor);
        }
    } else {
        open_in_os(path);
    }
    SDL_free(anchor);
    SDL_free(path);
    SDL_free(u);
}
