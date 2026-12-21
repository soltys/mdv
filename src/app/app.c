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
 *
 * This file: startup, the event loop, pane layout, drawing a frame and the
 * settings saved at exit. See app.h for the other app modules.
 */
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <SDL3_image/SDL_image.h>

#include "app.h"
#include "version.h"
#include "platform.h"
#include "chrome.h"
#include "cli.h"
#include "editpane.h"
#include "export.h"
#include "fonts.h"
#include "images.h"
#include "input.h"
#include "loader.h"
#include "navigate.h"
#include "notepad.h"
#include "paths.h"
#include "settings.h"
#include "text.h"
#include "theme.h"
#include "timing.h"
#include "userpath.h"
#include "watch.h"

App app;

/* From the window procedure: a title bar button changed its look. */
void app_chrome_changed(void)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = app.wake_event;
    ev.user.code = 3;
    SDL_PushEvent(&ev);
}

void app_wake(void)
{
    if (app.wake_event) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = app.wake_event;
        SDL_PushEvent(&ev);
    }
}

/* ------------------------------------------------------------ layout -- */

float app_scale(void)
{
    float s = SDL_GetWindowDisplayScale(app.window);
    return s > 0 ? s : 1.0f;
}

bool app_editor_visible(void)
{
    return (app.nvim_ok || app.np_ok) && app.layout != LAYOUT_VIEWER;
}

bool app_viewer_visible(void)
{
    return !(app.nvim_ok || app.np_ok) || app.layout != LAYOUT_EDITOR;
}

void app_relayout(void)
{
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(app.renderer, &w, &h);
    float scale = app_scale();
    /* The panes go under mdv's own title bar (none on other platforms) and
     * the tab strip, which is there while more than one file is open. */
    const float bar_h = app.tabs.count > 1 ? tabbar_height(scale) : 0;
    app.tabbar_rect = (SDL_FRect){0, chrome_height(), (float)w, bar_h};
    const float top = chrome_height() + bar_h;
    const float ph = SDL_max(0.0f, (float)h - top);
    SDL_FRect full = {0, top, (float)w, ph};
    SDL_FRect none = {0, 0, 0, 0};

    if (app_editor_visible() && app_viewer_visible()) {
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
    } else if (app_editor_visible()) {
        app.editor_rect = full;
        app.viewer_rect = none;
    } else {
        app.editor_rect = none;
        app.viewer_rect = full;
    }
    /* The outline panel takes the left part of the preview's area. */
    app.outline_rect = none;
    if (app_viewer_visible() && app.outline.visible) {
        float gap = SDL_max(1.0f, SDL_floorf(scale));
        float ow = outline_width(&app.outline, app.viewer_rect.w, scale);
        if (ow > 0 && app.viewer_rect.w - ow - gap > 0) {
            app.outline_rect = (SDL_FRect){app.viewer_rect.x, app.viewer_rect.y, ow, app.viewer_rect.h};
            app.viewer_rect.x += ow + gap;
            app.viewer_rect.w -= ow + gap;
        }
    }
    if (!app_editor_visible()) app.focus = PANE_VIEWER;
    else if (!app_viewer_visible()) app.focus = PANE_EDITOR;
    if (app.np_ok) {
        notepad_set_font_px((int)SDL_roundf(14.0f * scale));
        editpane_sync_notepad();
    }

    if (app.fonts_ok) {
        view_layout(&app.view, app.viewer_rect.w, app.viewer_rect.h, scale * app.zoom);
        /* A new size re-wraps both panes differently: line the preview up
         * with the editor again rather than keeping its old pixel offset. */
        if (app_editor_visible() && app_viewer_visible() && app.nvim.attached && app.nvim.top_line > 0) {
            editpane_follow();
        }
        if (app.nvim_ok) {
            editor_set_scale(&app.editor, scale);
            int cols, rows;
            editor_grid_size(&app.editor, app.editor_rect.w, app.editor_rect.h, &cols, &rows);
            if (app_editor_visible()) {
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

/* The full path of the open file, in the title bar and the taskbar. */
void app_update_title(void)
{
    const char *p = app_current_path();
    char *path = p ? path_absolute(p) : NULL;
    SDL_strlcpy(app.title, path ? path : "", sizeof app.title);
    app.dirty = true;
    char *title = NULL;
    if (path) SDL_asprintf(&title, "%s - " APP_NAME, path);
    SDL_SetWindowTitle(app.window, title ? title : APP_NAME);
    SDL_free(title);
    SDL_free(path);
}

/* The open file's path as mdv knows it (may be relative), or NULL. */
const char *app_current_path(void)
{
    const char *p = app.tabs.count ? tab_current()->path : NULL;
    return p && p[0] ? p : NULL;
}

/* The scroll position without zoom and display scale, so it means the same
 * place after either changes. */
float app_unscaled_scroll(void)
{
    return app.view.scale > 0 ? app.view.scroll / app.view.scale : 0;
}



#if MDV_TIMING
static int timing_frame;

static void report_first_render(void)
{
    /* Also say so in the window: the viewer runs detached from any
     * console, so unless stderr is redirected or a debugger is attached
     * the report is only in the log file. */
    double total = timing_first_full_render();
    if (total >= 0) {
        char msg[sizeof app.toast.text];
        SDL_snprintf(msg, sizeof msg, "First full render: %.1f ms. Log: %s", total,
                     timing_log_path());
        toast_show_ms(msg, 8000);
        app_wake(); /* draw the toast now, not on the next event */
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
                app.dark, app.tabs.count < 2, active,
                (float)w, h, app_scale());
}

/* The tab strip, while more than one file is open. */
static void draw_tabs(SDL_Renderer *r)
{
    if (app.tabs.count < 2 || app.tabbar_rect.h <= 0) return;
    const char *stack_names[32];
    const char **names = app.tabs.count <= 32 ? stack_names : SDL_malloc(sizeof(char *) * (size_t)app.tabs.count);
    if (!names) return;
    for (int i = 0; i < app.tabs.count; ++i) {
        const char *p = app.tabs.v[i]->path;
        names[i] = p && p[0] ? path_base_name(p) : "New tab";
    }
    const bool active = (SDL_GetWindowFlags(app.window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    tabbar_draw(&app.tabbar, r, app.fonts_ok ? app.engine : NULL, &app.tabbar_rect, &app.view.theme,
                names, app.tabs.count, app.tabs.active, active, app_scale());
    if (names != stack_names) SDL_free(names);
}

static void render(void)
{
#if MDV_TIMING
    /* The page is complete once the fonts are in and no document is still
     * being read or waiting to be picked up. */
    const bool settled = app.fonts_ok && loader_idle();
    ++timing_frame;
#endif
    SDL_Renderer *r = app.renderer;
    const Theme *th = &app.view.theme;
    SDL_SetRenderViewport(r, NULL);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_RenderClear(r); /* the divider shows through the gap */
    TIMING_MARK("frame %d: clear", timing_frame);

    if (app.np_ok && app_editor_visible()) { /* under the Notepad pane */
        SDL_SetRenderDrawColor(r, th->bg.r, th->bg.g, th->bg.b, 0xFF);
        SDL_RenderFillRect(r, &app.editor_rect);
    } else if (app.fonts_ok && app_editor_visible() && app.nvim.cells) {
        editor_draw(&app.editor, r, &app.editor_rect, app.focus == PANE_EDITOR);
    } else if (app_editor_visible()) {
        SDL_SetRenderDrawColor(r, 0x1E, 0x1E, 0x2E, 0xFF); /* Mocha base until nvim draws */
        SDL_RenderFillRect(r, &app.editor_rect);
    }

    if (app_viewer_visible()) {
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
                if (SDL_GetMouseFocus() == app.window && !app.mouse.selecting) input_hover_at_mouse();
                /* The check mark on a copied block goes with the toast. */
                if (!toast_visible()) view_set_copied(&app.view, -1);
                view_draw(&app.view, r);
                TIMING_MARK("frame %d: draw page", timing_frame);
            } else if (!app_editor_visible() && SDL_GetAtomicInt(&app.loader.pending) == 0) {
                view_draw_message(&app.view, r, "Drop a Markdown file here",
                                  app.nvim_ok || !app.nvim.error ? "or press Ctrl+O to open one"
                                                                 : app.nvim.error);
            }
        }
        SDL_SetRenderViewport(r, NULL);
        if (app.fonts_ok && app.outline_rect.w > 0) {
            app.outline.current = app.view.doc ? outline_entry_at_line(&app.outline, view_top_line(&app.view)) : -1;
            outline_draw(&app.outline, r, app.engine, &app.outline_rect, th, app_scale());
            TIMING_MARK("frame %d: draw outline", timing_frame);
        }
    }
    draw_chrome(r);
    TIMING_MARK("frame %d: draw title bar", timing_frame);
    draw_tabs(r);
    search_draw_bar(r);
    link_status_draw(r);
    input_draw_autoscroll(r);
    help_draw(r);
    toast_draw(r);
    tooltip_draw(r);
    TIMING_MARK("frame %d: draw tabs, toast, tooltip", timing_frame);
#if MDV_TIMING
    if (app.engine) {
        char stats[160];
        mdv_text_timing_take(stats, sizeof stats);
        TIMING_MARK("frame %d text: %s", timing_frame, stats);
    }
#endif
    SDL_RenderPresent(r);
    TIMING_MARK("frame %d: present%s", timing_frame, app.vsync ? " (waits for vsync)" : "");
    app.dirty = false;
    if (!app.vsync && app.window_shown && app.fonts_ok && loader_idle()) {
        app.vsync = true; /* paces scrolling and autoscroll from now on */
        SDL_SetRenderVSync(r, 1);
    }
#if MDV_TIMING
    if (settled && app.window_shown) report_first_render();
#endif
}

void app_request_quit(void)
{
    /* Unsaved changes in the editor: it asks (Neovim, or a message box for
     * the Notepad pane) and app.quitting follows the answer. */
    if (!editpane_quit_needs_confirmation()) app.quitting = true;
}

void app_set_layout(Layout layout)
{
    bool ok = app.edit.force_notepad ? editpane_ensure_notepad() : editpane_ensure_nvim() || editpane_ensure_notepad();
    if (!ok) return;
    app.layout = app.layout == layout ? LAYOUT_SPLIT : layout;
    if (app.layout == LAYOUT_SPLIT) app.focus = PANE_EDITOR;
    app_relayout();
}

bool app_in_rect(const SDL_FRect *r, float x, float y)
{
    return r->w > 0 && x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h;
}

void app_to_pixels(float *x, float *y)
{
    /* Mouse coordinates are in window points; layout is in pixels. */
    float s = SDL_GetWindowPixelDensity(app.window);
    *x *= s;
    *y *= s;
}

/* Light / dark: the system theme, --light / --dark, or F8. */
void app_set_dark(bool dark)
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

/* Auto-reload: the watched file changed. Neovim re-reads it unless its
 * buffer has unsaved edits (the preview follows the buffer); without the
 * editor the preview reads it again, keeping the scroll position. */
void app_file_changed_on_disk(const char *path)
{
    const char *p = app_current_path();
    if (!p || SDL_strcmp(p, path) != 0) return; /* an older watch */
    if (app.np_ok && notepad_file() && path_same(notepad_file(), p)) {
        /* Unless it has unsaved text: then the preview stays with it. */
        if (notepad_check_disk()) editpane_notepad_preview();
        return;
    }
    if (app.nvim_ok && app.nvim.attached) nvim_checktime(&app.nvim);
    else loader_load_tab(tab_current());
}

void app_save_png(const char *chosen)
{
    char *path = NULL;
    const char *dot = SDL_strrchr(path_base_name(chosen), '.');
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
        SDL_snprintf(msg, sizeof msg, "Saved %s (%d x %d)", path_base_name(path), img->w, img->h);
    } else {
        SDL_snprintf(msg, sizeof msg, "Could not save the image: %s", error ? error : SDL_GetError());
    }
    toast_show_ms(msg, 2500);
    SDL_DestroySurface(img);
    SDL_free(path);
    app.dirty = true;
}

/* ---------------------------------------------------------- settings -- */

/* The window's normal (not maximized / minimized) place, kept up to date
 * so it can be saved when mdv closes, whatever state it is in then. */
void app_remember_window_place(void)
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
static void app_save_settings(const Settings *loaded, const CliOptions *opts)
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

/* -------------------------------------------------------------- main -- */

int app_main(int argc, char **argv)
{
    platform_harden_process();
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
    if (platform_detach_from_console(opts.files + opts.piped_first, opts.piped_count)) {
        SDL_free(opts.files);
        return 0;
    }
    TIMING_MARK("parse command line");
    const char *file = opts.file;
    /* --notepad: Neovim is never started; -e then opens Notepad once the
     * window is up. Elsewhere than Windows the option does nothing. */
    app.edit.force_notepad = opts.notepad && notepad_available();
    const bool edit = opts.edit && !app.edit.force_notepad;
    const bool edit_in_notepad_at_start = opts.edit && app.edit.force_notepad;

    /* What mdv remembers from last time (a tiny file); command-line options
     * win over it. */
    Settings saved;
    settings_load(&saved);
    if (!opts.theme_set) opts.theme = saved.theme;
    if (!opts.serif_set) opts.serif = saved.serif;
    TIMING_MARK("read settings");

    /* 1. Kick off background work before touching the window system. */
    loader_start_fonts(opts.serif);
    TIMING_MARK("spawn font thread");
    /* One tab per file. Only the first is read now; the others are read
     * in the background once its page is on screen. */
    for (int i = 0; i < opts.file_count; ++i) {
        if (tab_find(opts.files[i]) < 0) tab_new(opts.files[i]);
    }
    SDL_free(opts.files);
    if (app.tabs.count == 0) tab_new(NULL);
    if (app.tabs.count == 0) return 1; /* out of memory */
    app.tabs.active = 0;
    app.mouse.tab_drag = -1;
    app.tabbar.hover = app.tabbar.shown_active = -1;
    loader_load_tab(app.tabs.v[0]);
    TIMING_MARK("spawn loader thread");
    if (edit) editpane_begin_nvim(file); /* overlaps with window creation */
    TIMING_MARK("spawn Neovim start thread (-e only)");

    /* 2. Window + renderer. The renderer is --renderer, else software when
     *    settings.ini says renderer=software, else SDL's choice (Direct3D 11
     *    on Windows). */
    const char *renderer_name = opts.renderer;
    if (!renderer_name || !*renderer_name) renderer_name = saved.software ? SDL_SOFTWARE_RENDERER : NULL;

    /* No vsync until the first full page is up: a frame before it (window
     * shown while the page is still loading) must not wait a refresh for
     * nothing. render() turns it on after that. */
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0");
    TIMING_MARK("renderer choice");
    /* The identifier is the app id on Linux (Wayland app_id, X11 WM_CLASS):
     * desktops match it to mdv.desktop for the icon and the dock. */
    SDL_SetAppMetadata(APP_NAME, mdv_version_full(), "mdv");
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
    chrome_init(app.window, app.dark, app_chrome_changed);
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
    const bool fonts_ready = loader_fonts_ready();
    if (!fonts_ready || edit) {
        if (edit) { /* paint the split right away; nvim fills it in later */
            app.layout = LAYOUT_SPLIT;
            app.nvim_ok = true;
        }
        app_relayout();
        TIMING_MARK("lay out panes (empty frame)");
        render();
        SDL_ShowWindow(app.window);
        app.window_shown = true;
        TIMING_MARK("show window (empty frame)");
        app.nvim_ok = false;
        app.layout = LAYOUT_VIEWER;
    } else {
        TIMING_MARK("fonts ready: skip the empty frame");
    }

    /* 4. Text needs the fonts; by now they are usually ready. */
    app.fonts_ok = loader_wait_fonts();
    TIMING_MARK("wait for font thread");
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

    if (edit) app_set_layout(LAYOUT_VIEWER); /* toggles to the split, focus on the editor */
    else app_relayout();
    TIMING_MARK("lay out panes");
    loader_take_documents(); /* in case the loader already finished */
    render();
    if (!app.window_shown) {
        SDL_ShowWindow(app.window);
        app.window_shown = true;
        TIMING_MARK("show window");
#if MDV_TIMING
        if (app.fonts_ok && loader_idle()) {
            report_first_render(); /* that frame was the full page */
        }
#endif
    }
    /* -e --notepad: the Notepad pane comes in once the window is shown. */
    if (edit_in_notepad_at_start) app_set_layout(LAYOUT_VIEWER);

    /* 5. Event loop: sleep until something happens. */
    bool running = true;
    while (running) {
        SDL_Event e;
        if (app.autoscroll.active) {
            /* Middle-click scrolling: a step per frame (vsync paces it). */
            input_step_autoscroll();
            if (app.viewer_scrolled) editpane_sync_to_viewer();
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
        } else if (app.autoscroll.active) {
            if (!SDL_WaitEventTimeout(&e, 4)) continue;
        } else if (!(app.wait_event ? app.wait_event(&e) : SDL_WaitEvent(&e))) {
            break;
        }
        do {
            running = input_event(&e);
        } while (running && SDL_PollEvent(&e));
        if (running && app.viewer_scrolled) editpane_sync_to_viewer();
        if (running) editpane_sync_notepad();
        if (running) loader_apply_colours();
        if (running && app.sweep_images) loader_sweep_images();
        if (running && app.dirty) render();
        if (running && !app.tabs.preloaded && app.window_shown && app.view.doc) loader_preload_tabs();
    }

    app_save_settings(&saved, &opts);
    if (app.nvim_ok) editor_destroy(&app.editor);
    notepad_destroy();
    nvim_stop(&app.nvim);
    watch_stop();
    outline_free(&app.outline);
    view_destroy(&app.view);
    for (int i = 0; i < app.tabs.count; ++i) tab_free(app.tabs.v[i]);
    SDL_free(app.tabs.v);
    SDL_free(app.edit.expect);
    tabbar_free(&app.tabbar);
    loader_shutdown();
    images_shutdown();
    if (app.engine) mdv_text_engine_destroy(app.engine);
    if (app.fonts_ok) fonts_shutdown();
    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
    return 0;
}
