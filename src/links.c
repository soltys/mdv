/*
 * Where local links and images point (see links.h).
 */
#include "links.h"

#include <SDL3/SDL.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

/* Folder of doc_path, without the trailing separator; NULL if it has none. */
static char *folder_of(const char *doc_path)
{
    if (!doc_path || !*doc_path) return NULL;
    const char *slash = NULL;
    for (const char *q = doc_path; *q; ++q) if (*q == '/' || *q == '\\') slash = q;
    return slash ? SDL_strndup(doc_path, (size_t)(slash - doc_path)) : NULL;
}

static bool has_git(const char *dir)
{
    char *probe = NULL;
    SDL_asprintf(&probe, "%s/.git", dir);
    bool found = probe && SDL_GetPathInfo(probe, NULL);
    SDL_free(probe);
    return found;
}

/* The nearest folder at or above `dir` with a .git folder (or file, for
 * worktrees and submodules); NULL if none. */
static char *repo_root(const char *dir)
{
    char *d = SDL_strdup(dir);
    while (d && *d) {
        if (has_git(d)) return d;
        char *slash = NULL;
        for (char *q = d; *q; ++q) if (*q == '/' || *q == '\\') slash = q;
        if (!slash || slash == d) break;
        *slash = 0;
        if (slash > d && slash[-1] == ':') break; /* "C:" alone: done */
    }
    SDL_free(d);
    return NULL;
}

char *link_resolve(const char *doc_path, const char *local)
{
    char *out = NULL;
    const bool unc = (local[0] == '/' || local[0] == '\\') && (local[1] == '/' || local[1] == '\\');
    const bool drive = local[0] && local[1] == ':';
    const bool rooted = (local[0] == '/' || local[0] == '\\') && !unc;
    char *dir = folder_of(doc_path);
    if (rooted && dir) {
        char *root = repo_root(dir);
        if (root) {
            SDL_asprintf(&out, "%s%s", root, local);
            SDL_free(root);
        }
    }
    if (!out) {
        if (rooted || unc || drive || !dir) out = SDL_strdup(local);
        else SDL_asprintf(&out, "%s/%s", dir, local);
    }
    SDL_free(dir);
    return out;
}

int link_line_anchor(const char *a)
{
    if (!a) return 0;
    if (*a == '#') a++;
    if ((a[0] != 'L' && a[0] != 'l') || !SDL_isdigit((unsigned char)a[1])) return 0;
    long line = SDL_strtol(a + 1, NULL, 10);
    return line > 0 && line < 100000000 ? (int)line : 0;
}

bool link_open_in_nvim(const char *path, int line)
{
#ifdef _WIN32
    bool started = false;
    char *cmd = NULL;
    SDL_asprintf(&cmd, "nvim +%d \"%s\"", line, path);
    WCHAR *wcmd = cmd ? (WCHAR *)SDL_iconv_utf8_ucs2(cmd) : NULL;
    if (wcmd) {
        STARTUPINFOW si;
        SDL_zero(si);
        si.cb = sizeof si;
        PROCESS_INFORMATION pi;
        started = CreateProcessW(NULL, wcmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi) != 0;
        if (started) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
    SDL_free(wcmd);
    SDL_free(cmd);
    return started;
#else
    (void)path;
    (void)line;
    return false;
#endif
}
