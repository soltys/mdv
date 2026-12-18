/* The user PATH for the installer: see userpath.h. */
#include "userpath.h"
#include "cli.h"

#include <SDL3/SDL.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wchar.h>

static int fail(const char *what, DWORD err)
{
    char *msg = NULL;
    SDL_asprintf(&msg, "mdv: %s (error %lu)\n", what, (unsigned long)err);
    cli_print(msg ? msg : "mdv: user PATH not changed\n", true, false);
    SDL_free(msg);
    return 1;
}

/* Full path without a trailing \ (kept for a drive root like C:\). */
static wchar_t *normalize(const wchar_t *path)
{
    if (!path || !*path) return NULL;
    wchar_t expanded[32768];
    DWORD n = ExpandEnvironmentStringsW(path, expanded, (DWORD)SDL_arraysize(expanded));
    if (n == 0 || n > SDL_arraysize(expanded)) return NULL;
    DWORD len = GetFullPathNameW(expanded, 0, NULL, NULL);
    if (len == 0) return NULL;
    wchar_t *full = SDL_malloc(sizeof(wchar_t) * len);
    if (!full) return NULL;
    len = GetFullPathNameW(expanded, len, full, NULL);
    while (len > 3 && (full[len - 1] == L'\\' || full[len - 1] == L'/')) full[--len] = 0;
    return full;
}

static bool same_dir(const wchar_t *entry, size_t entry_len, const wchar_t *dir)
{
    wchar_t *e = SDL_malloc(sizeof(wchar_t) * (entry_len + 1));
    if (!e) return false;
    SDL_memcpy(e, entry, sizeof(wchar_t) * entry_len);
    e[entry_len] = 0;
    /* Entries are often written with quotes or spaces around them. */
    wchar_t *s = e;
    while (*s == L' ' || *s == L'"') ++s;
    size_t n = wcslen(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'"')) s[--n] = 0;
    wchar_t *full = normalize(s);
    bool same = full && CompareStringOrdinal(full, -1, dir, -1, TRUE) == CSTR_EQUAL;
    SDL_free(full);
    SDL_free(e);
    return same;
}

int userpath_run(bool add, const char *dir_utf8)
{
    wchar_t *dir = NULL;
    if (dir_utf8 && *dir_utf8) {
        int n = MultiByteToWideChar(CP_UTF8, 0, dir_utf8, -1, NULL, 0);
        wchar_t *w = n > 0 ? SDL_malloc(sizeof(wchar_t) * (size_t)n) : NULL;
        if (w && MultiByteToWideChar(CP_UTF8, 0, dir_utf8, -1, w, n) > 0) dir = normalize(w);
        SDL_free(w);
    } else {
        wchar_t exe[32768];
        DWORD n = GetModuleFileNameW(NULL, exe, (DWORD)SDL_arraysize(exe));
        if (n == 0 || n >= SDL_arraysize(exe)) return fail("can't find mdv.exe's folder", GetLastError());
        wchar_t *slash = wcsrchr(exe, L'\\');
        if (slash) *slash = 0;
        dir = normalize(exe);
    }
    if (!dir) return fail("bad folder for the user PATH", ERROR_BAD_PATHNAME);

    HKEY key;
    LSTATUS rc = RegCreateKeyExW(HKEY_CURRENT_USER, L"Environment", 0, NULL, 0,
                                 KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &key, NULL);
    if (rc != ERROR_SUCCESS) { SDL_free(dir); return fail("can't open HKCU\\Environment", (DWORD)rc); }

    /* The value as stored (%VARS% unexpanded), whatever its length. */
    DWORD type = REG_EXPAND_SZ, bytes = 0;
    wchar_t *old = NULL;
    rc = RegQueryValueExW(key, L"Path", NULL, &type, NULL, &bytes);
    if (rc == ERROR_SUCCESS) {
        if (type != REG_SZ && type != REG_EXPAND_SZ) {
            RegCloseKey(key); SDL_free(dir);
            return fail("the user PATH is not text", ERROR_INVALID_DATA);
        }
        for (;;) {
            old = SDL_realloc(old, bytes + 2 * sizeof(wchar_t));
            if (!old) { RegCloseKey(key); SDL_free(dir); return fail("out of memory", ERROR_OUTOFMEMORY); }
            DWORD got = bytes;
            rc = RegQueryValueExW(key, L"Path", NULL, &type, (BYTE *)old, &got);
            if (rc == ERROR_MORE_DATA) { bytes = got; continue; }
            if (rc != ERROR_SUCCESS) break;
            old[got / sizeof(wchar_t)] = 0; /* may be stored without its 0 */
            break;
        }
        if (rc != ERROR_SUCCESS) {
            RegCloseKey(key); SDL_free(dir); SDL_free(old);
            return fail("can't read the user PATH", (DWORD)rc);
        }
    } else if (rc == ERROR_FILE_NOT_FOUND) {
        type = REG_EXPAND_SZ;
    } else {
        RegCloseKey(key); SDL_free(dir);
        return fail("can't read the user PATH", (DWORD)rc);
    }

    /* New value: every entry that isn't dir, in order (empty ones dropped
     * only when something changes), then dir when adding. */
    const wchar_t *src = old ? old : L"";
    size_t src_len = wcslen(src), dir_len = wcslen(dir);
    wchar_t *out = SDL_malloc(sizeof(wchar_t) * (src_len + dir_len + 2));
    if (!out) { RegCloseKey(key); SDL_free(dir); SDL_free(old); return fail("out of memory", ERROR_OUTOFMEMORY); }
    size_t o = 0;
    bool found = false;
    for (const wchar_t *p = src; *p;) {
        const wchar_t *end = wcschr(p, L';');
        size_t n = end ? (size_t)(end - p) : wcslen(p);
        if (n > 0) {
            if (same_dir(p, n, dir)) {
                found = true;
            } else {
                if (o) out[o++] = L';';
                SDL_memcpy(out + o, p, sizeof(wchar_t) * n);
                o += n;
            }
        }
        p += n;
        if (*p == L';') ++p;
    }
    bool changed;
    if (add) {
        changed = !found;
        if (o) out[o++] = L';';
        SDL_memcpy(out + o, dir, sizeof(wchar_t) * dir_len);
        o += dir_len;
    } else {
        changed = found;
    }
    out[o] = 0;

    int status = 0;
    if (changed) {
        if (o == 0) rc = RegDeleteValueW(key, L"Path");
        else rc = RegSetValueExW(key, L"Path", 0, type, (const BYTE *)out, (DWORD)((o + 1) * sizeof(wchar_t)));
        if (rc != ERROR_SUCCESS) {
            status = fail("can't write the user PATH", (DWORD)rc);
        } else {
            /* New consoles and Explorer pick the change up from this. */
            DWORD_PTR result;
            SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment",
                                SMTO_ABORTIFHUNG, 1000, &result);
        }
    }
    RegCloseKey(key);
    SDL_free(out);
    SDL_free(old);
    SDL_free(dir);
    return status;
}

#else

int userpath_run(bool add, const char *dir)
{
    (void)add; (void)dir;
    cli_print("mdv: --path-add / --path-remove are for Windows only\n", true, false);
    return 1;
}

#endif
