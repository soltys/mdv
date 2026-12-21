#include "settings.h"

#include <SDL3/SDL.h>
#include "cli.h"

/* %LOCALAPPDATA%\soltys\mdv\ on Windows, the installer's default folder
 * (Paweł's choice), read from the environment so startup does not load
 * shell32 for SHGetFolderPath (SDL_GetPrefPath); elsewhere the XDG config
 * folder ($XDG_CONFIG_HOME/mdv/, else ~/.config/mdv/). NULL when there is
 * none. The folder may not exist yet. */
static char *settings_dir(void)
{
#ifdef _WIN32
    const char *local = SDL_getenv("LOCALAPPDATA");
    if (!local || !*local) return NULL;
    char *dir = NULL;
    if (SDL_asprintf(&dir, "%s\\soltys\\mdv\\", local) < 0) return NULL;
    return dir;
#else
    const char *config = SDL_getenv("XDG_CONFIG_HOME");
    const char *home = SDL_getenv("HOME");
    char *dir = NULL;
    if (config && *config == '/') {
        if (SDL_asprintf(&dir, "%s/mdv/", config) < 0) return NULL;
    } else if (home && *home) {
        if (SDL_asprintf(&dir, "%s/.config/mdv/", home) < 0) return NULL;
    }
    return dir;
#endif
}

static char *settings_path(void)
{
    char *dir = settings_dir();
    if (!dir) return NULL;
    char *path = NULL;
    if (SDL_asprintf(&path, "%ssettings.ini", dir) < 0) path = NULL;
    SDL_free(dir);
    return path;
}

#ifdef _WIN32
/* Where the first builds with settings kept them (%APPDATA%\mdv). Read
 * only while the new file does not exist; removed once the new one is
 * written. */
static char *old_settings_path(void)
{
    const char *appdata = SDL_getenv("APPDATA");
    char *path = NULL;
    if (!appdata || !*appdata || SDL_asprintf(&path, "%s\\mdv\\settings.ini", appdata) < 0) return NULL;
    return path;
}
#endif

static void defaults(Settings *s)
{
    SDL_zerop(s);
    s->theme = CLI_THEME_SYSTEM;
    s->serif = true;
    s->zoom = 1.0f;
    s->text_size = 16;
    s->vertical = true;
}

static bool parse_int(const char *v, int *out)
{
    char *end = NULL;
    long n = SDL_strtol(v, &end, 10);
    if (end == v || n < -1000000 || n > 1000000) return false;
    *out = (int)n;
    return true;
}

static void apply(Settings *s, const char *key, const char *v)
{
    int n;
    if (SDL_strcmp(key, "theme") == 0) {
        if (SDL_strcmp(v, "light") == 0) s->theme = CLI_THEME_LIGHT;
        else if (SDL_strcmp(v, "dark") == 0) s->theme = CLI_THEME_DARK;
        else if (SDL_strcmp(v, "system") == 0) s->theme = CLI_THEME_SYSTEM;
    } else if (SDL_strcmp(key, "font") == 0) {
        if (SDL_strcmp(v, "serif") == 0) s->serif = true;
        else if (SDL_strcmp(v, "sans") == 0) s->serif = false;
    } else if (SDL_strcmp(key, "zoom") == 0) {
        if (parse_int(v, &n) && n >= 50 && n <= 300) s->zoom = (float)n / 100.0f;
    } else if (SDL_strcmp(key, "text_size") == 0) {
        if (parse_int(v, &n) && n >= 10 && n <= 32) s->text_size = n;
    } else if (SDL_strcmp(key, "split") == 0) {
        if (SDL_strcmp(v, "side-by-side") == 0) s->vertical = true;
        else if (SDL_strcmp(v, "stacked") == 0) s->vertical = false;
    } else if (SDL_strcmp(key, "editor") == 0) {
        if (SDL_strcmp(v, "first") == 0) s->editor_second = false;
        else if (SDL_strcmp(v, "second") == 0) s->editor_second = true;
    } else if (SDL_strcmp(key, "window") == 0) {
        /* x,y,width,height */
        int k[4];
        const char *p = v;
        for (int i = 0; i < 4; ++i) {
            char *end = NULL;
            long x = SDL_strtol(p, &end, 10);
            if (end == p || x < -100000 || x > 100000) return;
            k[i] = (int)x;
            p = end;
            if (i < 3) {
                if (*p != ',') return;
                p++;
            }
        }
        if (k[2] < 200 || k[3] < 150) return;
        s->x = k[0], s->y = k[1], s->w = k[2], s->h = k[3];
        s->has_window = true;
    } else if (SDL_strcmp(key, "renderer") == 0) {
        if (SDL_strcmp(v, "software") == 0) s->software = true;
        else if (SDL_strcmp(v, "default") == 0) s->software = false;
    } else if (SDL_strcmp(key, "maximized") == 0) {
        if (parse_int(v, &n)) s->maximized = n != 0;
    }
}

static char *trim(char *a, char *e)
{
    while (a < e && (*a == ' ' || *a == '\t')) a++;
    while (e > a && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
    *e = '\0';
    return a;
}

void settings_load(Settings *s)
{
    defaults(s);
    char *path = settings_path();
    if (!path) return;
    size_t len = 0;
    char *text = SDL_LoadFile(path, &len); /* NUL-terminated by SDL */
    SDL_free(path);
#ifdef _WIN32
    if (!text) {
        char *old_path = old_settings_path();
        if (old_path) text = SDL_LoadFile(old_path, &len);
        SDL_free(old_path);
    }
#endif
    if (!text) return;
    for (char *line = text; line < text + len;) {
        char *nl = SDL_strchr(line, '\n');
        char *end = nl ? nl : text + len;
        char *eq = line;
        while (eq < end && *eq != '=') eq++;
        if (eq == end) eq = NULL;
        if (eq && *line != '#' && *line != ';') {
            char *key = trim(line, eq);
            char *value = trim(eq + 1, end);
            apply(s, key, value);
        }
        line = end + 1;
    }
    SDL_free(text);
}

void settings_save(const Settings *s)
{
    static const char *const themes[] = {"system", "light", "dark"};
    char text[640];
    int n = SDL_snprintf(text, sizeof text,
                         "# mdv remembers these between runs; written when mdv closes.\n"
                         "theme=%s\n"
                         "font=%s\n"
                         "zoom=%d\n"
                         "text_size=%d\n"
                         "split=%s\n"
                         "editor=%s\n"
                         "# renderer=software draws without the GPU (grayscale text); default: Direct3D 11\n"
                         "renderer=%s\n",
                         themes[SDL_clamp(s->theme, 0, 2)], s->serif ? "serif" : "sans",
                         (int)SDL_lroundf(s->zoom * 100.0f), s->text_size, s->vertical ? "side-by-side" : "stacked",
                         s->editor_second ? "second" : "first", s->software ? "software" : "default");
    if (s->has_window && n > 0 && n < (int)sizeof text) {
        n += SDL_snprintf(text + n, sizeof text - (size_t)n, "window=%d,%d,%d,%d\nmaximized=%d\n",
                          s->x, s->y, s->w, s->h, s->maximized ? 1 : 0);
    }
    if (n <= 0 || n >= (int)sizeof text) return;

    char *path = settings_path();
    if (!path) return;
    size_t old_len = 0;
    char *old = SDL_LoadFile(path, &old_len);
    const bool same = old && old_len == (size_t)n && SDL_memcmp(old, text, (size_t)n) == 0;
    SDL_free(old);
    if (!same) {
        char *dir = settings_dir();
        if (dir) SDL_CreateDirectory(dir); /* fine when it exists */
        SDL_free(dir);
        /* Write a temporary file and rename it over the old one, so a
         * second mdv closing at the same moment never leaves half a file. */
        char *tmp = NULL;
        bool saved = false;
        if (SDL_asprintf(&tmp, "%s.tmp", path) > 0) {
            saved = SDL_SaveFile(tmp, text, (size_t)n);
            if (saved && !SDL_RenamePath(tmp, path)) {
                SDL_RemovePath(tmp);
                saved = false;
            }
        }
        SDL_free(tmp);
#ifdef _WIN32
        if (saved) { /* moved: drop the old copy */
            char *old_path = old_settings_path();
            if (old_path) SDL_RemovePath(old_path);
            SDL_free(old_path);
        }
#else
        (void)saved;
#endif
    }
    SDL_free(path);
}
