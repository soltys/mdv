/* mdv --png: renders Markdown files to PNG images without a window.
 *
 * The same drawing as F12 (view_render_surface: the whole document, no
 * scroll bar or buttons, grayscale anti-aliasing), but on SDL's software
 * renderer drawing into memory, so no window, GPU or video driver is
 * needed. Code highlighting and Mermaid diagrams are done while the file
 * is loaded and laid out; images (local and http/https) load on worker
 * threads, so they are waited for before each picture is saved. */
#include "export.h"
#include "fonts.h"
#include "images.h"
#include "text.h"
#include "theme.h"
#include "view.h"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

/* Longest wait for a document's images. Downloads time out on their own
 * well before this (WinHTTP: 10 s connect, 30 s receive). */
#define IMAGE_WAIT_MS 90000

typedef struct Out {
    char *text;
    size_t len;
} Out;

static void out_add(Out *o, const char *fmt, ...)
{
    char *line = NULL;
    va_list ap;
    va_start(ap, fmt);
    int n = SDL_vasprintf(&line, fmt, ap);
    va_end(ap);
    if (n <= 0 || !line) return;
    char *grown = SDL_realloc(o->text, o->len + (size_t)n + 1);
    if (grown) {
        SDL_memcpy(grown + o->len, line, (size_t)n + 1);
        o->text = grown;
        o->len += (size_t)n;
    }
    SDL_free(line);
}

static const char *base_name(const char *path)
{
    const char *b = path;
    for (const char *p = path; *p; ++p) if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

static bool is_dir(const char *path)
{
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}

static bool ends_with_sep(const char *path)
{
    size_t n = SDL_strlen(path);
    return n && (path[n - 1] == '/' || path[n - 1] == '\\');
}

/* notes.md -> notes.png (beside it, or in dir); "out" -> out.png. */
static char *png_path(const char *input, const char *output, bool output_is_dir)
{
    char *path = NULL;
    if (output && !output_is_dir) {
        const char *dot = SDL_strrchr(base_name(output), '.');
        if (dot && SDL_strcasecmp(dot, ".png") == 0) return SDL_strdup(output);
        SDL_asprintf(&path, "%s.png", output);
        return path;
    }
    const char *name = base_name(input);
    const char *dot = SDL_strrchr(name, '.');
    size_t stem = dot && dot > name ? (size_t)(dot - name) : SDL_strlen(name);
    if (output_is_dir) {
        SDL_asprintf(&path, "%s%s%.*s.png", output, ends_with_sep(output) ? "" : "/", (int)stem, name);
    } else {
        SDL_asprintf(&path, "%.*s.png", (int)((size_t)(name - input) + stem), input);
    }
    return path;
}

/* Loads every image the laid-out document uses, then lays it out again
 * with their real sizes. False if some were still loading at the limit. */
static bool wait_for_images(View *v, SDL_Renderer *r)
{
    view_layout_all(v); /* asks for every image */
    const Uint64 start = SDL_GetTicks();
    for (;;) {
        bool loading = images_loading();
        if (images_pump(r)) {
            view_relayout(v);
            view_layout_all(v); /* a new size may reveal nothing new, but be sure */
            continue;
        }
        if (!loading) return true;
        if (SDL_GetTicks() - start > IMAGE_WAIT_MS) return false;
        SDL_Delay(5);
    }
}

static bool export_one(View *v, SDL_Renderer *r, const char *input, const char *output, float width,
                       float scale, Out *out, Out *err)
{
    Document *doc = document_load(input); /* parses and highlights code */
    if (!doc) {
        out_add(err, "mdv: %s: out of memory\n", input);
        return false;
    }
    if (doc->error) {
        out_add(err, "mdv: %s: %s\n", input, doc->error);
        document_free(doc);
        return false;
    }
    view_layout(v, width, 1000.0f * scale, scale); /* before the document: margins use the scale */
    view_set_document(v, doc, false); /* the view owns doc now */
    if (!wait_for_images(v, r))
        out_add(err, "mdv: %s: some images were still loading after %d s; saved without them\n",
                input, IMAGE_WAIT_MS / 1000);

    const char *error = NULL;
    SDL_Surface *img = view_render_surface(v, r, &error);
    if (!img) {
        out_add(err, "mdv: %s: %s\n", input, error ? error : SDL_GetError());
        return false;
    }
    bool ok = IMG_SavePNG(img, output);
    if (ok) out_add(out, "%s -> %s (%d x %d)\n", input, output, img->w, img->h);
    else out_add(err, "mdv: cannot save %s: %s\n", output, SDL_GetError());
    SDL_DestroySurface(img);
    return ok;
}

static bool system_is_dark(void)
{
    /* The system theme is read by SDL's video subsystem; initialising it
     * opens no window. Without one (no display at all) it is light. */
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return false;
    bool dark = SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return dark;
}

int export_png(const CliOptions *opts)
{
    Out out = {0}, err = {0};
    int status = 0;
    const float scale = opts->scale > 0 ? opts->scale : 1.0f;
    const float width = SDL_ceilf((opts->width > 0 ? opts->width : view_natural_width(1.0f)) * scale);

    const char *output = opts->output;
    bool output_is_dir = output && (ends_with_sep(output) || is_dir(output));
    if (output_is_dir && !is_dir(output)) SDL_CreateDirectory(output); /* "pictures\" */
    if (output && !*output) {
        out_add(&err, "mdv: -o needs a file or folder name\n");
        status = 2;
    } else if (output && !output_is_dir && opts->file_count > 1) {
        out_add(&err, "mdv: -o %s names one file, but %d Markdown files were given; "
                      "give a folder instead\n", output, opts->file_count);
        status = 2;
    }

    /* The fonts unpack on worker threads while SDL starts. */
    const bool serif = opts->serif;
    bool fonts_ok = false;
    SDL_Renderer *r = NULL;
    SDL_Surface *canvas = NULL;
    TTF_TextEngine *engine = NULL;
    View view;
    SDL_zero(view);
    bool view_ok = false;

    if (status == 0) {
        bool dark = opts->theme == CLI_THEME_DARK ||
                    (opts->theme == CLI_THEME_SYSTEM && system_is_dark());
        fonts_ok = fonts_init(16.0f, serif);
        images_init(0);
        /* Drawing goes into target textures, so the canvas itself can be tiny. */
        canvas = SDL_CreateSurface(16, 16, SDL_PIXELFORMAT_RGBA32);
        r = canvas ? SDL_CreateSoftwareRenderer(canvas) : NULL;
        engine = fonts_ok && r ? mdv_text_engine_create(r) : NULL;
        if (!fonts_ok) {
            out_add(&err, "mdv: could not load the embedded fonts\n");
            status = 1;
        } else if (!r || !engine) {
            out_add(&err, "mdv: could not create the renderer: %s\n", SDL_GetError());
            status = 1;
        } else {
            const Theme *theme = dark ? &THEME_DARK : &THEME_LIGHT;
            view_init(&view, engine, theme);
            view.serif = serif;
            view_ok = true;
        }
    }

    for (int i = 0; status != 2 && view_ok && i < opts->file_count; ++i) {
        char *png = png_path(opts->files[i], output, output_is_dir);
        if (!png || !export_one(&view, r, opts->files[i], png, width, scale, &out, &err)) status = 1;
        SDL_free(png);
    }

    if (view_ok) view_destroy(&view);
    images_shutdown();
    if (engine) mdv_text_engine_destroy(engine);
    if (fonts_ok) fonts_shutdown();
    SDL_DestroyRenderer(r);
    SDL_DestroySurface(canvas);

    cli_print_both(out.text, err.text, false);
    SDL_free(out.text);
    SDL_free(err.text);
    SDL_Quit();
    return status;
}
