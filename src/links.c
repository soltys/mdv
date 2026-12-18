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

static bool is_sep(char c) { return c == '/' || c == '\\'; }

bool link_is_unc(const char *path)
{
    return path && is_sep(path[0]) && is_sep(path[1]);
}

/* The server of a UNC path ("server" of \\server\share), as a length. */
static size_t unc_host(const char *path, const char **host)
{
    const char *h = path + 2;
    /* \\?\UNC\server\share and \\.\UNC\server\share */
    if ((h[0] == '?' || h[0] == '.') && is_sep(h[1])) {
        h += 2;
        if (SDL_strncasecmp(h, "UNC", 3) == 0 && is_sep(h[3])) h += 4;
    }
    size_t n = 0;
    while (h[n] && !is_sep(h[n])) ++n;
    *host = h;
    return n;
}

bool link_is_foreign_unc(const char *doc_path, const char *path)
{
    if (!link_is_unc(path)) return false;
    if (!link_is_unc(doc_path)) return true;
    const char *a, *b;
    size_t na = unc_host(doc_path, &a), nb = unc_host(path, &b);
    return na == 0 || na != nb || SDL_strncasecmp(a, b, na) != 0;
}

bool link_is_program(const char *path)
{
    /* What Windows runs, installs or mounts when a file is opened (its own
     * "dangerous types" list from AssocIsDangerous, and the usual script
     * hosts). Compared without case, without the dot. */
    static const char *const kinds[] = {
        "ade", "adp", "app", "application", "appinstaller", "appref-ms", "appx", "appxbundle",
        "bas", "bat", "chm", "cmd", "com", "cpl", "csh", "diagcab", "diagcfg",
        "diagpkg", "exe", "fxp", "gadget", "grp", "hlp", "hpj", "hta", "img", "inf",
        "ins", "iso", "isp", "its", "jar", "jnlp", "job", "js", "jse", "ksh", "library-ms", "lnk",
        "mad", "maf", "mag", "mam", "maq", "mar", "mas", "mat", "mau", "mav", "maw", "mcf", "mda",
        "mdb", "mde", "mdt", "mdw", "mdz", "msc", "msh", "msh1", "msh1xml", "msh2", "msh2xml",
        "mshxml", "msi", "msix", "msixbundle", "msp", "mst", "ops", "pcd", "pif", "pl", "plg",
        "prf", "prg", "ps1", "ps1xml", "ps2", "ps2xml", "psc1", "psc2", "psd1", "psm1",
        "py", "pyc", "pyo", "pyw", "pyz", "pyzw", "rb", "reg", "scf", "scr", "sct",
        "search-ms", "searchconnector-ms", "settingcontent-ms", "shb", "shs", "theme",
        "themepack", "deskthemepack", "url", "vb", "vbe", "vbp", "vbs", "vhd", "vhdx",
        "vsmacros", "vsto", "vsw", "website", "ws", "wsc", "wsf", "wsh", "xbap", "xll", "xnk",
    };
    if (!path) return false;
    const char *name = path;
    for (const char *q = path; *q; ++q) if (is_sep(*q)) name = q + 1;
    /* "x.exe:stream" (and "C:" never reaches here: name has no drive). */
    if (SDL_strchr(name, ':')) return true;
    size_t n = SDL_strlen(name);
    /* Windows drops trailing dots and spaces: "setup.exe. " runs setup.exe. */
    bool trimmed = false;
    while (n && (name[n - 1] == '.' || name[n - 1] == ' ')) { --n; trimmed = true; }
    if (trimmed && n) return true;
    const char *dot = NULL;
    for (size_t i = 0; i < n; ++i) if (name[i] == '.') dot = name + i;
    if (!dot) return false;
    const char *ext = dot + 1;
    size_t ext_n = (size_t)(name + n - ext);
    for (size_t i = 0; i < SDL_arraysize(kinds); ++i) {
        if (SDL_strlen(kinds[i]) == ext_n && SDL_strncasecmp(ext, kinds[i], ext_n) == 0) return true;
    }
    return false;
}

bool link_is_safe_scheme(const char *url)
{
    return SDL_strncasecmp(url, "http://", 7) == 0 || SDL_strncasecmp(url, "https://", 8) == 0 ||
           SDL_strncasecmp(url, "mailto:", 7) == 0;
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
    /* The path goes inside "..." on a command line: a quote in it, or a
     * backslash before the closing quote, would let the rest become more
     * Neovim arguments (+cmd runs commands). Windows file names never hold
     * '"'; a path that does is not a real file. "--": no option either. */
    const size_t n = SDL_strlen(path);
    if (SDL_strchr(path, '"') || (n && path[n - 1] == '\\')) return false;
    char *cmd = NULL;
    SDL_asprintf(&cmd, "nvim +%d -- \"%s\"", line, path);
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

/* ------------------------------------------------- URLs in documents -- */

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* In place: "My%20Notes.md" -> "My Notes.md". */
void link_percent_decode(char *s)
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

bool link_is_markdown(const char *path)
{
    static const char *const exts[] = {".md", ".markdown", ".mdown", ".mkd", ".mkdn"};
    size_t n = SDL_strlen(path);
    for (size_t i = 0; i < SDL_arraysize(exts); ++i) {
        size_t e = SDL_strlen(exts[i]);
        if (n > e && SDL_strcasecmp(path + n - e, exts[i]) == 0) return true;
    }
    return false;
}

/* "scheme:" in front (RFC 3986: a letter, then letters, digits, + - .).
 * One letter is a drive ("C:/notes.md"), not a scheme. */
bool link_has_scheme(const char *u)
{
    if (!SDL_isalpha((unsigned char)u[0])) return false;
    size_t i = 1;
    while (SDL_isalnum((unsigned char)u[i]) || u[i] == '+' || u[i] == '-' || u[i] == '.') ++i;
    return u[i] == ':' && i >= 2;
}
