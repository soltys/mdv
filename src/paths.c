/* File paths: names, absolute paths, comparing two spellings. */
#include "paths.h"

#include <SDL3/SDL.h>

const char *path_base_name(const char *path)
{
    const char *name = path;
    for (const char *q = path; *q; ++q) if (*q == '/' || *q == '\\') name = q + 1;
    return name;
}

char *path_absolute(const char *path)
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

bool path_same(const char *a, const char *b)
{
    char *x = path_absolute(a), *y = path_absolute(b);
#ifdef _WIN32
    bool same = x && y && SDL_strcasecmp(x, y) == 0;
#else
    bool same = x && y && SDL_strcmp(x, y) == 0;
#endif
    SDL_free(x);
    SDL_free(y);
    return same;
}
