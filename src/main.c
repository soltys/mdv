/*
 * mdv: a Markdown viewer/editor tuned for cold start.
 *
 * Startup is arranged so that the slow parts overlap:
 *   main thread     SDL_Init -> window + renderer -> first (empty) frame -> show
 *   font thread     TTF_Init, FreeType/HarfBuzz, open Open Sans / Source Serif 4
 *   loader thread   read file, tree-sitter parse, build block list
 *   preload thread  after the first page is up: the other files on the
 *                   command line, one after the other, for their tabs
 *   nvim thread     write config, spawn `nvim --embed -u <config> file`
 * The main thread only blocks on the font thread right before it needs to
 * draw text, by which time the window is already on screen.
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <SDL3_image/SDL_image.h>

#include "text.h"
#include "app.h"
#include "chrome.h"
#include "cli.h"
#include "userpath.h"
#include "clipboard.h"
#include "document.h"
#include "editor.h"
#include "fonts.h"
#include "images.h"
#include "nvim.h"
#include "theme.h"
#include "timing.h"
#include "view.h"
#include "tabs.h"
#include "watch.h"
#include "notepad.h"
#include "version.h"
#include "export.h"
#include "settings.h"
#include "links.h"

static App app;

/* ----------------------------------------------------------- workers -- */

static bool start_serif; /* Source Serif 4 from the first frame (not --sans) */

static int SDLCALL font_thread_main(void *unused)
{
    (void)unused;
    TIMING_THREAD("fonts");
    return fonts_init(16.0f, start_serif) ? 0 : -1;
}

/* From the window procedure: a title bar button changed its look. */
static void chrome_changed(void)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = app.wake_event;
    ev.user.code = 3;
    SDL_PushEvent(&ev);
}

static void wake_main_thread(void)
{
    if (app.wake_event) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = app.wake_event;
        SDL_PushEvent(&ev);
    }
}

static void publish_document(Document *doc)
{
    /* Push onto the hand-over list; the main thread takes them all. */
    Document *head;
    do {
        head = SDL_GetAtomicPointer(&app.loaded_doc);
        doc->next_loaded = head;
    } while (!SDL_CompareAndSwapAtomicPointer(&app.loaded_doc, head, doc));
    SDL_AddAtomicInt(&app.loads_pending, -1);
    wake_main_thread();
}

/* A file to read for a tab. */
typedef struct LoadJob {
    char *path;
    Uint32 tag;
    struct LoadJob *next;   /* preload: the next file */
} LoadJob;

static Document *load_tagged(const LoadJob *job)
{
    SDL_PathInfo info;
    Sint64 mtime = SDL_GetPathInfo(job->path, &info) ? info.modify_time : 0;
    Document *doc = document_load(job->path);
    doc->tag = job->tag;
    doc->mtime = mtime;
    return doc;
}

static int SDLCALL loader_thread_main(void *arg)
{
    LoadJob *job = arg;
    TIMING_THREAD("loader");
    Document *doc = load_tagged(job);
    SDL_free(job->path);
    SDL_free(job);
    publish_document(doc);
    return 0;
}

/* The files of tabs not on screen, one at a time, so they never compete
 * with the page being shown. Each counts as a pending load. */
static int SDLCALL preload_thread_main(void *arg)
{
    LoadJob *job = arg;
    while (job) {
        LoadJob *next = job->next;
        publish_document(load_tagged(job));
        SDL_free(job->path);
        SDL_free(job);
        job = next;
    }
    return 0;
}

typedef struct ParseJob {
    char *name;
    char *text;
    size_t len;
} ParseJob;

static int SDLCALL parse_thread_main(void *arg)
{
    ParseJob *job = arg;
    TIMING_THREAD("parse");
    Document *doc = document_parse(job->name, job->text, job->len);
    SDL_free(job->name);
    SDL_free(job);
    publish_document(doc);
    return 0;
}

static void spawn_detached(SDL_ThreadFunction fn, const char *name, void *arg)
{
    SDL_AddAtomicInt(&app.loads_pending, 1);
    SDL_Thread *t = SDL_CreateThread(fn, name, arg);
    if (t) SDL_DetachThread(t);
    else fn(arg); /* fall back to doing it inline */
}

static void start_load(const char *path, Uint32 tag)
{
    LoadJob *job = SDL_calloc(1, sizeof(LoadJob));
    if (!job) return;
    job->path = SDL_strdup(path);
    job->tag = tag;
    spawn_detached(loader_thread_main, "mdv-loader", job);
}

/* Starts parsing editor text, or queues it if a parse is running. */
static void start_preview_parse(char *name, char *text, size_t len)
{
    if (app.preview_parsing) {
        SDL_free(app.preview_pending_name);
        SDL_free(app.preview_pending_text);
        app.preview_pending_name = name;
        app.preview_pending_text = text;
        app.preview_pending_len = len;
        return;
    }
    ParseJob *job = SDL_malloc(sizeof(ParseJob));
    job->name = name;
    job->text = text;
    job->len = len;
    app.preview_parsing = true;
    spawn_detached(parse_thread_main, "mdv-parse", job);
}

static Tab *cur_tab(void)
{
    return app.tabs[app.active];
}

static void start_load_tab(Tab *t)
{
    if (!t->path) return;
    t->requested = true;
    start_load(t->path, t->id);
}

/* Neovim was asked to edit path: until its buffer text for that file
 * arrives, texts for other files are from before and must not be shown. */
static void nvim_edit_tab_file(const char *path)
{
    char *p = SDL_strdup(path);
    SDL_free(app.nvim_expect);
    app.nvim_expect = p;
    app.nvim_expect_at = SDL_GetTicks();
    nvim_edit_file(&app.nvim, path);
}

/* Opening a file in the tab on screen: through Neovim when it runs (the
 * preview follows the buffer), otherwise straight into the viewer. */
static void open_file(const char *path)
{
    Tab *t = cur_tab();
    if (t->path != path) {
        char *p = SDL_strdup(path);
        SDL_free(t->path);
        t->path = p;
    }
    if (app.nvim_ok && app.nvim.attached) nvim_edit_tab_file(t->path);
    else start_load_tab(t);
    app.dirty = true;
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
        ev.user.code = 1;
        ev.user.data1 = copy;
        ev.user.data2 = (void *)(intptr_t)(i == 0);
        if (!SDL_PushEvent(&ev)) SDL_free(copy);
    }
}

static void show_open_dialog(void)
{
    static const SDL_DialogFileFilter filters[] = {
        {"Markdown", "md;markdown;mdown;mkd;mkdn;txt"},
        {"All files", "*"},
    };
    /* Several files can be picked: each opens in a tab of its own. */
    SDL_ShowOpenFileDialog(open_dialog_done, NULL, app.window, filters, 2, NULL, true);
}

/* ------------------------------------------------------------ layout -- */

static float display_scale(void)
{
    float s = SDL_GetWindowDisplayScale(app.window);
    return s > 0 ? s : 1.0f;
}

static bool editor_visible(void)
{
    return (app.nvim_ok || app.np_ok) && app.layout != LAYOUT_VIEWER;
}

static bool viewer_visible(void)
{
    return !(app.nvim_ok || app.np_ok) || app.layout != LAYOUT_EDITOR;
}

/* Editor -> preview: the same top line, or the end when the editor shows
 * the end of the file (the preview is taller, a top line alone would leave
 * the last part off screen). */
static void follow_editor(void)
{
    if (app.nvim.at_end) view_scroll_to_end(&app.view);
    else view_scroll_to_line(&app.view, app.nvim.top_line);
}

static void sync_notepad(void);

static void relayout(void)
{
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(app.renderer, &w, &h);
    float scale = display_scale();
    /* The panes go under mdv's own title bar (none on other platforms) and
     * the tab strip, which is there while more than one file is open. */
    const float bar_h = app.tab_count > 1 ? tabbar_height(scale) : 0;
    app.tabbar_rect = (SDL_FRect){0, chrome_height(), (float)w, bar_h};
    const float top = chrome_height() + bar_h;
    const float ph = SDL_max(0.0f, (float)h - top);
    SDL_FRect full = {0, top, (float)w, ph};
    SDL_FRect none = {0, 0, 0, 0};

    if (editor_visible() && viewer_visible()) {
        float gap = SDL_max(1.0f, SDL_floorf(scale));
        SDL_FRect first, second;
        if (app.vertical) {
            float half = SDL_floorf((float)w * 0.5f);
            first = (SDL_FRect){0, top, half, ph};
            second = (SDL_FRect){half + gap, top, (float)w - half - gap, ph};
        } else {
            float half = SDL_floorf(ph * 0.5f);
            first = (SDL_FRect){0, top, (float)w, half};
            second = (SDL_FRect){0, top + half + gap, (float)w, ph - half - gap};
        }
        app.editor_rect = app.editor_second ? second : first;
        app.viewer_rect = app.editor_second ? first : second;
    } else if (editor_visible()) {
        app.editor_rect = full;
        app.viewer_rect = none;
    } else {
        app.editor_rect = none;
        app.viewer_rect = full;
    }
    /* The outline panel takes the left part of the preview's area. */
    app.outline_rect = none;
    if (viewer_visible() && app.outline.visible) {
        float gap = SDL_max(1.0f, SDL_floorf(scale));
        float ow = outline_width(&app.outline, app.viewer_rect.w, scale);
        if (ow > 0 && app.viewer_rect.w - ow - gap > 0) {
            app.outline_rect = (SDL_FRect){app.viewer_rect.x, app.viewer_rect.y, ow, app.viewer_rect.h};
            app.viewer_rect.x += ow + gap;
            app.viewer_rect.w -= ow + gap;
        }
    }
    if (!editor_visible()) app.focus = PANE_VIEWER;
    else if (!viewer_visible()) app.focus = PANE_EDITOR;
    if (app.np_ok) {
        notepad_set_font_px((int)SDL_roundf(14.0f * scale));
        sync_notepad();
    }

    if (app.fonts_ok) {
        view_layout(&app.view, app.viewer_rect.w, app.viewer_rect.h, scale * app.zoom);
        /* A new size re-wraps both panes differently: line the preview up
         * with the editor again rather than keeping its old pixel offset. */
        if (editor_visible() && viewer_visible() && app.nvim.attached && app.nvim.top_line > 0) {
            follow_editor();
        }
        if (app.nvim_ok) {
            editor_set_scale(&app.editor, scale);
            int cols, rows;
            editor_grid_size(&app.editor, app.editor_rect.w, app.editor_rect.h, &cols, &rows);
            if (editor_visible()) {
                if (!app.nvim.attached) nvim_attach(&app.nvim, cols, rows);
                else if (cols != app.nvim.cols || rows != app.nvim.rows) nvim_resize(&app.nvim, cols, rows);
            }
        }
    }
    /* On for both panes: the preview reads "/" and its search text as text,
     * whatever the keyboard layout needs to type them. */
    SDL_StartTextInput(app.window);
    app.dirty = true;
}

static char *absolute_path(const char *path);

/* The full path of the open file, in the title bar and the taskbar. */
static const char *current_path(void);

static void update_title(void)
{
    const char *p = current_path();
    char *path = p ? absolute_path(p) : NULL;
    SDL_strlcpy(app.title, path ? path : "", sizeof app.title);
    app.dirty = true;
    char *title = NULL;
    if (path) SDL_asprintf(&title, "%s - " APP_NAME, path);
    SDL_SetWindowTitle(app.window, title ? title : APP_NAME);
    SDL_free(title);
    SDL_free(path);
}

static void jump_to_block(int block);

/* After following a link to another file (or going back to one): its
 * #anchor, or where it was scrolled to before. */
static void apply_pending_position(void)
{
    Tab *t = cur_tab();
    if (t->pending_anchor) {
        int block = outline_find(&app.outline, t->pending_anchor);
        if (block >= 0) jump_to_block(block);
    } else if (t->pending_scroll >= 0) {
        view_scroll_to(&app.view, t->pending_scroll * app.view.scale);
        app.viewer_scrolled = true;
    }
    SDL_free(t->pending_anchor);
    t->pending_anchor = NULL;
    t->pending_scroll = -1;
}

static bool same_path(const char *a, const char *b);
static int tab_find(const char *path);
static void activate_tab(int i, bool tell_nvim);

/* A document for the tab on screen. */
/* Frees cached images (textures) that no open tab's document uses. */
static void mark_images(const Document *doc)
{
    if (!doc) return;
    for (uint32_t i = 0; i < doc->span_count; ++i) {
        const Span *sp = &doc->spans[i];
        if ((sp->style & ST_IMAGE) && sp->url_len)
            images_mark(doc->path, document_str(doc, sp->url), sp->url_len);
    }
}

static void sweep_images(void)
{
    app.sweep_images = false;
    images_mark_begin();
    mark_images(app.view.doc);
    for (int i = 0; i < app.tab_count; ++i) mark_images(app.tabs[i]->doc);
    images_sweep();
}

static void show_document(Document *doc)
{
    Tab *t = cur_tab();
    bool same_file = app.view.doc && doc->path && app.view.doc->path &&
                     SDL_strcmp(doc->path, app.view.doc->path) == 0;
    /* A preview of the editor's buffer follows the editor, whatever the
     * path spelling (relative on the command line, absolute from nvim). */
    bool follow = editor_visible() && app.nvim.attached && app.nvim.top_line > 0;
    view_set_document(&app.view, doc, same_file || follow);
    app.sweep_images = true;
    if (follow) follow_editor();
    TIMING_MARK("lay out first screen (%d of %d blocks)", app.view.laid, doc->block_count);
    outline_sync(&app.outline, doc);
    if (!same_file) apply_pending_position();
    TIMING_MARK("outline, saved position");
    /* Neovim may have gone to another file (:e, gf): the tab follows. */
    if (doc->path && doc->path[0] && (!t->path || !same_path(t->path, doc->path))) {
        char *p = SDL_strdup(doc->path);
        SDL_free(t->path);
        t->path = p;
    }
    update_title();
    TIMING_MARK("set window title");
    /* Auto-reload: watch the file on screen (also a missing one, which
     * shows up once it is created). */
    if (t->path) watch_file(t->path, app.wake_event);
    TIMING_MARK("start watching the file");
    app.dirty = true;
}

/* A finished load or parse: to the tab it is for. */
static void deliver_document(Document *doc)
{
    if (doc->tag) {
        /* Read from disk for a tab. */
        int i = -1;
        for (int k = 0; k < app.tab_count; ++k) if (app.tabs[k]->id == doc->tag) i = k;
        Tab *t = i >= 0 ? app.tabs[i] : NULL;
        /* Gone, or the tab has moved on to another file since. */
        if (!t || !t->path || !doc->path || !same_path(t->path, doc->path)) {
            document_free(doc);
            return;
        }
        if (i != app.active) { /* parked until the tab is shown */
            document_free(t->doc);
            t->doc = doc;
            app.sweep_images = true;
            return;
        }
        /* With Neovim, the tab on screen shows its buffer instead. */
        if (((app.nvim_ok && app.nvim.attached) ||
             (app.np_ok && notepad_file() && doc->path && same_path(notepad_file(), doc->path))) &&
            app.view.doc) {
            document_free(doc);
            return;
        }
        show_document(doc);
        return;
    }

    /* Neovim's buffer, parsed. */
    app.preview_parsing = false;
    /* (Only for a moment: if Neovim could not open the file, its buffer
     * is what there is to show.) */
    if (app.nvim_expect && SDL_GetTicks() - app.nvim_expect_at > 3000) {
        SDL_free(app.nvim_expect);
        app.nvim_expect = NULL;
    }
    if (app.nvim_expect) {
        if (!doc->path || !same_path(app.nvim_expect, doc->path)) {
            document_free(doc); /* from before the switch */
            return;
        }
        SDL_free(app.nvim_expect);
        app.nvim_expect = NULL;
    }
    /* Neovim went to a file another tab has open (:bnext, gf): show that tab. */
    int i = doc->path && doc->path[0] ? tab_find(doc->path) : -1;
    if (i >= 0 && i != app.active) activate_tab(i, false);
    show_document(doc);
}

static void take_loaded_document(void)
{
    if (!app.fonts_ok) return;
    Document *list = SDL_SetAtomicPointer(&app.loaded_doc, NULL);
    if (!list) return;
    TIMING_MARK("document ready (incl. waiting for the loader)");
    /* The list is newest first: deliver oldest first, so newer wins. */
    Document *prev = NULL;
    while (list) {
        Document *next = list->next_loaded;
        list->next_loaded = prev;
        prev = list;
        list = next;
    }
    bool parsed = false;
    for (Document *doc = prev; doc;) {
        Document *next = doc->next_loaded;
        doc->next_loaded = NULL;
        parsed |= doc->tag == 0;
        deliver_document(doc);
        doc = next;
    }

    /* A preview parse finished: run the one that queued up meanwhile. */
    if (parsed && app.preview_pending_text) {
        char *name = app.preview_pending_name, *text = app.preview_pending_text;
        app.preview_pending_name = app.preview_pending_text = NULL;
        start_preview_parse(name, text, app.preview_pending_len);
    }
}

static void show_toast_ms(const char *msg, Uint32 ms);

static void pump_nvim(void)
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
            start_preview_parse(nv->buf_name, nv->buf_text, nv->buf_text_len);
            nv->buf_name = nv->buf_text = NULL;
        }
        if (nv->notice[0]) {
            show_toast_ms(nv->notice, 2000);
            nv->notice[0] = 0;
        }
        if (nv->scrolled) {
            nv->scrolled = false;
            /* Skip the echo of a scroll mdv itself asked for. */
            bool echo = nv->top_line == app.sent_top ||
                        SDL_GetTicks() - app.sent_at < 250;
            if (viewer_visible() && !echo) {
                follow_editor();
                app.dirty = true;
            }
        }
    }
}

static Uint32 SDLCALL toast_expired(void *userdata, SDL_TimerID id, Uint32 interval)
{
    (void)userdata; (void)id; (void)interval;
    wake_main_thread(); /* the wake handler redraws once the toast is due */
    return 0;
}

static void show_toast_ms(const char *msg, Uint32 ms)
{
    SDL_utf8strlcpy(app.toast, msg, sizeof app.toast);
    utf8_scrub(app.toast); /* file names from percent-decoded links */
    app.toast_until = SDL_GetTicks() + ms;
    SDL_AddTimer(ms + 50, toast_expired, NULL);
    app.dirty = true;
}

static void show_toast(const char *msg) { show_toast_ms(msg, 1500); }

/* A small pill centred at the bottom of the viewer (or the window). */
/* "/query" along the bottom of the preview while typing a search. */
static void draw_search_bar(SDL_Renderer *r)
{
    if (!app.searching || !app.fonts_ok || !viewer_visible()) return;
    const float s = display_scale();
    const Theme *th = &app.view.theme;
    TTF_Font *font = fonts_get(FONT_MONO, 14.0f * s);
    if (!font) return;
    const float h = SDL_floorf(30.0f * s);
    const SDL_FRect *vr = &app.viewer_rect;
    SDL_FRect bar = {vr->x, vr->y + vr->h - h, vr->w, h};
    SDL_SetRenderDrawColor(r, th->code_bg.r, th->code_bg.g, th->code_bg.b, 0xFF);
    SDL_RenderFillRect(r, &bar);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_FRect line = {bar.x, bar.y, bar.w, SDL_max(1.0f, SDL_floorf(s))};
    SDL_RenderFillRect(r, &line);

    char buf[300];
    SDL_snprintf(buf, sizeof buf, "%c%s", app.search_back ? '?' : '/', app.search);
    TTF_Text *t = TTF_CreateText(app.engine, font, buf, 0);
    if (!t) return;
    int tw = 0, tht = 0;
    TTF_GetTextSize(t, &tw, &tht);
    const float x = bar.x + 12.0f * s, y = bar.y + SDL_floorf((h - (float)tht) * 0.5f);
    TTF_SetTextColor(t, th->text.r, th->text.g, th->text.b, 0xFF);
    mdv_text_draw(t, x, y);
    TTF_DestroyText(t);
    SDL_FRect caret = {x + (float)tw + 1.0f, y, SDL_max(2.0f, SDL_floorf(2.0f * s)), (float)tht};
    SDL_SetRenderDrawColor(r, th->accent.r, th->accent.g, th->accent.b, 0xFF);
    SDL_RenderFillRect(r, &caret);
    if (app.search[0]) {
        /* Right end: "3 of 12" (which match is selected, how many there are). */
        char count[48];
        if (app.search_found) SDL_snprintf(count, sizeof count, "%d of %d", app.search_index, app.search_total);
        else SDL_strlcpy(count, "no match", sizeof count);
        TTF_Text *m = TTF_CreateText(app.engine, font, count, 0);
        if (m) {
            int mw = 0, mh = 0;
            TTF_GetTextSize(m, &mw, &mh);
            TTF_SetTextColor(m, th->muted.r, th->muted.g, th->muted.b, 0xFF);
            mdv_text_draw(m, bar.x + bar.w - (float)mw - 12.0f * s, y);
            TTF_DestroyText(m);
        }
    }
}

static void to_pixels(float *x, float *y);

/* The hovered link's target in the preview's bottom-left corner (bottom
 * right while the mouse is near that corner), above the search bar. */
static void draw_link_status(SDL_Renderer *r)
{
    if (!app.hover_url[0] || !app.fonts_ok || !viewer_visible() || app.show_help) return;
    const float s = display_scale();
    const Theme *th = &app.view.theme;
    TTF_Font *font = fonts_get(FONT_REGULAR, 12.0f * s);
    if (!font) return;
    const SDL_FRect *vr = &app.viewer_rect;
    const float pad_x = SDL_floorf(8.0f * s), pad_y = SDL_floorf(4.0f * s);
    const float max_w = SDL_floorf(vr->w * 0.6f) - 2 * pad_x;
    if (max_w < 40.0f * s) return;

    /* Too long: cut at the end with an ellipsis, on a UTF-8 boundary. */
    char buf[sizeof app.hover_url + 4];
    SDL_strlcpy(buf, app.hover_url, sizeof app.hover_url);
    size_t len = SDL_strlen(buf);
    int fit_w = 0;
    size_t fit_len = 0;
    if (TTF_MeasureString(font, buf, len, (int)max_w, &fit_w, &fit_len) && fit_len < len) {
        int ell_w = 0, ell_h = 0;
        TTF_GetStringSize(font, "\xE2\x80\xA6", 0, &ell_w, &ell_h);
        TTF_MeasureString(font, buf, len, SDL_max(0, (int)max_w - ell_w), &fit_w, &fit_len);
        while (fit_len > 0 && ((unsigned char)buf[fit_len] & 0xC0) == 0x80) --fit_len;
        SDL_memcpy(buf + fit_len, "\xE2\x80\xA6", 4);
    }
    TTF_Text *t = TTF_CreateText(app.engine, font, buf, 0);
    if (!t) return;
    int tw = 0, tht = 0;
    TTF_GetTextSize(t, &tw, &tht);
    const float w = (float)tw + 2 * pad_x, h = (float)tht + 2 * pad_y;
    float bottom = vr->y + vr->h;
    if (app.searching) bottom -= SDL_floorf(30.0f * s); /* the search bar */
    SDL_FRect box = {vr->x, bottom - h, w, h};
    float mx, my;
    SDL_GetMouseState(&mx, &my);
    to_pixels(&mx, &my);
    if (mx < box.x + box.w + 20.0f * s && my > box.y - 20.0f * s) {
        box.x = vr->x + vr->w - w; /* out of the mouse's way */
    }
    const float line = SDL_max(1.0f, SDL_floorf(s));
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_RenderFillRect(r, &box);
    SDL_FRect inner = {box.x + line, box.y + line, box.w - 2 * line, box.h - 2 * line};
    SDL_SetRenderDrawColor(r, th->code_bg.r, th->code_bg.g, th->code_bg.b, 0xFF);
    SDL_RenderFillRect(r, &inner);
    TTF_SetTextColor(t, th->muted.r, th->muted.g, th->muted.b, 0xFF);
    mdv_text_draw(t, box.x + pad_x, box.y + pad_y);
    TTF_DestroyText(t);
}

static void viewer_hover_at_mouse(void);

static void draw_toast(SDL_Renderer *r)
{
    if (!app.toast[0] || !app.fonts_ok) return;
    if (SDL_GetTicks() >= app.toast_until) {
        app.toast[0] = '\0';
        return;
    }
    float scale = display_scale();
    TTF_Font *font = fonts_get(FONT_MEDIUM, 14.0f * scale);
    if (!font) return;
    TTF_Text *text = TTF_CreateText(app.engine, font, app.toast, 0);
    if (!text) return;
    int tw = 0, th = 0;
    TTF_GetTextSize(text, &tw, &th);
    const SDL_FRect *area = app.viewer_rect.w > 0 ? &app.viewer_rect : &app.editor_rect;
    float pad_x = 16 * scale, pad_y = 8 * scale;
    const float w = (float)tw, h = (float)th;
    SDL_FRect box = {area->x + SDL_floorf((area->w - w) * 0.5f) - pad_x,
                     area->y + area->h - h - 2 * pad_y - 24 * scale,
                     w + 2 * pad_x, h + 2 * pad_y};
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    if (app.dark) SDL_SetRenderDrawColor(r, 0xE6, 0xE6, 0xEA, 0xF0);
    else SDL_SetRenderDrawColor(r, 0x24, 0x27, 0x2E, 0xF0);
    SDL_RenderFillRect(r, &box);
    if (app.dark) TTF_SetTextColor(text, 0x1E, 0x1E, 0x2E, 0xFF);
    else TTF_SetTextColor(text, 0xFF, 0xFF, 0xFF, 0xFF);
    mdv_text_draw(text, box.x + pad_x, box.y + pad_y);
    TTF_DestroyText(text);
}

/* F1: every shortcut, in a panel over the whole window. {NULL, title}
 * starts a section, {NULL, NULL} the second column. In the key column
 * [Ctrl] is drawn as a key cap, a '+' right after a cap as a small plus
 * between caps, and any other text (mouse actions, ", ", " / ") as plain
 * muted words. */
static const char *const HELP[][2] = {
    {NULL, "General"},
    {"[F1]", "Show / hide this help"},
    {"[F2]", "Copy the full path (or the title bar button)"},
    {"[F5]", "Reload the file from disk"},
    {"[F12]", "Save the preview as a PNG image"},
    {"[Ctrl]+[Q]", "Quit (preview focused)"},
    {NULL, "Appearance"},
    {"[F8]", "Light / dark theme (also the sun / moon button)"},
    {"[F7]", "Sans-serif / serif text (also the Aa button)"},
    {"[Ctrl]+[=] / [\xE2\x88\x92] / [0], [Ctrl]+wheel", "Zoom in / out / 100% (numpad too)"},
    {"[Ctrl]+[Shift]+[=] / [\xE2\x88\x92] / [0]", "Text size 10 to 32 px / 16 px (remembered)"},
    {NULL, "Editor and panes"},
    {"[Ctrl]+[Shift]+[S]", "Editor beside the preview on / off"},
    {"[Ctrl]+[Shift]+[E]", "Editor only on / off"},
    {"[Ctrl]+[Shift]+[O]", "Side by side / stacked"},
    {"[Ctrl]+[Shift]+[X]", "Swap which side the editor is on"},
    {"[Ctrl]+[Shift]+[Tab]", "Move focus: editor / preview"},
    {"[Ctrl]+[Shift]+[T]", "Outline of the headings on / off"},
    {NULL, "Select and copy"},
    {"Drag, [Shift]+click", "Select text"},
    {"[Ctrl]+[A]", "Select all"},
    {"[Ctrl]+[C]", "Copy as rich text"},
    {"[Ctrl]+[Shift]+[C]", "Copy as plain text"},
    {"Code block button", "Copy the code"},
    {NULL, NULL},
    {NULL, "Files and tabs"},
    {"[Ctrl]+[O]", "Open files (preview focused)"},
    {"[Ctrl]+[Shift]+[N]", "Open files in new tabs (or drop them on mdv)"},
    {"mdv.exe a.md b.md", "Open each file in a tab (-e: with the editor)"},
    {"[Ctrl]+[PgDn] / [PgUp], [Ctrl]+[Tab]", "Next / previous tab"},
    {"[Ctrl]+[1] ... [8], [Ctrl]+[9]", "Tab 1 to 8, the last tab (preview focused)"},
    {"[Ctrl]+[Shift]+[PgUp] / [PgDn]", "Move the tab left / right (or drag it)"},
    {"[Ctrl]+[W], [Ctrl]+[F4]", "Close the tab (or its x, or a middle click)"},
    {NULL, "Moving around the preview"},
    {"Wheel, [PgUp] / [PgDn]", "Scroll (the editor follows)"},
    {"[Space], [Home] / [End]", "A page down, to the start / end"},
    {"[j] / [k]", "A line down / up (5j: five lines)"},
    {"[Ctrl]+[d] / [u] / [b]", "Half a page down / up, a page up"},
    {"[g][g] / [G]", "Start / end (42G: source line 42)"},
    {"[Shift]+wheel", "Scroll a wide code block sideways"},
    {"Scroll bar", "Drag the thumb, click above / below for a page"},
    {"Middle click", "Autoscroll: move the mouse up / down, click to stop"},
    {NULL, "Search"},
    {"[Ctrl]+[F], [/], [?]", "Search (? searches backward)"},
    {"[n] / [N], [F3] / [Shift]+[F3]", "Next / previous match"},
    {"[Esc]", "Stop tinting the matches"},
    {NULL, "Links"},
    {"Click a link", "Open it (.md files and #headings in mdv)"},
    {"[Ctrl]+click a link", "Open a .md link in a new tab (or middle click)"},
    {"[Alt]+[\xE2\x86\x90] / [\xE2\x86\x92]", "Back / forward (or the mouse side buttons)"},
};

typedef struct HelpCol {
    int first, end;   /* HELP rows [first, end) */
    float key_w;      /* key column, including the gap after it */
    float w, h;
} HelpCol;

static void help_draw_text(TTF_Font *font, const char *s, SDL_Color c, float x, float y)
{
    TTF_Text *t = TTF_CreateText(app.engine, font, s, 0);
    if (!t) return;
    TTF_SetTextColor(t, c.r, c.g, c.b, 0xFF);
    mdv_text_draw(t, x, y);
    TTF_DestroyText(t);
}

static void help_draw_len(TTF_Font *font, const char *s, size_t len, SDL_Color c, float x, float y)
{
    TTF_Text *t = TTF_CreateText(app.engine, font, s, len);
    if (!t) return;
    TTF_SetTextColor(t, c.r, c.g, c.b, 0xFF);
    mdv_text_draw(t, SDL_roundf(x), SDL_roundf(y));
    TTF_DestroyText(t);
}

/* A rectangle with corners of radius rad, as triangles. */
static void fill_round_rect(SDL_Renderer *r, SDL_FRect rc, float rad, SDL_Color c)
{
    enum { SEG = 4 };
    rad = SDL_min(rad, SDL_min(rc.w, rc.h) * 0.5f);
    const SDL_FColor fc = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    SDL_Vertex vx[1 + 4 * (SEG + 1)];
    int idx[3 * 4 * (SEG + 1)], nv = 0, ni = 0;
    vx[nv++] = (SDL_Vertex){{rc.x + rc.w * 0.5f, rc.y + rc.h * 0.5f}, fc, {0, 0}};
    const float cx[4] = {rc.x + rc.w - rad, rc.x + rad, rc.x + rad, rc.x + rc.w - rad};
    const float cy[4] = {rc.y + rad, rc.y + rad, rc.y + rc.h - rad, rc.y + rc.h - rad};
    for (int q = 0; q < 4; ++q)
        for (int k = 0; k <= SEG; ++k) {
            /* Counter-clockwise from the right, in screen space y points down. */
            const float a = SDL_PI_F * 0.5f * ((float)q + (float)k / SEG);
            vx[nv++] = (SDL_Vertex){{cx[q] + rad * SDL_cosf(a), cy[q] - rad * SDL_sinf(a)}, fc, {0, 0}};
        }
    const int ring = nv - 1;
    for (int i = 0; i < ring; ++i) {
        idx[ni++] = 0;
        idx[ni++] = 1 + i;
        idx[ni++] = 1 + (i + 1) % ring;
    }
    SDL_RenderGeometry(r, NULL, vx, nv, idx, ni);
}

typedef struct HelpKeys {
    TTF_Font *cap, *plain;
    float cap_h;   /* key cap height */
    float row_h;   /* height of the row the caps are centred in */
    float s;
} HelpKeys;

/* Lays out (and with r, draws) one key column entry; returns its width. */
static float help_keys(const HelpKeys *k, SDL_Renderer *r, const char *spec, float x, float y)
{
    const Theme *th = &app.view.theme;
    const float s = k->s, cap_pad = 6.0f * s, gap = 3.0f * s;
    const float cap_y = SDL_roundf(y + (k->row_h - k->cap_h) * 0.5f);
    const int cap_fh = TTF_GetFontHeight(k->cap), plain_fh = TTF_GetFontHeight(k->plain);
    float cx = x;
    bool after_cap = false;
    for (const char *p = spec; *p;) {
        int tw = 0;
        if (*p == '[') {
            const char *e = SDL_strchr(p + 1, ']');
            if (!e) break;
            const size_t len = (size_t)(e - p - 1);
            TTF_GetStringSize(k->cap, p + 1, len, &tw, NULL);
            /* Single characters get square caps, longer names hug their text. */
            const float w = SDL_roundf(SDL_max((float)tw + 2 * cap_pad, k->cap_h));
            if (after_cap) cx += gap; /* [g][g]: two presses */
            if (r) {
                const float b = SDL_max(1.0f, SDL_floorf(s)), rad = SDL_roundf(4.0f * s);
                SDL_FRect box = {SDL_roundf(cx), cap_y, w, SDL_roundf(k->cap_h)};
                fill_round_rect(r, box, rad, th->rule); /* edge, heavier at the bottom */
                SDL_FRect face = {box.x + b, box.y + b, box.w - 2 * b, box.h - 3 * b};
                fill_round_rect(r, face, rad - b, th->code_bg);
                help_draw_len(k->cap, p + 1, len, th->text, box.x + SDL_floorf((w - (float)tw) * 0.5f),
                              box.y + SDL_floorf((box.h - 2 * b - (float)cap_fh) * 0.5f));
            }
            cx += w;
            p = e + 1;
            after_cap = true;
            continue;
        }
        if (*p == '+' && after_cap) {
            TTF_GetStringSize(k->plain, "+", 1, &tw, NULL);
            cx += gap;
            if (r) help_draw_len(k->plain, "+", 1, th->muted, cx, y + (k->row_h - (float)plain_fh) * 0.5f);
            cx += (float)tw + gap;
            ++p;
            after_cap = false;
            continue;
        }
        /* Plain words up to the next cap. */
        const char *e = p;
        while (*e && *e != '[') ++e;
        const size_t len = (size_t)(e - p);
        TTF_GetStringSize(k->plain, p, len, &tw, NULL);
        if (r) help_draw_len(k->plain, p, len, th->muted, cx, y + (k->row_h - (float)plain_fh) * 0.5f);
        cx += (float)tw;
        p = e;
        after_cap = false;
    }
    return cx - x;
}

static void help_scroll_by(float dy)
{
    const float to = SDL_clamp(app.help_scroll + dy, 0.0f, app.help_max);
    if (to != app.help_scroll) app.dirty = true;
    app.help_scroll = to;
}

/* Keys that scroll the help when it does not fit; false = not one of them
 * (any other key closes it). */
static bool help_key(SDL_Keycode key)
{
    if (app.help_max <= 0) return false;
    const float line = 26.0f * display_scale();
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(app.renderer, &w, &h);
    const float screen = SDL_max(line, (float)h * 0.8f);
    switch (key) {
    case SDLK_DOWN: case SDLK_J: help_scroll_by(line * 2); return true;
    case SDLK_UP: case SDLK_K: help_scroll_by(-line * 2); return true;
    case SDLK_PAGEDOWN: case SDLK_SPACE: help_scroll_by(screen); return true;
    case SDLK_PAGEUP: help_scroll_by(-screen); return true;
    case SDLK_HOME: help_scroll_by(-app.help_max); return true;
    case SDLK_END: help_scroll_by(app.help_max); return true;
    default: return false;
    }
}

static void draw_help(SDL_Renderer *r)
{
    if (!app.show_help || !app.fonts_ok) return;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    const float s = display_scale();
    const Theme *th = &app.view.theme;
    TTF_Font *title_font = fonts_get(FONT_MEDIUM, 22.0f * s);
    TTF_Font *head_font = fonts_get(FONT_MEDIUM, 13.0f * s);
    TTF_Font *cap_font = fonts_get(FONT_MEDIUM, 12.0f * s);
    TTF_Font *plain_font = fonts_get(FONT_REGULAR, 14.0f * s);
    TTF_Font *text_font = fonts_get(FONT_REGULAR, 15.0f * s);
    if (!title_font || !head_font || !cap_font || !plain_font || !text_font) return;

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0x8C);
    SDL_FRect all = {0, 0, (float)w, (float)h};
    SDL_RenderFillRect(r, &all);

    const int n = (int)SDL_arraysize(HELP);
    const float row = 26.0f * s, head = 34.0f * s, pad = 28.0f * s, gap = 40.0f * s;
    const float title_h = 40.0f * s - (head - row); /* the first heading adds it back */
    const HelpKeys keys = {cap_font, plain_font, SDL_roundf(21.0f * s), row, s};
    const int text_fh = TTF_GetFontHeight(text_font);

    /* Measure both columns. */
    HelpCol col[2] = {{0}};
    int split = n;
    for (int i = 0; i < n; ++i) if (!HELP[i][0] && !HELP[i][1]) split = i;
    col[0].first = 0;
    col[0].end = split;
    col[1].first = split < n ? split + 1 : n;
    col[1].end = n;
    float desc_w[2] = {0, 0};
    for (int c = 0; c < 2; ++c) {
        for (int i = col[c].first; i < col[c].end; ++i) {
            int tw = 0;
            if (!HELP[i][0]) {
                col[c].h += head;
                continue;
            }
            col[c].h += row;
            col[c].key_w = SDL_max(col[c].key_w, help_keys(&keys, NULL, HELP[i][0], 0, 0));
            TTF_GetStringSize(text_font, HELP[i][1], 0, &tw, NULL);
            desc_w[c] = SDL_max(desc_w[c], (float)tw);
        }
        col[c].key_w = SDL_ceilf(col[c].key_w + 20.0f * s);
        col[c].w = col[c].key_w + desc_w[c];
    }

    /* Two columns when they fit, otherwise one under the other. */
    const bool two = col[0].w + gap + col[1].w + 2 * pad <= (float)w - 32.0f * s;
    float body_w, body_h;
    if (two) {
        body_w = col[0].w + gap + col[1].w;
        body_h = SDL_max(col[0].h, col[1].h);
    } else {
        float kw = SDL_max(col[0].key_w, col[1].key_w);
        col[0].key_w = col[1].key_w = kw;
        body_w = kw + SDL_max(desc_w[0], desc_w[1]);
        body_h = col[0].h + col[1].h;
    }
    const float pw = SDL_min(body_w + 2 * pad, (float)w - 32.0f * s);
    const float ph = SDL_min(pad * 2 + title_h + body_h, (float)h - 32.0f * s);
    SDL_FRect panel = {SDL_floorf(((float)w - pw) * 0.5f), SDL_floorf(((float)h - ph) * 0.5f), pw, ph};
    SDL_SetRenderDrawColor(r, th->bg.r, th->bg.g, th->bg.b, 0xFF);
    SDL_RenderFillRect(r, &panel);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_RenderRect(r, &panel);

    SDL_Rect clip = {(int)panel.x, (int)panel.y, (int)panel.w, (int)panel.h};
    SDL_SetRenderClipRect(r, &clip);
    help_draw_text(title_font, "Keyboard shortcuts", th->heading, panel.x + pad, panel.y + pad);
    {
        /* "mdv 0.2.0" (and the build between releases), right of the title. */
        char ver[96];
        SDL_snprintf(ver, sizeof ver, "mdv %s", mdv_version_full());
        int vw = 0, vh = 0, th_h = 0;
        TTF_GetStringSize(head_font, ver, 0, &vw, &vh);
        TTF_GetStringSize(title_font, "K", 0, NULL, &th_h);
        if (panel.w - 2 * pad >= (float)vw + 260.0f * s)
            help_draw_text(head_font, ver, th->muted, panel.x + panel.w - pad - (float)vw,
                           panel.y + pad + (float)(th_h - vh) - 2.0f * s);
    }
    /* The title stays; the shortcuts scroll under it when the window is
     * too small for all of them (wheel, arrows / j k, PgUp / PgDn, Home / End). */
    const float body_top = panel.y + pad + title_h + (head - row); /* where the first heading starts */
    const float body_view = panel.y + panel.h - body_top - pad * 0.5f;
    app.help_max = SDL_max(0.0f, SDL_ceilf(body_h - (head - row) - body_view));
    app.help_scroll = SDL_clamp(app.help_scroll, 0.0f, app.help_max);
    SDL_Rect body_clip = {(int)panel.x, (int)body_top, (int)panel.w, (int)(panel.y + panel.h - body_top)};
    SDL_SetRenderClipRect(r, &body_clip);
    const float top = panel.y + pad + title_h - SDL_roundf(app.help_scroll);
    float x = panel.x + pad, y = top;
    for (int c = 0; c < 2; ++c) {
        if (c == 1 && two) {
            x += col[0].w + gap;
            y = top;
        }
        for (int i = col[c].first; i < col[c].end; ++i) {
            if (!HELP[i][0]) { /* section heading */
                help_draw_text(head_font, HELP[i][1], th->muted, x, y + head - row);
                y += head;
                continue;
            }
            help_keys(&keys, r, HELP[i][0], x, y);
            help_draw_text(text_font, HELP[i][1], th->text, x + col[c].key_w,
                           SDL_roundf(y + (row - (float)text_fh) * 0.5f));
            y += row;
        }
    }
    SDL_SetRenderClipRect(r, &clip);
    if (app.help_scroll > 0) { /* a line under the title once the list is scrolled */
        SDL_FRect line = {panel.x, body_top - 1.0f, panel.w, SDL_max(1.0f, SDL_floorf(s))};
        SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
        SDL_RenderFillRect(r, &line);
    }
    if (app.help_max > 0) {
        /* A thin scroll bar along the panel's right edge. */
        const float track_y = body_top, track_h = body_view;
        const float total = body_view + app.help_max;
        const float thumb_h = SDL_max(24.0f * s, track_h * body_view / total);
        const float thumb_y = track_y + (track_h - thumb_h) * (app.help_scroll / app.help_max);
        SDL_FRect thumb = {panel.x + panel.w - 9.0f * s, SDL_roundf(thumb_y), SDL_roundf(4.0f * s), SDL_roundf(thumb_h)};
        SDL_Color c = th->muted;
        c.a = 0x90;
        fill_round_rect(r, thumb, thumb.w * 0.5f, c);
    }
    SDL_SetRenderClipRect(r, NULL);
}

static bool window_shown; /* the first frame is drawn before the window is shown */

#if MDV_TIMING
static int timing_frame;

static void report_first_render(void)
{
    /* Also say so in the window: the viewer runs detached from any
     * console, so unless stderr is redirected or a debugger is attached
     * the report is only in the log file. */
    double total = timing_first_full_render();
    if (total >= 0) {
        char msg[sizeof app.toast];
        SDL_snprintf(msg, sizeof msg, "First full render: %.1f ms. Log: %s", total,
                     timing_log_path());
        show_toast_ms(msg, 8000);
        wake_main_thread(); /* draw the toast now, not on the next event */
    }
}
#endif

static void draw_chrome(SDL_Renderer *r)
{
    const float h = chrome_height();
    if (h <= 0) return;
    int w = 0, oh = 0;
    SDL_GetRenderOutputSize(r, &w, &oh);
    const bool active = (SDL_GetWindowFlags(app.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    /* With one tab the strip is hidden, so the title bar has the "+". */
    chrome_draw(r, app.fonts_ok ? app.engine : NULL, &app.view.theme, app.title, app.view.serif,
                app.dark, app.tab_count < 2, active,
                (float)w, h, display_scale());
}

static const char *base_name(const char *path);

/* The tab strip, while more than one file is open. */
static void draw_tabs(SDL_Renderer *r)
{
    if (app.tab_count < 2 || app.tabbar_rect.h <= 0) return;
    const char *stack_names[32];
    const char **names = app.tab_count <= 32 ? stack_names : SDL_malloc(sizeof(char *) * (size_t)app.tab_count);
    if (!names) return;
    for (int i = 0; i < app.tab_count; ++i) {
        const char *p = app.tabs[i]->path;
        names[i] = p && p[0] ? base_name(p) : "New tab";
    }
    const bool active = (SDL_GetWindowFlags(app.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    tabbar_draw(&app.tabbar, r, app.fonts_ok ? app.engine : NULL, &app.tabbar_rect, &app.view.theme,
                names, app.tab_count, app.active, active, display_scale());
    if (names != stack_names) SDL_free(names);
}

/* Tooltips: shown for a button the mouse has rested on for a moment,
 * hidden again by a click until the mouse moves to another button. */
#define TOOLTIP_DELAY_MS 600
static struct {
    const char *text;      /* current candidate */
    SDL_FRect anchor;
    Uint64 since;
    bool clicked;
} tip;

static Uint32 SDLCALL tooltip_due(void *userdata, SDL_TimerID id, Uint32 interval)
{
    (void)userdata; (void)id; (void)interval;
    chrome_changed(); /* posts a redraw */
    return 0;
}

static void tooltip_hide_for_click(void) { tip.clicked = true; }

static void draw_tooltip(SDL_Renderer *r)
{
    if (!app.fonts_ok || app.show_help) return;
    SDL_FRect anchor;
    const char *text = chrome_tooltip(app.view.serif, app.dark, &anchor);
    static char tab_tip[1100];
    if (!text && app.tab_count > 1 && app.tabbar.hover_part != TABPART_NONE) {
        const TabBar *tb = &app.tabbar;
        if (tb->hover_part == TABPART_PLUS) {
            anchor = tb->plus;
            text = "Open files in new tabs (Ctrl+O)";
        } else if (tb->hover >= 0 && tb->hover < app.tab_count && tb->hover < tb->count) {
            if (tb->hover_part == TABPART_CLOSE) {
                anchor = tb->close[tb->hover];
                text = "Close (Ctrl+W)";
            } else {
                anchor = tb->rects[tb->hover];
                const char *p = app.tabs[tb->hover]->path;
                char *abs = p ? absolute_path(p) : NULL;
                SDL_strlcpy(tab_tip, abs ? abs : "New tab", sizeof tab_tip);
                SDL_free(abs);
                text = tab_tip;
            }
        }
    }
    int code_button = 0;
    if (!text && viewer_visible() && SDL_GetMouseFocus() == app.window &&
        (code_button = view_hovered_button_rect(&app.view, &anchor)) != 0) {
        anchor.x += app.viewer_rect.x;
        anchor.y += app.viewer_rect.y;
        static char diagram_tip[96];
        const char *site = code_button == 2 ? view_diagram_site(&app.view, app.view.hover_code) : NULL;
        if (code_button == 3) {
            text = view_shows_code(&app.view, app.view.hover_code) ? "Show the diagram" : "Show the code";
        } else if (site) {
            SDL_snprintf(diagram_tip, sizeof diagram_tip, "Open the diagram on %s", site);
            text = diagram_tip;
        } else {
            text = "Copy the code";
        }
    }
    const bool same = text && tip.text && SDL_strcmp(text, tip.text) == 0 &&
                      anchor.x == tip.anchor.x && anchor.y == tip.anchor.y;
    if (!same) {
        tip.text = text;
        tip.anchor = anchor;
        tip.clicked = false;
        tip.since = SDL_GetTicks();
        if (text) SDL_AddTimer(TOOLTIP_DELAY_MS + 10, tooltip_due, NULL);
        return;
    }
    if (!text || tip.clicked || SDL_GetTicks() - tip.since < TOOLTIP_DELAY_MS) return;

    const float s = display_scale();
    TTF_Font *font = fonts_get(FONT_REGULAR, 12.0f * s);
    if (!font) return;
    TTF_Text *t = TTF_CreateText(app.engine, font, text, 0);
    if (!t) return;
    int tw = 0, th = 0;
    TTF_GetTextSize(t, &tw, &th);
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    const float pad_x = SDL_roundf(8 * s), pad_y = SDL_roundf(4 * s), gap = SDL_roundf(6 * s);
    SDL_FRect box = {0, 0, (float)tw + 2 * pad_x, (float)th + 2 * pad_y};
    box.x = SDL_roundf(anchor.x + (anchor.w - box.w) * 0.5f);
    box.x = SDL_clamp(box.x, 4 * s, (float)w - box.w - 4 * s);
    box.y = anchor.y + anchor.h + gap;
    if (box.y + box.h > (float)h) box.y = anchor.y - gap - box.h;
    const Theme *thm = &app.view.theme;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, thm->rule.r, thm->rule.g, thm->rule.b, 0xFF);
    SDL_FRect border = {box.x - 1, box.y - 1, box.w + 2, box.h + 2};
    SDL_RenderFillRect(r, &border);
    SDL_SetRenderDrawColor(r, thm->code_bg.r, thm->code_bg.g, thm->code_bg.b, 0xFF);
    SDL_RenderFillRect(r, &box);
    TTF_SetTextColor(t, thm->text.r, thm->text.g, thm->text.b, 0xFF);
    mdv_text_draw(t, box.x + pad_x, box.y + pad_y);
    TTF_DestroyText(t);
}

static void draw_autoscroll(SDL_Renderer *r);

static void render(void)
{
#if MDV_TIMING
    /* The page is complete once the fonts are in and no document is still
     * being read or waiting to be picked up. */
    const bool settled = app.fonts_ok && SDL_GetAtomicInt(&app.loads_pending) == 0 &&
                         SDL_GetAtomicPointer(&app.loaded_doc) == NULL;
    ++timing_frame;
#endif
    SDL_Renderer *r = app.renderer;
    const Theme *th = &app.view.theme;
    SDL_SetRenderViewport(r, NULL);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_RenderClear(r); /* the divider shows through the gap */
    TIMING_MARK("frame %d: clear", timing_frame);

    if (app.np_ok && editor_visible()) { /* under the Notepad pane */
        SDL_SetRenderDrawColor(r, th->bg.r, th->bg.g, th->bg.b, 0xFF);
        SDL_RenderFillRect(r, &app.editor_rect);
    } else if (app.fonts_ok && editor_visible() && app.nvim.cells) {
        editor_draw(&app.editor, r, &app.editor_rect, app.focus == PANE_EDITOR);
    } else if (editor_visible()) {
        SDL_SetRenderDrawColor(r, 0x1E, 0x1E, 0x2E, 0xFF); /* Mocha base until nvim draws */
        SDL_RenderFillRect(r, &app.editor_rect);
    }

    if (viewer_visible()) {
        SDL_Rect vp = {(int)app.viewer_rect.x, (int)app.viewer_rect.y,
                       (int)app.viewer_rect.w, (int)app.viewer_rect.h};
        SDL_SetRenderViewport(r, &vp);
        SDL_SetRenderDrawColor(r, th->bg.r, th->bg.g, th->bg.b, 0xFF);
        SDL_FRect bg = {0, 0, app.viewer_rect.w, app.viewer_rect.h};
        SDL_RenderFillRect(r, &bg);
        if (app.fonts_ok) {
            Document *doc = app.view.doc;
            if (doc && doc->error) {
                view_draw_message(&app.view, r, "Could not open the file", doc->error);
            } else if (doc && doc->block_count > 0) {
                /* Scrolling (keys, wheel, the editor) moves content under a
                 * still mouse: keep the copy button on the right block. */
                if (SDL_GetMouseFocus() == app.window && !app.selecting) viewer_hover_at_mouse();
                /* The check mark on a copied block goes with the toast. */
                if (!app.toast[0] || SDL_GetTicks() >= app.toast_until) view_set_copied(&app.view, -1);
                view_draw(&app.view, r);
                TIMING_MARK("frame %d: draw page", timing_frame);
            } else if (!editor_visible() && SDL_GetAtomicInt(&app.loads_pending) == 0) {
                view_draw_message(&app.view, r, "Drop a Markdown file here",
                                  app.nvim_ok || !app.nvim.error ? "or press Ctrl+O to open one"
                                                                 : app.nvim.error);
            }
        }
        SDL_SetRenderViewport(r, NULL);
        if (app.fonts_ok && app.outline_rect.w > 0) {
            app.outline.current = app.view.doc ? outline_entry_at_line(&app.outline, view_top_line(&app.view)) : -1;
            outline_draw(&app.outline, r, app.engine, &app.outline_rect, th, display_scale());
            TIMING_MARK("frame %d: draw outline", timing_frame);
        }
    }
    draw_chrome(r);
    TIMING_MARK("frame %d: draw title bar", timing_frame);
    draw_tabs(r);
    draw_search_bar(r);
    draw_link_status(r);
    draw_autoscroll(r);
    draw_help(r);
    draw_toast(r);
    draw_tooltip(r);
    TIMING_MARK("frame %d: draw tabs, toast, tooltip", timing_frame);
#if MDV_TIMING
    if (app.engine) {
        char stats[160];
        mdv_text_timing_take(stats, sizeof stats);
        TIMING_MARK("frame %d text: %s", timing_frame, stats);
    }
#endif
    SDL_RenderPresent(r);
    TIMING_MARK("frame %d: present (waits for vsync)", timing_frame);
    app.dirty = false;
#if MDV_TIMING
    if (settled && window_shown) report_first_render();
#endif
}

/* ------------------------------------------------------------- input -- */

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
        SDL_snprintf(msg, sizeof msg, "Save changes to %s?", base_name(notepad_file()));
    } else {
        SDL_snprintf(msg, sizeof msg, "%d files have unsaved changes. Save them?", n);
    }
    SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, app.window, APP_NAME, msg,
                              SDL_arraysize(buttons), buttons, NULL};
    int choice = 0;
    if (!SDL_ShowMessageBox(&box, &choice) || choice == 0) return;
    if (choice == 1 && !notepad_save_all()) {
        show_toast_ms("Could not save every file", 4000);
        return;
    }
    app.quitting = true;
}

static void request_quit(void)
{
    if (app.nvim_ok && app.nvim.attached && !nvim_has_exited(&app.nvim)) {
        /* Let Neovim decide (it refuses with unsaved changes); mdv exits when
         * nvim does. */
        if (app.layout == LAYOUT_VIEWER) {
            app.layout = LAYOUT_SPLIT;
            app.focus = PANE_EDITOR;
            relayout();
        }
        nvim_request_quit(&app.nvim);
    } else if (app.np_ok && notepad_unsaved_count() > 0) {
        ask_save_then_quit();
    } else {
        app.quitting = true;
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
static void editor_key(const SDL_KeyboardEvent *k)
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

static void editor_text(const char *text)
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

/* ------------------------------------------------------------ search -- */

static void search_begin(bool backward)
{
    if (!app.view.doc) return;
    app.searching = true;
    app.search_back = backward;
    app.search[0] = '\0';
    app.search_found = false;
    app.search_origin = view_top_pos(&app.view);
    app.search_scroll0 = app.view.scroll;
    app.dirty = true;
}

/* Incremental: every change searches again from where the search began. */
static void search_update(void)
{
    view_set_highlight(&app.view, app.search);
    if (app.search[0] &&
        view_search(&app.view, app.search, app.search_origin, !app.search_back, NULL,
                    &app.search_index, &app.search_total)) {
        app.search_found = true;
    } else {
        app.search_found = false;
        app.search_index = app.search_total = 0;
        view_select_clear(&app.view);
        view_scroll_to(&app.view, app.search_scroll0);
    }
    app.viewer_scrolled = true;
    app.dirty = true;
}

static void search_end(bool keep)
{
    app.searching = false;
    if (keep && app.search[0]) {
        SDL_strlcpy(app.last_search, app.search, sizeof app.last_search);
        app.last_search_back = app.search_back;
        char msg[300];
        if (!app.search_found) SDL_snprintf(msg, sizeof msg, "Not found: %s", app.search);
        else if (app.search_total > 1) {
            SDL_snprintf(msg, sizeof msg, "Match %d of %d  \xC2\xB7  F3 or n: next, Shift+F3 or N: previous",
                         app.search_index, app.search_total);
        } else {
            SDL_snprintf(msg, sizeof msg, "Match 1 of 1");
        }
        /* Longer than usual: there is a hint to read. */
        show_toast_ms(msg, app.search_found && app.search_total > 1 ? 3500 : 1500);
    } else {
        view_set_highlight(&app.view, NULL);
        view_select_clear(&app.view);
        view_scroll_to(&app.view, app.search_scroll0);
        app.viewer_scrolled = true;
    }
    app.dirty = true;
}

/* n / N: the next match in the search's direction, or against it. */
static void search_next(bool reverse)
{
    if (!app.last_search[0]) return;
    view_set_highlight(&app.view, app.last_search);
    const bool forward = app.last_search_back == reverse;
    SelPos from;
    if (view_has_selection(&app.view)) {
        from = view_selection_start(&app.view);
        if (forward) from.off += 1; /* past the current match */
    } else {
        from = view_top_pos(&app.view);
    }
    bool wrapped = false;
    int index = 0, total = 0;
    if (view_search(&app.view, app.last_search, from, forward, &wrapped, &index, &total)) {
        char msg[160];
        SDL_snprintf(msg, sizeof msg, "Match %d of %d%s", index, total,
                     !wrapped ? "" : forward ? " (hit bottom, continuing at top)"
                                             : " (hit top, continuing at bottom)");
        show_toast(msg);
    } else {
        char msg[300];
        SDL_snprintf(msg, sizeof msg, "Not found: %s", app.last_search);
        show_toast(msg);
    }
    app.viewer_scrolled = true;
    app.dirty = true;
}

static void search_key(const SDL_KeyboardEvent *k)
{
    switch (k->key) {
    case SDLK_ESCAPE:
        search_end(false);
        break;
    case SDLK_RETURN: case SDLK_KP_ENTER:
        search_end(true);
        break;
    case SDLK_BACKSPACE: {
        size_t n = SDL_strlen(app.search);
        if (n == 0) { search_end(false); break; }
        while (n > 0 && ((unsigned char)app.search[n - 1] & 0xC0) == 0x80) --n; /* UTF-8 */
        app.search[n > 0 ? n - 1 : 0] = '\0';
        search_update();
        break;
    }
    default:
        break; /* the text arrives as SDL_EVENT_TEXT_INPUT */
    }
}

static void search_text(const char *text)
{
    SDL_strlcat(app.search, text, sizeof app.search);
    search_update();
}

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

/* Neovim starts only when the editor is first asked for. Spawning the
 * process is quick; nvim's own startup runs while mdv keeps going, and the
 * pane fills in once it draws. */
static void begin_nvim(const char *file)
{
    app.nvim_started = true;
    app.nvim_starting = true;
    nvim_start_async(&app.nvim, file, app.wake_event);
}

static bool ensure_nvim(void)
{
    if (!app.nvim_started) {
        if (!app.fonts_ok) return false;
        begin_nvim(current_path()); /* the tab on screen; others follow when shown */
    }
    if (!app.nvim_starting) return app.nvim_ok;
    app.nvim_starting = false;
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
        show_toast_ms(msg, 4000);
    }
    return app.nvim_ok;
}

/* The editor's text -> the preview, as Neovim's buffer goes. */
static void notepad_preview(void)
{
    const char *path = notepad_file();
    size_t len = 0;
    char *text = path ? notepad_text(&len) : NULL;
    if (text) start_preview_parse(SDL_strdup(path), text, len);
}

/* Without Neovim (not installed, or it failed to start), or always with
 * --notepad, the editor is a Notepad-style pane in mdv's own window: a
 * Windows rich edit control (notepad.c). Created on first use. */
static bool ensure_notepad(void)
{
    if (app.np_ok) return true;
    if (!notepad_available() || !app.fonts_ok) return false;
    const char *path = current_path();
    if (!path) {
        show_toast("Open a file to edit it");
        return false;
    }
    if (!notepad_create(app.window, app.wake_event)) {
        show_toast_ms("Could not create the editor", 4000);
        return false;
    }
    app.np_ok = true;
    notepad_set_colors(app.view.theme.bg, app.view.theme.text, app.dark);
    notepad_open_file(path);
    notepad_preview();
    if (app.nvim.too_old) {
        char msg[160];
        nvim_version_error(msg, sizeof msg, app.nvim.version);
        SDL_strlcat(msg, ": editing in the Notepad editor", sizeof msg);
        show_toast_ms(msg, 6000);
    } else if (!app.force_notepad) {
        show_toast_ms("Neovim not found: editing in the Notepad editor", 4000);
    }
    return true;
}

/* Once per batch of events: the pane's place, which file it shows (the
 * tab on screen) and keyboard focus. Help (F1) is drawn by mdv and would
 * be under the pane, so the pane steps aside meanwhile. */
static void sync_notepad(void)
{
    if (!app.np_ok) return;
    const bool shown = editor_visible() && !app.show_help;
    notepad_set_rect(shown ? &app.editor_rect : NULL);
    const char *p = current_path();
    if (p && (!notepad_file() || !same_path(p, notepad_file()))) {
        notepad_open_file(p);
        notepad_preview();
    }
    notepad_focus(shown && app.focus == PANE_EDITOR);
}

static void notepad_save_key(void)
{
    const char *p = notepad_file();
    if (!p) return;
    char msg[200];
    SDL_snprintf(msg, sizeof msg, notepad_save() ? "Saved %s" : "Could not save %s", base_name(p));
    show_toast(msg);
}

/* What the pane reported: focus from a click, new text, scrolling. */
static void notepad_events(void)
{
    static int last_top = -1;
    static bool last_end;
    int ev = notepad_take_events();
    if (!app.np_ok) return;
    if ((ev & NOTEPAD_FOCUSED) && editor_visible() && app.focus != PANE_EDITOR) {
        app.focus = PANE_EDITOR;
        app.dirty = true;
    }
    if (ev & NOTEPAD_CHANGED) notepad_preview();
    if ((ev & NOTEPAD_SCROLLED) && editor_visible() && viewer_visible()) {
        bool at_end;
        int top = notepad_top_line(&at_end);
        if (top == last_top && at_end == last_end) return;
        last_top = top;
        last_end = at_end;
        if (SDL_GetTicks() - app.sent_at < 250) return; /* the echo of the preview's scroll */
        if (at_end) view_scroll_to_end(&app.view);
        else view_scroll_to_line(&app.view, top);
        app.dirty = true;
    }
}

static void set_layout(Layout layout)
{
    bool ok = app.force_notepad ? ensure_notepad() : ensure_nvim() || ensure_notepad();
    if (!ok) return;
    app.layout = app.layout == layout ? LAYOUT_SPLIT : layout;
    if (app.layout == LAYOUT_SPLIT) app.focus = PANE_EDITOR;
    relayout();
}

/* Ctrl+C: rich text (HTML, plus plain text for apps without formatting).
 * Ctrl+Shift+C: plain text only. */
static void copy_selection(bool rich)
{
    char *text = view_selection_text(&app.view);
    if (!text || !text[0]) {
        SDL_free(text);
        show_toast("Nothing selected");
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
    show_toast(msg);
    SDL_free(html);
    SDL_free(text);
}

/* The copy button of a code block: its raw code as plain text. */
static void copy_code_block(int item)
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
    show_toast(msg);
    SDL_free(text);
    app.dirty = true;
}

static void set_zoom(float zoom);
static void set_text_size(float px);
static void toggle_outline(void);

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
            show_open_dialog();
            return true;
        case SDLK_F: /* find, as everywhere else on Windows (also / and ?) */
            search_begin(false);
            return true;
        case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS:
            set_zoom(app.zoom + 0.1f);
            return true;
        case SDLK_MINUS: case SDLK_KP_MINUS:
            set_zoom(app.zoom - 0.1f);
            return true;
        case SDLK_0: case SDLK_KP_0:
            set_zoom(1.0f);
            return true;
        case SDLK_A:
            view_select_all(&app.view);
            app.dirty = true;
            return true;
        case SDLK_C:
        case SDLK_INSERT:
            copy_selection(true);
            return true;
        default:
            return false;
        }
    }
    switch (k->key) {
    /* The preview's base text size (zoom is the same keys without Shift). */
    case SDLK_EQUALS: case SDLK_PLUS: case SDLK_KP_PLUS:
        set_text_size(app.view.body_px + 1.0f);
        return true;
    case SDLK_MINUS: case SDLK_KP_MINUS:
        set_text_size(app.view.body_px - 1.0f);
        return true;
    case SDLK_0: case SDLK_KP_0:
        set_text_size(VIEW_BODY_PX_DEFAULT);
        return true;
    case SDLK_T: /* outline panel on/off */
        toggle_outline();
        return true;
    case SDLK_C: /* copy the preview selection as plain text */
        if (app.focus != PANE_VIEWER) return false;
        copy_selection(false);
        return true;
    case SDLK_X: /* swap which side the editor is on */
        app.editor_second = !app.editor_second;
        relayout();
        return true;
    case SDLK_O: /* split orientation */
        app.vertical = !app.vertical;
        relayout();
        return true;
    case SDLK_S: /* split on/off (off = viewer only) */
        set_layout(LAYOUT_VIEWER);
        return true;
    case SDLK_E: /* editor only on/off */
        set_layout(LAYOUT_EDITOR);
        return true;
    case SDLK_TAB: /* move keyboard focus between panes */
        if (editor_visible() && viewer_visible()) {
            app.focus = app.focus == PANE_EDITOR ? PANE_VIEWER : PANE_EDITOR;
            relayout();
        }
        return true;
    case SDLK_N: /* new file / open dialog */
        show_open_dialog();
        return true;
    default:
        return false;
    }
}

static bool in_rect(const SDL_FRect *r, float x, float y)
{
    return r->w > 0 && x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

static void to_pixels(float *x, float *y)
{
    /* Mouse coordinates are in window points; layout is in pixels. */
    float s = SDL_GetWindowPixelDensity(app.window);
    *x *= s;
    *y *= s;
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

static void editor_mouse(const char *button, const char *action, float x, float y)
{
    int row, col;
    editor_cell_at(&app.editor, x - app.editor_rect.x, y - app.editor_rect.y, &row, &col);
    nvim_input_mouse(&app.nvim, button, action, mouse_mods(), row, col);
}

static void set_cursor(SDL_SystemCursor id)
{
    static SDL_Cursor *cursors[SDL_SYSTEM_CURSOR_COUNT];
    static int current = -1;
    if ((int)id == current) return;
    if (!cursors[id]) cursors[id] = SDL_CreateSystemCursor(id);
    SDL_SetCursor(cursors[id]);
    current = (int)id;
}

static void set_hand_cursor(bool hand)
{
    set_cursor(hand ? SDL_SYSTEM_CURSOR_POINTER : SDL_SYSTEM_CURSOR_DEFAULT);
}

static void percent_decode(char *s);

/* The link under the mouse changed (url NULL: none). Shown as written,
 * with %20 and friends decoded, like a browser's status bubble. */
static void set_hover_url(const char *url, size_t len)
{
    char buf[sizeof app.hover_url];
    len = SDL_min(len, sizeof buf - 1);
    if (url) SDL_memcpy(buf, url, len);
    buf[url ? len : 0] = 0;
    percent_decode(buf);
    utf8_scrub(buf); /* "%C3" alone, or a character cut at the end */
    for (char *p = buf; *p; ++p) {
        if ((unsigned char)*p < 0x20) *p = ' '; /* a line break in the target */
    }
    if (SDL_strcmp(buf, app.hover_url) == 0) return;
    SDL_strlcpy(app.hover_url, buf, sizeof app.hover_url);
    app.dirty = true;
}

/* Mouse at window pixel (x, y): the copy button of the code block under it
 * and the hand cursor over links and that button. */
static void autoscroll_cursor(void);

static void viewer_hover(float x, float y)
{
    if (app.autoscroll) { /* no buttons, links or URL while it scrolls */
        autoscroll_cursor();
        return;
    }
    bool inside = viewer_visible() && !app.show_help && in_rect(&app.viewer_rect, x, y);
    float vx = x - app.viewer_rect.x, vy = y - app.viewer_rect.y;
    if (view_hover(&app.view, inside ? vx : -1, vy)) app.dirty = true;
    const char *url = NULL;
    size_t len = 0;
    const bool on_button = app.view.hover_button || app.view.hover_diagram || app.view.hover_toggle;
    const bool on_link = inside && !app.view.hover_scrollbar && !on_button &&
                         view_link_at(&app.view, vx, vy, &url, &len);
    set_hand_cursor(inside && !app.view.hover_scrollbar && (on_button || on_link));
    set_hover_url(on_link ? url : NULL, on_link ? len : 0);
}

/* After scrolling, the content under a still mouse has changed. */
static void viewer_hover_at_mouse(void)
{
    float x, y;
    SDL_GetMouseState(&x, &y);
    to_pixels(&x, &y);
    viewer_hover(x, y);
}

/* Web links go to the browser; links to local Markdown files open in mdv
 * (in the editor when it runs); other local files use the OS handler. */
static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* In place: "My%20Notes.md" -> "My Notes.md". */
static void percent_decode(char *s)
{
    char *w = s;
    for (const char *r = s; *r; ++r) {
        int hi, lo;
        if (r[0] == '%' && (hi = hex_digit(r[1])) >= 0 && (lo = hex_digit(r[2])) >= 0) {
            *w++ = (char)(hi * 16 + lo);
            r += 2;
        } else {
            *w++ = *r;
        }
    }
    *w = 0;
}

static bool is_markdown_path(const char *path)
{
    static const char *const exts[] = {".md", ".markdown", ".mdown", ".mkd", ".mkdn"};
    size_t n = SDL_strlen(path);
    for (size_t i = 0; i < SDL_arraysize(exts); ++i) {
        size_t e = SDL_strlen(exts[i]);
        if (n > e && SDL_strcasecmp(path + n - e, exts[i]) == 0) return true;
    }
    return false;
}

/* ------------------------------------------- back / forward, anchors -- */

static const char *current_path(void);

/* The same file, however it was spelled ("docs/a.md", "C:\\x\\docs\\a.md"). */
static bool same_path(const char *a, const char *b)
{
    char *x = absolute_path(a), *y = absolute_path(b);
#ifdef _WIN32
    bool same = x && y && SDL_strcasecmp(x, y) == 0;
#else
    bool same = x && y && SDL_strcmp(x, y) == 0;
#endif
    SDL_free(x);
    SDL_free(y);
    return same;
}

static void history_push(HistoryEntry *stack, int *count, const char *path, float scroll)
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

static void history_clear(HistoryEntry *stack, int *count)
{
    for (int i = 0; i < *count; ++i) SDL_free(stack[i].path);
    *count = 0;
}

/* The scroll position without zoom and display scale, so it means the same
 * place after either changes. */
static float unscaled_scroll(void)
{
    return app.view.scale > 0 ? app.view.scroll / app.view.scale : 0;
}

/* Before following a link: where to come back to. */
static void remember_location(void)
{
    const char *p = current_path();
    if (!p || !app.view.doc) return;
    Tab *t = cur_tab();
    history_push(t->back, &t->back_count, p, unscaled_scroll());
    history_clear(t->forward, &t->forward_count);
}

static void jump_to_block(int block)
{
    view_scroll_to_item(&app.view, block);
    app.viewer_scrolled = true;
    app.dirty = true;
}

/* "#heading" in the document on screen. */
static void jump_to_anchor(const char *anchor)
{
    int block = outline_find(&app.outline, anchor);
    if (block < 0) {
        char *shown = SDL_strdup(anchor[0] == '#' ? anchor + 1 : anchor);
        if (shown) percent_decode(shown);
        char msg[160];
        SDL_snprintf(msg, sizeof msg, "No heading for #%s", shown ? shown : "");
        SDL_free(shown);
        show_toast(msg);
        return;
    }
    remember_location();
    jump_to_block(block);
}

/* Following a link, dropping a file or picking one in the open dialog:
 * the place left behind goes on the back list. */
static void navigate_to_file(const char *path, const char *anchor)
{
    const char *cur = current_path();
    if (cur && app.view.doc && same_path(cur, path)) {
        if (anchor && anchor[0]) jump_to_anchor(anchor);
        return;
    }
    remember_location();
    Tab *t = cur_tab();
    SDL_free(t->pending_anchor);
    t->pending_anchor = anchor && anchor[0] ? SDL_strdup(anchor) : NULL;
    t->pending_scroll = -1;
    open_file(path);
}

/* Alt+Left / Alt+Right, the mouse's back / forward buttons. */
static void go_history(bool forward)
{
    Tab *t = cur_tab();
    HistoryEntry *from = forward ? t->forward : t->back;
    int *from_count = forward ? &t->forward_count : &t->back_count;
    HistoryEntry *to = forward ? t->back : t->forward;
    int *to_count = forward ? &t->back_count : &t->forward_count;
    if (*from_count == 0) {
        show_toast(forward ? "Nothing to go forward to" : "Nothing to go back to");
        return;
    }
    HistoryEntry e = from[--*from_count];
    const char *cur = current_path();
    if (cur && app.view.doc) history_push(to, to_count, cur, unscaled_scroll());
    if (cur && app.view.doc && same_path(cur, e.path)) {
        view_scroll_to(&app.view, e.scroll * app.view.scale);
        app.viewer_scrolled = true;
        app.dirty = true;
    } else {
        SDL_free(t->pending_anchor);
        t->pending_anchor = NULL;
        t->pending_scroll = e.scroll;
        open_file(e.path);
    }
    SDL_free(e.path);
}

static void open_in_tab(const char *path, bool activate, const char *anchor);
static const char *base_name(const char *path);

/* The diagram of a ```mermaid / ```plantuml / ... block, in the browser. */
static void open_diagram(int item)
{
    char *url = view_diagram_url(&app.view, item);
    const char *site = view_diagram_site(&app.view, item);
    char msg[96];
    if (url && SDL_OpenURL(url)) SDL_snprintf(msg, sizeof msg, "Opened the diagram on %s", site);
    else SDL_snprintf(msg, sizeof msg, "Cannot open the diagram on %s", site ? site : "the web");
    show_toast(msg);
    SDL_free(url);
}

/* "scheme:" in front (RFC 3986: a letter, then letters, digits, + - .).
 * One letter is a drive ("C:/notes.md"), not a scheme. */
static bool has_url_scheme(const char *u)
{
    if (!SDL_isalpha((unsigned char)u[0])) return false;
    size_t i = 1;
    while (SDL_isalnum((unsigned char)u[i]) || u[i] == '+' || u[i] == '-' || u[i] == '.') ++i;
    return u[i] == ':' && i >= 2;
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
        SDL_snprintf(msg, sizeof msg, "Cannot open %s", base_name(path));
        show_toast(msg);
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
            SDL_snprintf(msg, sizeof msg, "Opened %s without line %d: %s", base_name(path), line, why);
            show_toast_ms(msg, 6000);
        }
    } else if (version > 0 && link_open_in_nvim(path, line)) {
        SDL_snprintf(msg, sizeof msg, "Opened %s at line %d in Neovim", base_name(path), line);
        show_toast(msg);
    } else if (open_in_os(path)) {
        SDL_snprintf(msg, sizeof msg, "Opened %s (line %d needs Neovim on PATH)", base_name(path), line);
        show_toast(msg);
    }
}

/* new_tab: Ctrl+click or middle click, a Markdown file opens in a new tab
 * behind the one on screen. */
static void open_link(const char *url, size_t len, bool new_tab)
{
    char *u = SDL_strndup(url, len);
    if (u[0] == '#') { /* a heading in this document */
        if (u[1]) jump_to_anchor(u);
        SDL_free(u);
        return;
    }
    char *local = u;
    if (SDL_strncasecmp(u, "file://", 7) == 0) {
        /* file:///C:/x.md and file:///home/x.md: local files like any other. */
        local = u + 7;
        if (local[0] == '/' && local[1] && local[2] == ':') ++local;
    } else if (has_url_scheme(u)) { /* https:, mailto:, tel:, ... */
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
    percent_decode(local);
    if (!local[0]) { SDL_free(anchor); SDL_free(u); return; }

    const char *doc_path = app.view.doc ? app.view.doc->path : NULL;
    if (!doc_path || !doc_path[0]) doc_path = current_path();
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
    if (line > 0 && !is_markdown_path(path)) { /* source.cs#L45 */
        open_at_line(path, line);
    } else if (is_markdown_path(path)) {
        if (new_tab) {
            open_in_tab(path, false, anchor);
            char msg[160];
            SDL_snprintf(msg, sizeof msg, "Opened %s in a new tab", base_name(path));
            show_toast(msg);
        } else {
            navigate_to_file(path, anchor);
        }
    } else {
        open_in_os(path);
    }
    SDL_free(anchor);
    SDL_free(path);
    SDL_free(u);
}

/* Light / dark: the system theme, --light / --dark, or F8. */
static void set_dark(bool dark)
{
    if (dark == app.dark || !app.fonts_ok) return;
    app.dark = dark;
    chrome_set_dark(dark);
    /* Colours are baked into texts at creation; rebuild them. */
    Document *doc = app.view.doc;
    app.view.doc = NULL;
    app.view.theme = dark ? THEME_DARK : THEME_LIGHT;
    view_set_document(&app.view, doc, true);
    if (app.np_ok) notepad_set_colors(app.view.theme.bg, app.view.theme.text, dark);
    app.dirty = true;
}

/* F8 or the sun / moon button: the other theme. mdv keeps it (also after
 * a restart) and stops following Windows, until a switch lands on the
 * theme Windows uses: then it follows Windows again. */
static void toggle_theme(void)
{
    if (!app.fonts_ok) return;
    const SDL_SystemTheme sys = SDL_GetSystemTheme();
    set_dark(!app.dark);
    app.theme_forced = sys == SDL_SYSTEM_THEME_UNKNOWN || app.dark != (sys == SDL_SYSTEM_THEME_DARK);
    app.theme_changed = true;
    if (app.theme_forced) show_toast(app.dark ? "Dark theme" : "Light theme");
    else show_toast(app.dark ? "Dark theme (follows Windows)" : "Light theme (follows Windows)");
}

/* Sans-serif / serif body text: --serif, F7, or the "Aa" button. */
static void toggle_serif(void)
{
    if (!app.fonts_ok) return;
    app.font_changed = true;
    view_set_serif(&app.view, !app.view.serif);
    show_toast(app.view.serif ? "Serif font (Source Serif 4)" : "Sans-serif font (Open Sans)");
    app.dirty = true;
}

/* ----------------------------------------------------- file actions -- */

/* The open file's path as mdv knows it (may be relative), or NULL. */
static const char *current_path(void)
{
    const char *p = app.tab_count ? cur_tab()->path : NULL;
    return p && p[0] ? p : NULL;
}

static const char *base_name(const char *path)
{
    const char *name = path;
    for (const char *q = path; *q; ++q) if (*q == '/' || *q == '\\') name = q + 1;
    return name;
}

/* An absolute path, with the platform's separators. Free with SDL_free. */
static char *absolute_path(const char *path)
{
    bool absolute = path[0] == '/' || path[0] == '\\' ||
                    (path[0] && path[1] == ':' && (path[2] == '/' || path[2] == '\\'));
    char *out = NULL;
    if (absolute) {
        out = SDL_strdup(path);
    } else {
        char *cwd = SDL_GetCurrentDirectory(); /* ends with a separator */
        while (path[0] == '.' && (path[1] == '/' || path[1] == '\\')) path += 2;
        SDL_asprintf(&out, "%s%s", cwd ? cwd : "", path);
        SDL_free(cwd);
    }
#ifdef _WIN32
    for (char *q = out; q && *q; ++q) if (*q == '/') *q = '\\';
#endif
    return out;
}

/* F2 */
static void copy_path(void)
{
    const char *p = current_path();
    if (!p) {
        show_toast("No file is open");
        return;
    }
    char *abs = absolute_path(p);
    char msg[160];
    if (abs && SDL_SetClipboardText(abs)) SDL_snprintf(msg, sizeof msg, "Copied the path of %s", base_name(abs));
    else SDL_snprintf(msg, sizeof msg, "Could not copy: %s", SDL_GetError());
    show_toast(msg);
    SDL_free(abs);
}

/* F5: through Neovim when it has the file (it keeps unsaved edits safe),
 * otherwise straight from disk; the scroll position is kept. */
static void reload_file(void)
{
    if (app.np_ok && notepad_file()) {
        char msg[200];
        if (notepad_modified()) {
            show_toast("The editor has unsaved changes (Ctrl+S saves them)");
        } else if (notepad_reload()) {
            notepad_preview();
            SDL_snprintf(msg, sizeof msg, "Reloaded %s", base_name(notepad_file()));
            show_toast(msg);
        }
        return;
    }
    if (app.nvim_ok && app.nvim.attached) {
        nvim_reload(&app.nvim);
        return;
    }
    const char *p = current_path();
    if (!p) {
        show_toast("No file to reload");
        return;
    }
    start_load_tab(cur_tab());
    char msg[160];
    SDL_snprintf(msg, sizeof msg, "Reloaded %s", base_name(p));
    show_toast(msg);
}

/* Auto-reload: the watched file changed. Neovim re-reads it unless its
 * buffer has unsaved edits (the preview follows the buffer); without the
 * editor the preview reads it again, keeping the scroll position. */
static void file_changed_on_disk(const char *path)
{
    const char *p = current_path();
    if (!p || SDL_strcmp(p, path) != 0) return; /* an older watch */
    if (app.np_ok && notepad_file() && same_path(notepad_file(), p)) {
        /* Unless it has unsaved text: then the preview stays with it. */
        if (notepad_check_disk()) notepad_preview();
        return;
    }
    if (app.nvim_ok && app.nvim.attached) nvim_checktime(&app.nvim);
    else start_load_tab(cur_tab());
}

/* Preview zoom, 50% to 300% in steps of 10%. */
static void set_zoom(float zoom)
{
    zoom = SDL_clamp(SDL_roundf(zoom * 10.0f) / 10.0f, 0.5f, 3.0f);
    char msg[32];
    SDL_snprintf(msg, sizeof msg, "Zoom %d%%", (int)SDL_lroundf(zoom * 100.0f));
    show_toast(msg);
    if (zoom == app.zoom) return;
    app.zoom = zoom;
    relayout();
}

/* Ctrl+Shift+= / Ctrl+Shift+-: the preview's base text size, 10 to 32 px
 * in steps of 1 (saved); zoom multiplies it. */
static void set_text_size(float px)
{
    const bool changed = view_set_body_px(&app.view, px);
    char msg[48];
    SDL_snprintf(msg, sizeof msg, "Text size %d px", (int)app.view.body_px);
    show_toast(msg);
    if (changed) relayout();
}

static void toggle_outline(void)
{
    app.outline.visible = !app.outline.visible;
    relayout();
}

/* -------------------------------------------------------------- tabs -- */

static Tab *tab_new(const char *path)
{
    Tab *t = SDL_calloc(1, sizeof(Tab));
    if (!t) return NULL;
    if (app.tab_count == app.tab_cap) {
        int cap = SDL_max(8, app.tab_cap * 2);
        Tab **tabs = SDL_realloc(app.tabs, sizeof(Tab *) * (size_t)cap);
        if (!tabs) {
            SDL_free(t);
            return NULL;
        }
        app.tabs = tabs;
        app.tab_cap = cap;
    }
    t->id = ++app.next_tab_id;
    t->path = path ? SDL_strdup(path) : NULL;
    t->pending_scroll = -1;
    app.tabs[app.tab_count++] = t;
    return t;
}

static void tab_free(Tab *t)
{
    document_free(t->doc);
    history_clear(t->back, &t->back_count);
    history_clear(t->forward, &t->forward_count);
    SDL_free(t->pending_anchor);
    SDL_free(t->path);
    SDL_free(t);
}

/* The tab that has this file open, -1 if none. */
static int tab_find(const char *path)
{
    for (int i = 0; i < app.tab_count; ++i) {
        if (app.tabs[i]->path && same_path(app.tabs[i]->path, path)) return i;
    }
    return -1;
}

/* The file changed on disk since this document was read from it. */
static bool changed_since(const Tab *t, const Document *doc)
{
    SDL_PathInfo info;
    if (!t->path || !SDL_GetPathInfo(t->path, &info)) return doc->mtime != 0;
    return info.modify_time != doc->mtime;
}

/* Puts tab i on screen. The one that was there keeps its document and
 * scroll position. tell_nvim: Neovim switches to the tab's file too (not
 * when Neovim itself went there). */
static void activate_tab(int i, bool tell_nvim)
{
    if (i < 0 || i >= app.tab_count || i == app.active) return;
    if (app.searching) search_end(false);
    view_select_clear(&app.view);
    view_set_highlight(&app.view, NULL);
    Tab *old = cur_tab();
    old->scroll = unscaled_scroll();
    /* Take the document out of the view without freeing it. */
    document_free(old->doc);
    old->doc = app.view.doc;
    app.view.doc = NULL;

    app.active = i;
    Tab *t = cur_tab();
    Document *doc = t->doc;
    t->doc = NULL;
    view_set_document(&app.view, doc, false);
    app.sweep_images = true;
    outline_sync(&app.outline, doc);
    if (doc && !doc->error) {
        if (t->pending_anchor || t->pending_scroll >= 0) {
            apply_pending_position();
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
            if (tell_nvim) nvim_edit_tab_file(t->path);
        } else if (!doc || changed_since(t, doc)) {
            /* Not read yet, or changed while parked: (re)read it, keeping
             * the scroll position. */
            start_load_tab(t);
        }
    } else {
        watch_stop();
    }
    update_title();
    app.viewer_scrolled = true;
    app.dirty = true;
}

static void next_tab(int step)
{
    if (app.tab_count < 2) return;
    activate_tab(((app.active + step) % app.tab_count + app.tab_count) % app.tab_count, true);
}

/* Ctrl+Shift+PgUp / PgDn and dragging: moves the tab on screen. */
static void move_tab(int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= app.tab_count || to >= app.tab_count) return;
    Tab *t = app.tabs[from];
    if (from < to) SDL_memmove(&app.tabs[from], &app.tabs[from + 1], sizeof(Tab *) * (size_t)(to - from));
    else SDL_memmove(&app.tabs[to + 1], &app.tabs[to], sizeof(Tab *) * (size_t)(from - to));
    app.tabs[to] = t;
    if (app.active == from) app.active = to;
    else if (from < app.active && to >= app.active) --app.active;
    else if (from > app.active && to <= app.active) ++app.active;
    app.tabbar.shown_active = -1; /* keep it in view */
    app.dirty = true;
}

/* Ctrl+W, Ctrl+F4, the tab's close button, a middle click on it. */
static void close_tab(int i)
{
    if (i < 0 || i >= app.tab_count) return;
    Tab *t = app.tabs[i];
    if (app.tab_count == 1) {
        /* The last one: back to the empty window (mdv stays open). */
        if (!t->path && !app.view.doc) return;
        if (app.searching) search_end(false);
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
        t->id = ++app.next_tab_id;
        watch_stop();
        update_title();
        tabbar_drop_texts(&app.tabbar);
        relayout();
        app.sweep_images = true;
        return;
    }
    char *path = t->path ? SDL_strdup(t->path) : NULL;
    if (i == app.active) activate_tab(i + 1 < app.tab_count ? i + 1 : i - 1, true);
    SDL_memmove(&app.tabs[i], &app.tabs[i + 1], sizeof(Tab *) * (size_t)(app.tab_count - i - 1));
    --app.tab_count;
    if (i < app.active) --app.active;
    tab_free(t);
    /* Neovim forgets the file too, unless it has unsaved changes or
     * another tab still shows it. */
    if (path && app.nvim_ok && app.nvim.attached && tab_find(path) < 0) nvim_forget_file(&app.nvim, path);
    SDL_free(path);
    app.tabbar.shown_active = -1;
    tabbar_drop_texts(&app.tabbar);
    if (app.tab_count == 1) relayout(); /* the strip goes away */
    app.sweep_images = true;
    app.dirty = true;
}

/* Opening files (command line, Ctrl+O, drag and drop, Ctrl+click): each
 * in a tab of its own. A file already open just has its tab shown, and
 * an empty window's tab is used for the first file. */
static void open_in_tab(const char *path, bool activate, const char *anchor)
{
    int i = tab_find(path);
    if (i < 0 && !current_path() && !app.view.doc) {
        /* The empty tab on screen. */
        Tab *t = cur_tab();
        SDL_free(t->pending_anchor);
        t->pending_anchor = anchor && anchor[0] ? SDL_strdup(anchor) : NULL;
        t->pending_scroll = -1;
        open_file(path);
        update_title();
        return;
    }
    if (i < 0) {
        Tab *t = tab_new(path);
        if (!t) return;
        i = app.tab_count - 1;
        t->pending_anchor = anchor && anchor[0] ? SDL_strdup(anchor) : NULL;
        if (app.tab_count == 2) relayout(); /* the strip appears */
        /* Read it now: shown later, it is then ready at once. (Neovim
         * opens it when the tab is shown.) */
        if (!activate || !(app.nvim_ok && app.nvim.attached)) start_load_tab(t);
    } else if (anchor && anchor[0]) {
        Tab *t = app.tabs[i];
        SDL_free(t->pending_anchor);
        t->pending_anchor = SDL_strdup(anchor);
        if (i == app.active) {
            jump_to_anchor(anchor);
            SDL_free(t->pending_anchor);
            t->pending_anchor = NULL;
        }
    }
    if (activate) activate_tab(i, true);
    app.dirty = true;
}

/* After the first page is up: read the other command-line files in the
 * background, one after the other, so their tabs open instantly. */
static void preload_tabs(void)
{
    app.preloaded = true;
    LoadJob *first = NULL, **link = &first;
    int n = 0;
    for (int i = 0; i < app.tab_count; ++i) {
        Tab *t = app.tabs[i];
        if (i == app.active || !t->path || t->requested || t->doc) continue;
        LoadJob *job = SDL_calloc(1, sizeof(LoadJob));
        if (!job) break;
        job->path = SDL_strdup(t->path);
        job->tag = t->id;
        t->requested = true;
        *link = job;
        link = &job->next;
        ++n;
    }
    if (!first) return;
    SDL_AddAtomicInt(&app.loads_pending, n);
    SDL_Thread *th = SDL_CreateThread(preload_thread_main, "mdv-preload", first);
    if (th) {
        SDL_DetachThread(th);
    } else {
        SDL_AddAtomicInt(&app.loads_pending, -n);
        for (LoadJob *j = first; j;) {
            LoadJob *next = j->next;
            SDL_free(j->path);
            SDL_free(j);
            j = next;
        }
        for (int i = 0; i < app.tab_count; ++i) if (i != app.active && !app.tabs[i]->doc) app.tabs[i]->requested = false;
    }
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
            next_tab(1);
            return true;
        }
        /* Ctrl+Shift+Tab moves the focus between the panes while both are
         * shown; with one pane it goes to the previous tab. */
        if (editor_visible() && viewer_visible()) return false;
        next_tab(-1);
        return true;
    case SDLK_PAGEDOWN:
    case SDLK_PAGEUP: {
        const int step = k->key == SDLK_PAGEDOWN ? 1 : -1;
        if (shift) move_tab(app.active, SDL_clamp(app.active + step, 0, app.tab_count - 1));
        else next_tab(step);
        return true;
    }
    case SDLK_F4:
        if (shift) return false;
        close_tab(app.active);
        return true;
    case SDLK_W:
        if (shift || app.focus != PANE_VIEWER) return false;
        close_tab(app.active);
        return true;
    default:
        /* Ctrl+1 ... Ctrl+8: that tab, Ctrl+9: the last one. */
        if (!shift && app.focus == PANE_VIEWER && k->key >= SDLK_1 && k->key <= SDLK_9) {
            int n = (int)(k->key - SDLK_1);
            activate_tab(k->key == SDLK_9 ? app.tab_count - 1 : SDL_min(n, app.tab_count - 1), true);
            return true;
        }
        return false;
    }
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
    ev.user.code = 2;
    ev.user.data1 = copy;
    if (!SDL_PushEvent(&ev)) SDL_free(copy);
}

/* F12: asks where to save, then save_png() does the work. */
static void show_save_png_dialog(void)
{
    if (!app.fonts_ok || !app.view.doc || app.view.doc->error || app.view.doc->block_count == 0) {
        show_toast("Nothing to render");
        return;
    }
    static const SDL_DialogFileFilter filters[] = {{"PNG image", "png"}};
    char *def = NULL;
    const char *p = current_path();
    if (p) {
        char *abs = absolute_path(p);
        if (abs) {
            char *dot = SDL_strrchr(abs, '.');
            if (dot && dot > base_name(abs)) *dot = 0;
            SDL_asprintf(&def, "%s.png", abs);
            SDL_free(abs);
        }
    }
    SDL_ShowSaveFileDialog(save_dialog_done, NULL, app.window, filters, 1, def);
    SDL_free(def);
}

static void save_png(const char *chosen)
{
    char *path = NULL;
    const char *dot = SDL_strrchr(base_name(chosen), '.');
    if (dot && SDL_strcasecmp(dot, ".png") == 0) path = SDL_strdup(chosen);
    else SDL_asprintf(&path, "%s.png", chosen);

    /* The picture has the same width whatever the window's size (maximized
     * or not, split or not): the text column with its margins, as mdv --png
     * makes it. The window's own layout comes back afterwards. */
    View *v = &app.view;
    const float old_w = v->width, old_h = v->height, scale = v->scale;
    const float pic_w = SDL_ceilf(view_natural_width(scale));
    if (pic_w != old_w) view_layout(v, pic_w, old_h, scale);

    /* Images below the fold may not be loaded yet: give them a moment. */
    view_layout_all(v);
    const Uint64 start = SDL_GetTicks();
    while (images_loading() && SDL_GetTicks() - start < 3000) SDL_Delay(10);
    if (images_pump(app.renderer)) view_relayout(v);

    const char *error = NULL;
    SDL_Surface *img = view_render_surface(v, app.renderer, &error);
    if (pic_w != old_w) view_layout(v, old_w, old_h, scale);
    char msg[160];
    if (img && IMG_SavePNG(img, path)) {
        SDL_snprintf(msg, sizeof msg, "Saved %s (%d x %d)", base_name(path), img->w, img->h);
    } else {
        SDL_snprintf(msg, sizeof msg, "Could not save the image: %s", error ? error : SDL_GetError());
    }
    show_toast_ms(msg, 2500);
    SDL_DestroySurface(img);
    SDL_free(path);
    app.dirty = true;
}

/* Returns false when the app should quit. */
/* ---------------------------------------------------------- settings -- */

/* The window's normal (not maximized / minimized) place, kept up to date
 * so it can be saved when mdv closes, whatever state it is in then. */
static void remember_window_place(void)
{
    if (!app.window) return;
    const SDL_WindowFlags f = SDL_GetWindowFlags(app.window);
    if (f & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIDDEN)) return;
    int x, y, w, h;
    if (!SDL_GetWindowPosition(app.window, &x, &y) || !SDL_GetWindowSize(app.window, &w, &h)) return;
    app.win_x = x, app.win_y = y, app.win_w = w, app.win_h = h;
    app.win_known = true;
}

#ifndef _WIN32
/* A saved window place is used only when a good part of its title bar is
 * on a screen now (screens change: a laptop away from its monitor). */
static bool place_on_screen(const Settings *st)
{
    int count = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&count);
    bool ok = false;
    const SDL_Rect bar = {st->x, st->y, st->w, 32};
    for (int i = 0; ids && i < count && !ok; ++i) {
        SDL_Rect usable, cut;
        if (SDL_GetDisplayUsableBounds(ids[i], &usable) && SDL_GetRectIntersection(&bar, &usable, &cut)) {
            ok = cut.w >= SDL_min(st->w, 120) && cut.h >= 16;
        }
    }
    SDL_free(ids);
    return ok;
}
#endif

/* What to remember: the choices made in this run. A theme or font given on
 * the command line is for that run only, so unless it was changed in mdv,
 * the saved one stays. */
static void save_settings(const Settings *loaded, const CliOptions *opts)
{
    Settings st = *loaded;
    if (app.theme_changed || !opts->theme_set) {
        st.theme = !app.theme_forced ? CLI_THEME_SYSTEM : app.dark ? CLI_THEME_DARK : CLI_THEME_LIGHT;
    }
    if (app.font_changed || !opts->serif_set) st.serif = app.view.serif;
    st.zoom = app.zoom;
    st.text_size = (int)app.view.body_px;
    st.vertical = app.vertical;
    st.editor_second = app.editor_second;
    int place[4];
    bool maximized = false;
    if (chrome_get_place(place, &maximized)) { /* Windows: exact, frame included */
        st.has_window = true;
        st.x = place[0], st.y = place[1], st.w = place[2], st.h = place[3];
        st.maximized = maximized;
    } else if (app.win_known) {
        st.has_window = true;
        st.x = app.win_x, st.y = app.win_y, st.w = app.win_w, st.h = app.win_h;
        st.maximized = (SDL_GetWindowFlags(app.window) & SDL_WINDOW_MAXIMIZED) != 0;
    }
    settings_save(&st);
}

/* ------------------------------------------------------- autoscroll -- */

/* Middle click in the preview, like a browser: a mark stays where it was
 * clicked and the page scrolls up or down while the mouse is above or
 * below it, faster the farther away. Released after a drag, the middle
 * button ends it; after a plain click it lasts until the next click, key
 * or wheel turn. */

#define AUTOSCROLL_DEAD 15.0f /* points around the mark that do not scroll */

/* The mouse in window pixels, also when it is outside the window. */
static void autoscroll_mouse(float *x, float *y)
{
    if (SDL_GetMouseFocus() == app.window) {
        SDL_GetMouseState(x, y);
    } else {
        int wx = 0, wy = 0;
        SDL_GetGlobalMouseState(x, y);
        SDL_GetWindowPosition(app.window, &wx, &wy);
        *x -= (float)wx;
        *y -= (float)wy;
    }
    to_pixels(x, y);
}

/* Mouse distance from the mark, in points: negative above it. */
static float autoscroll_offset(void)
{
    float x, y;
    autoscroll_mouse(&x, &y);
    return (y - app.autoscroll_y) / display_scale();
}

static void autoscroll_cursor(void)
{
    const float d = autoscroll_offset();
    set_cursor(d < -AUTOSCROLL_DEAD ? SDL_SYSTEM_CURSOR_N_RESIZE
             : d > AUTOSCROLL_DEAD  ? SDL_SYSTEM_CURSOR_S_RESIZE
                                    : SDL_SYSTEM_CURSOR_NS_RESIZE);
}

static bool autoscroll_start(float x, float y)
{
    View *v = &app.view;
    if (!v->doc || v->doc->error || v->doc->block_count == 0) return false;
    /* Nothing to scroll: a browser shows no mark either. */
    if (v->content_height <= v->height + 1 && !view_layout_pending(v)) return false;
    app.autoscroll = true;
    app.autoscroll_held = true;
    app.autoscroll_dragged = false;
    app.autoscroll_x = x;
    app.autoscroll_y = y;
    app.autoscroll_start = app.autoscroll_tick = SDL_GetTicksNS();
    view_hover(v, -1, 0); /* no copy button while scrolling */
    set_hover_url(NULL, 0);
    autoscroll_cursor();
    app.dirty = true;
    return true;
}

static void autoscroll_stop(void)
{
    if (!app.autoscroll) return;
    app.autoscroll = false;
    app.autoscroll_held = false;
    set_cursor(SDL_SYSTEM_CURSOR_DEFAULT);
    app.dirty = true;
    float x, y;
    autoscroll_mouse(&x, &y);
    viewer_hover(x, y); /* the hand again over a link */
}

/* Called every frame while it is on: scroll by speed * elapsed time. */
static void autoscroll_step(void)
{
    if (!viewer_visible() || !app.view.doc || app.show_help) {
        autoscroll_stop();
        return;
    }
    const Uint64 now = SDL_GetTicksNS();
    float dt = (float)(now - app.autoscroll_tick) / 1e9f;
    app.autoscroll_tick = now;
    if (dt > 0.05f) dt = 0.05f; /* after a stall, no sudden jump */
    const float d = autoscroll_offset();
    const float a = SDL_fabsf(d) - AUTOSCROLL_DEAD;
    if (a > 0 && app.autoscroll_held) app.autoscroll_dragged = true;
    autoscroll_cursor();
    if (a <= 0) return;
    /* Points per second: gentle near the mark, quick far from it. */
    const float speed = a * 4.0f + a * a * 0.015f;
    const float before = app.view.scroll;
    view_scroll_by(&app.view, (d < 0 ? -speed : speed) * dt * display_scale());
    if (app.view.scroll != before) {
        app.viewer_scrolled = true;
        app.dirty = true;
    }
}

/* Input while it is on. Returns true when the event is used up. */
static bool autoscroll_event(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
        autoscroll_stop();
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        /* Any click ends it, and only that. */
        autoscroll_stop();
        return true;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button == SDL_BUTTON_MIDDLE && app.autoscroll_held) {
            app.autoscroll_held = false;
            /* Held and dragged: scrolling ends with the release. */
            if (app.autoscroll_dragged) autoscroll_stop();
        }
        return true;
    case SDL_EVENT_MOUSE_MOTION:
        autoscroll_cursor();
        return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        autoscroll_stop();
        return false;
    default:
        return false;
    }
}

/* The mark at the origin: a round badge with arrows up and down. */
static void draw_autoscroll(SDL_Renderer *r)
{
    if (!app.autoscroll) return;
    const Theme *th = &app.view.theme;
    const float s = display_scale();
    const float cx = SDL_floorf(app.autoscroll_x) + 0.5f, cy = SDL_floorf(app.autoscroll_y) + 0.5f;
    const float rad = 15.0f * s, edge = SDL_max(1.0f, SDL_floorf(s));
    enum { SEG = 40 };
    SDL_Vertex vtx[2 * (SEG + 1) + 9];
    int idx[6 * SEG + 9];
    SDL_FColor ring = {th->muted.r / 255.0f, th->muted.g / 255.0f, th->muted.b / 255.0f, 0.9f};
    SDL_FColor fill = {th->bg.r / 255.0f, th->bg.g / 255.0f, th->bg.b / 255.0f, 0.92f};
    SDL_FColor ink = {th->text.r / 255.0f, th->text.g / 255.0f, th->text.b / 255.0f, 0.85f};
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    /* Disc: a fan around the centre (vertex 0), then the ring outside it. */
    int nv = 0, ni = 0;
    vtx[nv++] = (SDL_Vertex){{cx, cy}, fill, {0, 0}};
    for (int i = 0; i <= SEG; ++i) {
        const float t = (float)i * 2.0f * SDL_PI_F / SEG;
        vtx[nv++] = (SDL_Vertex){{cx + SDL_cosf(t) * (rad - edge), cy + SDL_sinf(t) * (rad - edge)}, fill, {0, 0}};
    }
    for (int i = 0; i < SEG; ++i) {
        idx[ni++] = 0;
        idx[ni++] = 1 + i;
        idx[ni++] = 2 + i;
    }
    SDL_RenderGeometry(r, NULL, vtx, nv, idx, ni);

    nv = ni = 0;
    for (int i = 0; i <= SEG; ++i) {
        const float t = (float)i * 2.0f * SDL_PI_F / SEG, c = SDL_cosf(t), sn = SDL_sinf(t);
        vtx[nv++] = (SDL_Vertex){{cx + c * (rad - edge), cy + sn * (rad - edge)}, ring, {0, 0}};
        vtx[nv++] = (SDL_Vertex){{cx + c * rad, cy + sn * rad}, ring, {0, 0}};
    }
    for (int i = 0; i < SEG; ++i) {
        const int a = 2 * i;
        idx[ni++] = a; idx[ni++] = a + 1; idx[ni++] = a + 2;
        idx[ni++] = a + 1; idx[ni++] = a + 3; idx[ni++] = a + 2;
    }
    SDL_RenderGeometry(r, NULL, vtx, nv, idx, ni);

    /* Arrows (the one in the scrolling direction stronger) and a dot. */
    const float d = autoscroll_offset();
    const float aw = 5.0f * s, ah = 5.0f * s, gap = 4.0f * s, dot = 1.6f * s;
    SDL_FColor up = ink, down = ink;
    if (d < -AUTOSCROLL_DEAD) down.a = 0.35f;
    else if (d > AUTOSCROLL_DEAD) up.a = 0.35f;
    nv = ni = 0;
    vtx[nv++] = (SDL_Vertex){{cx, cy - gap - ah}, up, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx - aw, cy - gap}, up, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx + aw, cy - gap}, up, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx, cy + gap + ah}, down, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx + aw, cy + gap}, down, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx - aw, cy + gap}, down, {0, 0}};
    for (int i = 0; i < 6; ++i) idx[ni++] = i;
    SDL_RenderGeometry(r, NULL, vtx, nv, idx, ni);
    SDL_FRect sq = {cx - dot, cy - dot, 2 * dot, 2 * dot};
    SDL_SetRenderDrawColorFloat(r, ink.r, ink.g, ink.b, ink.a);
    SDL_RenderFillRect(r, &sq);
}

static bool handle_event(const SDL_Event *e)
{
    if (app.autoscroll && autoscroll_event(e)) return true;
    switch (e->type) {
    case SDL_EVENT_QUIT:
        request_quit();
        break;
    case SDL_EVENT_KEY_DOWN:
        if (e->key.key == SDLK_F1 && !(e->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
            app.show_help = !app.show_help;
            app.help_scroll = 0;
            app.dirty = true;
            break;
        }
        if (app.show_help) {
            if (help_key(e->key.key)) break;
            /* Any other key just closes the help. */
            bool modifier = e->key.key == SDLK_LSHIFT || e->key.key == SDLK_RSHIFT ||
                            e->key.key == SDLK_LCTRL || e->key.key == SDLK_RCTRL ||
                            e->key.key == SDLK_LALT || e->key.key == SDLK_RALT;
            if (!modifier) {
                app.show_help = false;
                app.dirty = true;
            }
            break;
        }
        if (app.searching) {
            search_key(&e->key);
            break;
        }
        if (!(e->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_SHIFT | SDL_KMOD_GUI))) {
            if (e->key.key == SDLK_F2) { copy_path(); break; }
            if (e->key.key == SDLK_F5) { reload_file(); break; }
            if (e->key.key == SDLK_F8) { toggle_theme(); break; }
            if (e->key.key == SDLK_F7) { toggle_serif(); break; }
            if (e->key.key == SDLK_F12) { show_save_png_dialog(); break; }
        }
        if ((e->key.mod & SDL_KMOD_LALT) && !(e->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT)) &&
            (e->key.key == SDLK_LEFT || e->key.key == SDLK_RIGHT) && app.focus == PANE_VIEWER) {
            go_history(e->key.key == SDLK_RIGHT);
            break;
        }
        if (app.np_ok && app.focus == PANE_EDITOR && editor_visible() && e->key.key == SDLK_S &&
            (e->key.mod & SDL_KMOD_CTRL) && !(e->key.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT))) {
            notepad_save_key(); /* Ctrl+S, handed over by the Notepad pane */
            break;
        }
        if (tab_shortcut(&e->key)) break;
        if (app_shortcut(&e->key)) break;
        if ((e->key.mod & SDL_KMOD_CTRL) && !(e->key.mod & SDL_KMOD_RALT) &&
            (e->key.key == SDLK_Q) && app.focus == PANE_VIEWER) {
            request_quit();
            break;
        }
        if (app.focus == PANE_EDITOR && app.nvim_ok) editor_key(&e->key);
        else if (app.focus == PANE_EDITOR && app.np_ok) break; /* the pane has its own keys */
        else viewer_key(&e->key);
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (app.show_help) break;
        if (app.searching) {
            search_text(e->text.text);
            break;
        }
        if (app.focus == PANE_VIEWER || !app.nvim_ok) {
            if (SDL_strcmp(e->text.text, "/") == 0) search_begin(false);
            else if (SDL_strcmp(e->text.text, "?") == 0) search_begin(true);
            break;
        }
        if (app.focus == PANE_EDITOR && app.nvim_ok) editor_text(e->text.text);
        break;
    case SDL_EVENT_MOUSE_WHEEL: {
        if (app.show_help) {
            help_scroll_by(-e->wheel.y * 3.0f * 26.0f * display_scale());
            break;
        }
        float x = e->wheel.mouse_x, y = e->wheel.mouse_y;
        to_pixels(&x, &y);
        if (app.tab_count > 1 && in_rect(&app.tabbar_rect, x, y)) {
            /* Many tabs: the wheel scrolls the row. */
            tabbar_scroll_by(&app.tabbar, -(e->wheel.y - e->wheel.x) * 40.0f * display_scale());
            app.dirty = true;
        } else if (in_rect(&app.outline_rect, x, y)) {
            outline_scroll_by(&app.outline, &app.outline_rect, -e->wheel.y * 3 * 26.0f * display_scale(),
                              display_scale());
            app.dirty = true;
        } else if ((SDL_GetModState() & SDL_KMOD_CTRL) && !(SDL_GetModState() & SDL_KMOD_RALT) &&
                   viewer_visible() && in_rect(&app.viewer_rect, x, y)) {
            /* Ctrl+wheel (and a touchpad pinch): zoom in steps of 10%. */
            app.zoom_wheel += e->wheel.y;
            int steps = (int)app.zoom_wheel;
            if (steps != 0) {
                app.zoom_wheel -= (float)steps;
                set_zoom(app.zoom + 0.1f * (float)steps);
            }
        } else if (editor_visible() && in_rect(&app.editor_rect, x, y)) {
            const char *dir = e->wheel.y > 0 ? "up" : "down";
            int steps = (int)SDL_ceilf(SDL_fabsf(e->wheel.y));
            for (int i = 0; i < steps && i < 10; ++i) editor_mouse("wheel", dir, x, y);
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
        if (app.show_help) {
            if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                app.show_help = false;
                app.dirty = true;
            }
            break;
        }
        float x = e->button.x, y = e->button.y;
        to_pixels(&x, &y);
        bool down = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        const int tool = app.view.scrollbar_drag || app.selecting ? CHROME_TOOL_NONE
                                                                  : chrome_tool_at(x, y);
        if (tool != CHROME_TOOL_NONE) {
            /* mdv's buttons in the title bar: copy path (F2), theme (F8),
             * font (F7), open files (Ctrl+O). */
            if (down && e->button.button == SDL_BUTTON_LEFT) {
                if (tool == CHROME_TOOL_COPY) copy_path();
                else if (tool == CHROME_TOOL_OPEN) show_open_dialog();
                else if (tool == CHROME_TOOL_THEME) toggle_theme();
                else toggle_serif();
            }
            break;
        }
        if (!down && app.tab_drag >= 0) { /* a tab dragged to its new place */
            app.tab_drag = -1;
            break;
        }
        if (app.tab_count > 1 && !app.selecting && !app.view.scrollbar_drag &&
            in_rect(&app.tabbar_rect, x, y)) {
            /* The tab strip: click a tab to show it (and drag it to move
             * it), its x or a middle click closes it, + opens files. */
            int tab = -1;
            const int part = tabbar_hit(&app.tabbar, x, y, &tab);
            if (down && e->button.button == SDL_BUTTON_LEFT) {
                if (part == TABPART_PLUS) {
                    show_open_dialog();
                } else if (part == TABPART_CLOSE) {
                    close_tab(tab);
                } else if (part == TABPART_TAB) {
                    activate_tab(tab, true);
                    app.tab_drag = app.active;
                }
            } else if (down && e->button.button == SDL_BUTTON_MIDDLE && tab >= 0) {
                close_tab(tab);
            }
            break;
        }
        if (e->button.button == SDL_BUTTON_X1 || e->button.button == SDL_BUTTON_X2) {
            /* The mouse's back / forward buttons. */
            if (down) go_history(e->button.button == SDL_BUTTON_X2);
            break;
        }
        if (!app.selecting && !app.view.scrollbar_drag && in_rect(&app.outline_rect, x, y)) {
            if (down && e->button.button == SDL_BUTTON_LEFT) {
                int entry = outline_hit(&app.outline, &app.outline_rect, x, y, display_scale());
                if (entry >= 0) {
                    remember_location();
                    jump_to_block(app.outline.entries[entry].block);
                }
                if (app.focus != PANE_VIEWER) {
                    app.focus = PANE_VIEWER;
                    relayout();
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
        if (e->button.button == SDL_BUTTON_LEFT && !down && app.selecting) {
            /* A click (no drag) on a link opens it; otherwise it just
             * clears the selection. */
            app.selecting = false;
            if (!app.sel_dragged) {
                const char *url;
                size_t len;
                view_select_clear(&app.view);
                app.dirty = true;
                if (in_rect(&app.viewer_rect, x, y) && view_link_at(&app.view, vx, vy, &url, &len)) {
                    /* Ctrl+click: a Markdown file in a new tab. */
                    open_link(url, len, (SDL_GetModState() & SDL_KMOD_CTRL) != 0);
                }
            }
            break;
        }
        if (down && e->button.button == SDL_BUTTON_MIDDLE && viewer_visible() &&
            in_rect(&app.viewer_rect, x, y)) {
            /* Middle click on a link: in a new tab, like a browser. */
            const char *url;
            size_t len;
            if (view_link_at(&app.view, vx, vy, &url, &len)) {
                open_link(url, len, true);
                break;
            }
            /* Elsewhere: scroll by moving the mouse (autoscroll). */
            if (!app.selecting && !app.view.scrollbar_drag && autoscroll_start(x, y)) {
                if (app.focus != PANE_VIEWER) {
                    app.focus = PANE_VIEWER;
                    relayout();
                }
                break;
            }
        }
        const bool left_in_viewer = down && e->button.button == SDL_BUTTON_LEFT && viewer_visible() &&
                                    in_rect(&app.viewer_rect, x, y);
        int copy_item = left_in_viewer ? view_copy_button_at(&app.view, vx, vy) : -1;
        int diagram_item = left_in_viewer && copy_item < 0 ? view_diagram_button_at(&app.view, vx, vy) : -1;
        int toggle_item = left_in_viewer && copy_item < 0 && diagram_item < 0 ? view_toggle_button_at(&app.view, vx, vy) : -1;
        if (left_in_viewer && view_scrollbar_press(&app.view, vx, vy)) {
            app.viewer_scrolled = true;
            app.dirty = true;
        } else if (copy_item >= 0) {
            copy_code_block(copy_item);
        } else if (diagram_item >= 0) {
            open_diagram(diagram_item);
        } else if (toggle_item >= 0) {
            view_toggle_code(&app.view, toggle_item);
            view_hover(&app.view, vx, vy);
            app.dirty = true;
        } else if (down && e->button.button == SDL_BUTTON_LEFT && viewer_visible() &&
            in_rect(&app.viewer_rect, x, y)) {
            if ((SDL_GetModState() & SDL_KMOD_SHIFT) && app.view.has_sel) {
                view_select_extend(&app.view, vx, vy);
                app.sel_dragged = true;
            } else {
                view_select_start(&app.view, vx, vy);
                app.sel_dragged = false;
            }
            app.selecting = true;
            app.press_x = x;
            app.press_y = y;
            app.dirty = true;
        }
        if (down) {
            Pane target = editor_visible() && in_rect(&app.editor_rect, x, y) ? PANE_EDITOR : PANE_VIEWER;
            if (target != app.focus) {
                app.focus = target;
                relayout();
            }
            app.mouse_down_editor = target == PANE_EDITOR;
        }
        if (app.mouse_down_editor && e->button.button <= SDL_BUTTON_RIGHT) {
            const char *btn = e->button.button == SDL_BUTTON_LEFT ? "left"
                            : e->button.button == SDL_BUTTON_RIGHT ? "right" : "middle";
            editor_mouse(btn, down ? "press" : "release", x, y);
        }
        if (!down) app.mouse_down_editor = false;
        break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        float mx = e->motion.x, my = e->motion.y;
        to_pixels(&mx, &my);
        const int tool = app.selecting || app.view.scrollbar_drag ? CHROME_TOOL_NONE
                                                                  : chrome_tool_at(mx, my);
        if (chrome_set_tool_hover(tool)) app.dirty = true;
        if (tool != CHROME_TOOL_NONE) {
            set_hand_cursor(true);
            break;
        }
        if (app.tab_drag >= 0) {
            /* Dragging a tab: it takes the place of the one under the mouse. */
            if (e->motion.state & SDL_BUTTON_LMASK) {
                const int slot = tabbar_slot_at(&app.tabbar, mx);
                if (slot >= 0 && slot != app.tab_drag) {
                    move_tab(app.tab_drag, slot);
                    app.tab_drag = slot;
                }
            } else {
                app.tab_drag = -1;
            }
            break;
        }
        const bool on_tabs = app.tab_count > 1 && !app.selecting && !app.view.scrollbar_drag &&
                             in_rect(&app.tabbar_rect, mx, my);
        int hover_tab = -1;
        const int part = on_tabs ? tabbar_hit(&app.tabbar, mx, my, &hover_tab) : TABPART_NONE;
        if (tabbar_set_hover(&app.tabbar, hover_tab, part)) app.dirty = true;
        if (on_tabs) {
            set_hand_cursor(false);
            break;
        }
        const bool on_outline = !app.selecting && !app.view.scrollbar_drag && in_rect(&app.outline_rect, mx, my);
        const int entry = on_outline ? outline_hit(&app.outline, &app.outline_rect, mx, my, display_scale()) : -1;
        if (outline_set_hover(&app.outline, entry)) app.dirty = true;
        if (on_outline) {
            set_hand_cursor(entry >= 0);
            break;
        }
    }
        if (app.view.scrollbar_drag) {
            float x = e->motion.x, y = e->motion.y;
            to_pixels(&x, &y);
            view_scrollbar_drag(&app.view, y - app.viewer_rect.y);
            app.viewer_scrolled = true;
            app.dirty = true;
            break;
        }
        if (viewer_visible()) {
            float x = e->motion.x, y = e->motion.y;
            to_pixels(&x, &y);
            /* No button while dragging a selection over a block. */
            if (app.selecting && app.sel_dragged) x = -1;
            viewer_hover(x, y);
        }
        if (app.selecting && (e->motion.state & SDL_BUTTON_LMASK)) {
            float x = e->motion.x, y = e->motion.y;
            to_pixels(&x, &y);
            float slop = 4 * display_scale();
            if (!app.sel_dragged &&
                (SDL_fabsf(x - app.press_x) > slop || SDL_fabsf(y - app.press_y) > slop)) {
                app.sel_dragged = true;
            }
            if (app.sel_dragged) {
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
        if (app.mouse_down_editor && (e->motion.state & SDL_BUTTON_LMASK)) {
            float x = e->motion.x, y = e->motion.y;
            to_pixels(&x, &y);
            editor_mouse("left", "drag", x, y);
        }
        break;
    case SDL_EVENT_DROP_BEGIN:
    case SDL_EVENT_DROP_COMPLETE:
        app.drop_count = 0;
        break;
    case SDL_EVENT_DROP_FILE:
        /* Each dropped file in its own tab; the first one is shown. */
        if (e->drop.data) open_in_tab(e->drop.data, app.drop_count++ == 0, NULL);
        break;
    case SDL_EVENT_WINDOW_MOVED:
    case SDL_EVENT_WINDOW_RESIZED:
        remember_window_place();
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        relayout();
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
        set_hover_url(NULL, 0);
        break;
    case SDL_EVENT_SYSTEM_THEME_CHANGED: {
        if (!app.theme_forced) set_dark(SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK);
        chrome_set_dark(app.dark); /* SDL resets the frame to the system theme */
        break;
    }
    default:
        if (e->type == app.wake_event) {
            if (e->user.code == 1 && e->user.data1) { /* file dialog result: new tabs */
                open_in_tab(e->user.data1, e->user.data2 != NULL, NULL);
                SDL_free(e->user.data1);
            } else if (e->user.code == 2 && e->user.data1) { /* save dialog: F12 */
                save_png(e->user.data1);
                SDL_free(e->user.data1);
            } else if (e->user.code == 3) { /* title bar button hovered / pressed */
                app.dirty = true;
            } else if (e->user.code == NOTEPAD_EVENT_CODE) {
                notepad_events();
            } else if (e->user.code == WATCH_EVENT_CODE && e->user.data1) {
                file_changed_on_disk(e->user.data1);
                SDL_free(e->user.data1);
            }
            if (app.toast[0] && SDL_GetTicks() >= app.toast_until) app.dirty = true;
            take_loaded_document();
            pump_nvim();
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

/* Viewer -> editor scroll sync, once per batch of input events. */
static void sync_editor_to_viewer(void)
{
    app.viewer_scrolled = false;
    if (app.np_ok && editor_visible() && viewer_visible()) {
        app.sent_at = SDL_GetTicks();
        notepad_scroll_to_line(view_at_end(&app.view) ? 0 : view_top_line(&app.view));
        return;
    }
    if (!editor_visible() || !viewer_visible() || !app.nvim.attached) return;
    int line = view_at_end(&app.view) ? 0 : view_top_line(&app.view);
    if (line == app.sent_top && (line == 0 ? app.nvim.at_end : line == app.nvim.top_line)) return;
    app.sent_top = line;
    app.sent_at = SDL_GetTicks();
    if (line > 0) app.nvim.top_line = line;
    app.nvim.at_end = line == 0;
    nvim_scroll_to_line(&app.nvim, line);
}

/* -------------------------------------------------------------- main -- */

int main(int argc, char **argv)
{
    cli_harden_process();
    /* mdv [-e | --edit] [file.md ...]; --help and --version end here. */
    TIMING_INIT();
    CliOptions opts;
    int status = cli_parse(argc, argv, &opts);
    if (status >= 0) return status;
    if (opts.path_op) { /* mdv --path-add / --path-remove: for the installer */
        SDL_free(opts.files);
        return userpath_run(opts.path_op > 0, opts.path_dir);
    }
    if (opts.png) { /* mdv --png: pictures only, no window */
        status = export_png(&opts);
        SDL_free(opts.files);
        return status;
    }
    /* Started from a shell: the viewer goes on detached from its console,
     * so the shell does not wait for the window to close. */
    if (cli_detach_from_console(&opts)) {
        SDL_free(opts.files);
        return 0;
    }
    TIMING_MARK("parse command line");
    const char *file = opts.file;
    /* --notepad: Neovim is never started; -e then opens Notepad once the
     * window is up. Elsewhere than Windows the option does nothing. */
    app.force_notepad = opts.notepad && notepad_available();
    const bool edit = opts.edit && !app.force_notepad;
    const bool edit_in_notepad_at_start = opts.edit && app.force_notepad;

    /* What mdv remembers from last time (a tiny file); command-line options
     * win over it. */
    Settings saved;
    settings_load(&saved);
    if (!opts.theme_set) opts.theme = saved.theme;
    if (!opts.serif_set) opts.serif = saved.serif;
    TIMING_MARK("read settings");

    /* 1. Kick off background work before touching the window system. */
    start_serif = opts.serif;
    app.font_thread = SDL_CreateThread(font_thread_main, "mdv-fonts", NULL);
    TIMING_MARK("spawn font thread");
    /* One tab per file. Only the first is read now; the others are read
     * in the background once its page is on screen. */
    for (int i = 0; i < opts.file_count; ++i) {
        if (tab_find(opts.files[i]) < 0) tab_new(opts.files[i]);
    }
    SDL_free(opts.files);
    if (app.tab_count == 0) tab_new(NULL);
    if (app.tab_count == 0) return 1; /* out of memory */
    app.active = 0;
    app.tab_drag = -1;
    app.tabbar.hover = app.tabbar.shown_active = -1;
    start_load_tab(app.tabs[0]);
    TIMING_MARK("spawn loader thread");
    if (edit) begin_nvim(file); /* overlaps with window creation */
    TIMING_MARK("spawn Neovim start thread (-e only)");

    /* 2. Window + renderer. The renderer is --renderer, else MDV_RENDERER,
     *    else SDL's choice (Direct3D 11 on Windows). */
    const char *renderer_name = opts.renderer;
    if (!renderer_name || !*renderer_name) renderer_name = SDL_getenv("MDV_RENDERER");
    if (renderer_name && !*renderer_name) renderer_name = NULL;

    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");
    TIMING_MARK("renderer choice");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, SDL_GetError(), NULL);
        return 1;
    }
    TIMING_MARK("SDL_Init(VIDEO)");
    app.wake_event = SDL_RegisterEvents(1);
    images_init(app.wake_event);
    TIMING_MARK("register events, image loader init");
    app.theme_forced = opts.theme != CLI_THEME_SYSTEM;
    app.dark = app.theme_forced ? opts.theme == CLI_THEME_DARK
                                : SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
    TIMING_MARK("read system theme");
    /* Open as a viewer; Ctrl+Shift+S (or Ctrl+Shift+E) starts Neovim and
     * brings in the editor. */
    app.layout = LAYOUT_VIEWER;
    app.vertical = saved.vertical;
    app.editor_second = saved.editor_second;
    app.focus = PANE_VIEWER;
    app.zoom = saved.zoom;

    /* Where and how big it was last time, if that is still on a screen.
     * On Windows chrome_set_place does it once the frame is mdv's (SDL
     * would size it for the system caption mdv removes). */
    {
        SDL_PropertiesID props = SDL_CreateProperties();
#ifdef _WIN32
        const bool place = false;
#else
        const bool place = saved.has_window && place_on_screen(&saved);
#endif
        SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING, APP_NAME);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, place ? saved.w : 1280);
        SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, place ? saved.h : 820);
        if (place) {
            SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, saved.x);
            SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, saved.y);
        }
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);
        /* Applied by SDL when the window is shown. */
        if (saved.has_window && saved.maximized) {
            SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_MAXIMIZED_BOOLEAN, true);
        }
        app.window = SDL_CreateWindowWithProperties(props);
        SDL_DestroyProperties(props);
        if (place) {
            app.win_x = saved.x, app.win_y = saved.y, app.win_w = saved.w, app.win_h = saved.h;
            app.win_known = true;
        }
    }
    if (!app.window) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, SDL_GetError(), NULL);
        return 1;
    }
    if (!app.win_known) { /* the default place, until it is moved */
        SDL_GetWindowPosition(app.window, &app.win_x, &app.win_y);
        SDL_GetWindowSize(app.window, &app.win_w, &app.win_h);
        app.win_known = app.win_w > 0 && app.win_h > 0;
    }
    TIMING_MARK("create window (hidden)");
    chrome_init(app.window, app.dark, chrome_changed);
    if (saved.has_window) {
        const int place[4] = {saved.x, saved.y, saved.w, saved.h};
        chrome_set_place(place);
    }
    TIMING_MARK("take over the title bar (dark mode, frame change)");
    app.renderer = SDL_CreateRenderer(app.window, renderer_name);
    if (!app.renderer && renderer_name) {
        TIMING_MARK("renderer '%s' failed, using the default", renderer_name);
        app.renderer = SDL_CreateRenderer(app.window, NULL);
    }
    if (!app.renderer) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME, SDL_GetError(), NULL);
        return 1;
    }
    TIMING_MARK("create renderer (%s)", SDL_GetRendererName(app.renderer));

    const Theme *theme = app.dark ? &THEME_DARK : &THEME_LIGHT;
    app.view.theme = *theme;

    /* 3. If the fonts are not ready yet (or Neovim is coming, -e), show the
     *    window with an empty first frame (just the background colours) and
     *    fill it in afterwards. Usually the fonts are long done by now: then
     *    the first frame drawn is the real page and the window is shown
     *    with it, saving one frame. Presenting before showing avoids a
     *    white/black flash either way. */
    const bool fonts_ready = SDL_GetThreadState(app.font_thread) == SDL_THREAD_COMPLETE;
    if (!fonts_ready || edit) {
        if (edit) { /* paint the split right away; nvim fills it in later */
            app.layout = LAYOUT_SPLIT;
            app.nvim_ok = true;
        }
        relayout();
        TIMING_MARK("lay out panes (empty frame)");
        render();
        SDL_ShowWindow(app.window);
        window_shown = true;
        TIMING_MARK("show window (empty frame)");
        app.nvim_ok = false;
        app.layout = LAYOUT_VIEWER;
    } else {
        TIMING_MARK("fonts ready: skip the empty frame");
    }

    /* 4. Text needs the fonts; by now they are usually ready. */
    int font_status = -1;
    SDL_WaitThread(app.font_thread, &font_status);
    TIMING_MARK("wait for font thread");
    app.font_thread = NULL;
    app.fonts_ok = font_status == 0;
    if (!app.fonts_ok) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, APP_NAME,
                                 "Could not load the embedded fonts.", app.window);
    } else {
        app.engine = mdv_text_engine_create(app.renderer);
        TIMING_MARK("create text engine (%s)", mdv_text_subpixel(app.engine) ? "subpixel" : "grayscale");
    }
    view_init(&app.view, app.engine, theme);
    app.view.serif = opts.serif;
    app.view.body_px = (float)saved.text_size;
    TIMING_MARK("init view");

    if (edit) set_layout(LAYOUT_VIEWER); /* toggles to the split, focus on the editor */
    else relayout();
    TIMING_MARK("lay out panes");
    take_loaded_document(); /* in case the loader already finished */
    render();
    if (!window_shown) {
        SDL_ShowWindow(app.window);
        window_shown = true;
        TIMING_MARK("show window");
#if MDV_TIMING
        if (app.fonts_ok && SDL_GetAtomicInt(&app.loads_pending) == 0 &&
            SDL_GetAtomicPointer(&app.loaded_doc) == NULL) {
            report_first_render(); /* that frame was the full page */
        }
#endif
    }
    /* -e --notepad: the Notepad pane comes in once the window is shown. */
    if (edit_in_notepad_at_start) set_layout(LAYOUT_VIEWER);

    /* 5. Event loop: sleep until something happens. */
    bool running = true;
    while (running) {
        SDL_Event e;
        if (app.autoscroll) {
            /* Middle-click scrolling: a step per frame (vsync paces it). */
            autoscroll_step();
            if (app.viewer_scrolled) sync_editor_to_viewer();
            if (app.dirty) render();
        }
        if (app.fonts_ok && view_layout_pending(&app.view)) {
            /* Lay out the rest of a long document while idle, in small
             * slices so input stays responsive. */
            if (!SDL_PollEvent(&e)) {
#if MDV_TIMING
                if (!view_layout_more(&app.view, 4)) {
                    static bool first_layout_done = true;
                    if (first_layout_done) {
                        TIMING_EVENT("background layout finished (%d blocks)", app.view.item_count);
                    }
                    first_layout_done = false;
                }
#else
                view_layout_more(&app.view, 4);
#endif
                continue;
            }
        } else if (app.autoscroll) {
            if (!SDL_WaitEventTimeout(&e, 4)) continue;
        } else if (!SDL_WaitEvent(&e)) {
            break;
        }
        do {
            running = handle_event(&e);
        } while (running && SDL_PollEvent(&e));
        if (running && app.viewer_scrolled) sync_editor_to_viewer();
        if (running) sync_notepad();
        if (running && app.sweep_images) sweep_images();
        if (running && app.dirty) render();
        if (running && !app.preloaded && window_shown && app.view.doc) preload_tabs();
    }

    save_settings(&saved, &opts);
    if (app.nvim_ok) editor_destroy(&app.editor);
    notepad_destroy();
    nvim_stop(&app.nvim);
    watch_stop();
    outline_free(&app.outline);
    view_destroy(&app.view);
    for (int i = 0; i < app.tab_count; ++i) tab_free(app.tabs[i]);
    SDL_free(app.tabs);
    SDL_free(app.nvim_expect);
    tabbar_free(&app.tabbar);
    for (Document *d = SDL_SetAtomicPointer(&app.loaded_doc, NULL); d;) {
        Document *next = d->next_loaded;
        document_free(d);
        d = next;
    }
    SDL_free(app.preview_pending_name);
    SDL_free(app.preview_pending_text);
    images_shutdown();
    if (app.engine) mdv_text_engine_destroy(app.engine);
    if (app.fonts_ok) fonts_shutdown();
    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
    return 0;
}
