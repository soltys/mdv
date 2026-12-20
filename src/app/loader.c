/* Worker threads that read and parse documents, and handing the results
 * to the tabs on the main thread (see loader.h). */
#include "loader.h"
#include "app.h"
#include "editpane.h"
#include "fonts.h"
#include "highlight.h"
#include "images.h"
#include "navigate.h"
#include "notepad.h"
#include "paths.h"
#include "timing.h"
#include "watch.h"

static int SDLCALL font_thread_main(void *unused)
{
    (void)unused;
    TIMING_THREAD("fonts");
    return fonts_init(16.0f, app.loader.start_serif) ? 0 : -1;
}

static void publish_document(Document *doc)
{
    /* Push onto the hand-over list; the main thread takes them all. */
    Document *head;
    do {
        head = SDL_GetAtomicPointer(&app.loader.loaded);
        doc->next_loaded = head;
    } while (!SDL_CompareAndSwapAtomicPointer(&app.loader.loaded, head, doc));
    SDL_AddAtomicInt(&app.loader.pending, -1);
    app_wake();
}

/* A file to read for a tab. */
typedef struct LoadJob {
    char *path;
    Uint32 tag;
    bool plain;             /* hand the page over before colouring its code */
    struct LoadJob *next;   /* preload: the next file */
} LoadJob;

static Document *load_tagged(const LoadJob *job)
{
    SDL_PathInfo info;
    Sint64 mtime = SDL_GetPathInfo(job->path, &info) ? info.modify_time : 0;
    Document *doc = job->plain ? document_load_plain(job->path) : document_load(job->path);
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
    /* A new page goes on screen first; its code gets its colours right
     * after (on a fast GPU start they are usually ready before the first
     * frame anyway). The batch is kept alive by its own reference: the
     * main thread may free the document meanwhile. */
    HighlightBatch *hl = highlight_batch_retain(doc->hl);
    if (hl) SDL_AddAtomicInt(&app.loader.colouring, 1);
    publish_document(doc);
    if (hl) {
        highlight_batch_run(hl);
        highlight_batch_release(hl);
        SDL_AddAtomicInt(&app.loader.colouring, -1);
        app_wake();
    }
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
    SDL_AddAtomicInt(&app.loader.pending, 1);
    SDL_Thread *t = SDL_CreateThread(fn, name, arg);
    if (t) SDL_DetachThread(t);
    else fn(arg); /* fall back to doing it inline */
}

static void load_file(const char *path, Uint32 tag, bool plain)
{
    LoadJob *job = SDL_calloc(1, sizeof(LoadJob));
    if (!job) return;
    job->path = SDL_strdup(path);
    job->tag = tag;
    job->plain = plain;
    spawn_detached(loader_thread_main, "mdv-loader", job);
}

/* Starts parsing editor text, or queues it if a parse is running. */
void loader_parse_preview(char *name, char *text, size_t len)
{
    if (app.loader.parsing) {
        SDL_free(app.loader.queued_name);
        SDL_free(app.loader.queued_text);
        app.loader.queued_name = name;
        app.loader.queued_text = text;
        app.loader.queued_len = len;
        return;
    }
    ParseJob *job = SDL_malloc(sizeof(ParseJob));
    job->name = name;
    job->text = text;
    job->len = len;
    app.loader.parsing = true;
    spawn_detached(parse_thread_main, "mdv-parse", job);
}

void loader_load_tab(Tab *t)
{
    if (!t->path) return;
    t->requested = true;
    /* Plain first only for a page that is not on screen yet: a reload of
     * the page on screen (auto-reload) would flash its code uncoloured. */
    const bool shown = t == tab_current() && app.view.doc && app.view.doc->path &&
                       path_same(app.view.doc->path, t->path);
    load_file(t->path, t->id, !shown && !t->doc);
}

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

void loader_sweep_images(void)
{
    app.sweep_images = false;
    images_mark_begin();
    mark_images(app.view.doc);
    for (int i = 0; i < app.tabs.count; ++i) mark_images(app.tabs.v[i]->doc);
    images_sweep();
}

void loader_show_document(Document *doc)
{
    Tab *t = tab_current();
    bool same_file = app.view.doc && doc->path && app.view.doc->path &&
                     SDL_strcmp(doc->path, app.view.doc->path) == 0;
    /* A preview of the editor's buffer follows the editor, whatever the
     * path spelling (relative on the command line, absolute from nvim). */
    bool follow = app_editor_visible() && app.nvim.attached && app.nvim.top_line > 0;
    if (document_take_colours(doc)) TIMING_MARK("code colours were ready");
    view_set_document(&app.view, doc, same_file || follow);
    app.sweep_images = true;
    if (follow) editpane_follow();
    TIMING_MARK("lay out first screen (%d of %d blocks)", app.view.laid, doc->block_count);
    outline_sync(&app.outline, doc);
    if (!same_file) nav_apply_pending_position();
    TIMING_MARK("outline, saved position");
    /* Neovim may have gone to another file (:e, gf): the tab follows. */
    if (doc->path && doc->path[0] && (!t->path || !path_same(t->path, doc->path))) {
        char *p = SDL_strdup(doc->path);
        SDL_free(t->path);
        t->path = p;
    }
    app_update_title();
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
        for (int k = 0; k < app.tabs.count; ++k) if (app.tabs.v[k]->id == doc->tag) i = k;
        Tab *t = i >= 0 ? app.tabs.v[i] : NULL;
        /* Gone, or the tab has moved on to another file since. */
        if (!t || !t->path || !doc->path || !path_same(t->path, doc->path)) {
            document_free(doc);
            return;
        }
        if (i != app.tabs.active) { /* parked until the tab is shown */
            document_free(t->doc);
            t->doc = doc;
            app.sweep_images = true;
            return;
        }
        /* With Neovim, the tab on screen shows its buffer instead. */
        if (((app.nvim_ok && app.nvim.attached) ||
             (app.np_ok && notepad_file() && doc->path && path_same(notepad_file(), doc->path))) &&
            app.view.doc) {
            document_free(doc);
            return;
        }
        loader_show_document(doc);
        return;
    }

    /* Neovim's buffer, parsed. */
    app.loader.parsing = false;
    /* (Only for a moment: if Neovim could not open the file, its buffer
     * is what there is to show.) */
    if (app.edit.expect && SDL_GetTicks() - app.edit.expect_at > 3000) {
        SDL_free(app.edit.expect);
        app.edit.expect = NULL;
    }
    if (app.edit.expect) {
        if (!doc->path || !path_same(app.edit.expect, doc->path)) {
            document_free(doc); /* from before the switch */
            return;
        }
        SDL_free(app.edit.expect);
        app.edit.expect = NULL;
    }
    /* Neovim went to a file another tab has open (:bnext, gf): show that tab. */
    int i = doc->path && doc->path[0] ? tab_find(doc->path) : -1;
    if (i >= 0 && i != app.tabs.active) tab_activate(i, false);
    loader_show_document(doc);
}

void loader_take_documents(void)
{
    if (!app.fonts_ok) return;
    Document *list = SDL_SetAtomicPointer(&app.loader.loaded, NULL);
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
    if (parsed && app.loader.queued_text) {
        char *name = app.loader.queued_name, *text = app.loader.queued_text;
        app.loader.queued_name = app.loader.queued_text = NULL;
        loader_parse_preview(name, text, app.loader.queued_len);
    }
}

/* After the first page is up: read the other command-line files in the
 * background, one after the other, so their tabs open instantly. */
void loader_preload_tabs(void)
{
    app.tabs.preloaded = true;
    LoadJob *first = NULL, **link = &first;
    int n = 0;
    for (int i = 0; i < app.tabs.count; ++i) {
        Tab *t = app.tabs.v[i];
        if (i == app.tabs.active || !t->path || t->requested || t->doc) continue;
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
    SDL_AddAtomicInt(&app.loader.pending, n);
    SDL_Thread *th = SDL_CreateThread(preload_thread_main, "mdv-preload", first);
    if (th) {
        SDL_DetachThread(th);
    } else {
        SDL_AddAtomicInt(&app.loader.pending, -n);
        for (LoadJob *j = first; j;) {
            LoadJob *next = j->next;
            SDL_free(j->path);
            SDL_free(j);
            j = next;
        }
        for (int i = 0; i < app.tabs.count; ++i) if (i != app.tabs.active && !app.tabs.v[i]->doc) app.tabs.v[i]->requested = false;
    }
}

void loader_start_fonts(bool serif)
{
    app.loader.start_serif = serif;
    app.loader.font_thread = SDL_CreateThread(font_thread_main, "mdv-fonts", NULL);
}

bool loader_fonts_ready(void)
{
    return !app.loader.font_thread || SDL_GetThreadState(app.loader.font_thread) == SDL_THREAD_COMPLETE;
}

bool loader_wait_fonts(void)
{
    int status = -1;
    SDL_WaitThread(app.loader.font_thread, &status);
    app.loader.font_thread = NULL;
    return status == 0;
}

void loader_apply_colours(void)
{
    /* A tab in the background gets its colours when it is shown. */
    if (!app.fonts_ok || !document_take_colours(app.view.doc)) return;
    view_relayout(&app.view);
    TIMING_EVENT("code colours applied");
    app.dirty = true;
}

bool loader_colours_pending(void)
{
    return SDL_GetAtomicInt(&app.loader.colouring) > 0 || (app.view.doc && app.view.doc->hl);
}

bool loader_idle(void)
{
    return SDL_GetAtomicInt(&app.loader.pending) == 0 && SDL_GetAtomicPointer(&app.loader.loaded) == NULL;
}

void loader_shutdown(void)
{
    for (Document *d = SDL_SetAtomicPointer(&app.loader.loaded, NULL); d;) {
        Document *next = d->next_loaded;
        document_free(d);
        d = next;
    }
    SDL_free(app.loader.queued_name);
    SDL_free(app.loader.queued_text);
    app.loader.queued_name = app.loader.queued_text = NULL;
}
