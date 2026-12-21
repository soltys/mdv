/* Windows side of platform.h: the Win32 calls mdv needs outside the
 * window chrome (chrome.c) and the user PATH editor (userpath.c). */
#include "platform.h"

#include <SDL3/SDL.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#ifndef MDV_VERSION
#define MDV_VERSION "0.0.0-dev"
#endif
#define MDV_WIDEN2(s) L##s
#define MDV_WIDEN(s) MDV_WIDEN2(s)
#define MDV_VERSION_W MDV_WIDEN(MDV_VERSION)

#define PLATFORM_STDIN_MAX (1u << 20) /* a megabyte of file names is plenty */

/* ---------------------------------------------------------- console -- */

static bool write_console(HANDLE con, const char *text)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0); /* with the NUL */
    WCHAR *wide = n > 0 ? SDL_malloc(sizeof(WCHAR) * (size_t)n) : NULL;
    if (!wide) return false;
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, n);
    DWORD written;
    bool ok = WriteConsoleW(con, wide, (DWORD)(n - 1), &written, NULL);
    SDL_free(wide);
    return ok;
}

/* Writes to the console mdv runs in. False if there is none.
 *
 * mdv.exe is a console program whose manifest asks for no console of its
 * own (consoleAllocationPolicy "detached"): started from cmd, PowerShell
 * or Windows Terminal it shares the shell's console and the shell waits
 * for it, so text lands before the next prompt, as with any command line
 * tool. Started from Explorer it has no console. */
static bool console_write(const char *text)
{
    HANDLE con = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    if (con && con != INVALID_HANDLE_VALUE && GetConsoleMode(con, &mode)) return write_console(con, text);
    con = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                      OPEN_EXISTING, 0, NULL);
    if (con == INVALID_HANDLE_VALUE) return false;
    bool ok = write_console(con, text);
    CloseHandle(con);
    return ok;
}

static bool redirected(DWORD which, HANDLE *h)
{
    *h = GetStdHandle(which);
    DWORD type = *h && *h != INVALID_HANDLE_VALUE ? GetFileType(*h) : FILE_TYPE_UNKNOWN;
    return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
}

/* ---------------------------------------------------------- process -- */

void platform_harden_process(void)
{
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    /* CreateProcess (and Neovim, which inherits it) skip the current
     * folder when looking for a program given without a path. */
    SetEnvironmentVariableW(L"NoDefaultCurrentDirectoryInExePath", L"1");
    /* SDL hands child processes its own copy of the environment. */
    SDL_SetEnvironmentVariable(SDL_GetEnvironment(), "NoDefaultCurrentDirectoryInExePath", "1", true);
}

/* The command line for the detached copy: mdv's own, plus the files read
 * from stdin (the copy has no stdin). They go in as full paths, which
 * never start with '-', each quoted the way CommandLineToArgvW reads it
 * (Windows names have no '"'; backslashes before the closing quote are
 * doubled). */
static WCHAR *detached_command_line(const char *const *files, int count)
{
    const WCHAR *line = GetCommandLineW();
    size_t chars = wcslen(line);
    size_t cap = chars + 1;
    WCHAR **full = count > 0 ? SDL_calloc((size_t)count, sizeof(WCHAR *)) : NULL;
    for (int i = 0; full && i < count; ++i) {
        const char *name = files[i];
        int wn = MultiByteToWideChar(CP_UTF8, 0, name, -1, NULL, 0);
        WCHAR *wide = wn > 0 ? SDL_malloc(sizeof(WCHAR) * (size_t)wn) : NULL;
        if (wide) MultiByteToWideChar(CP_UTF8, 0, name, -1, wide, wn);
        DWORD n = wide ? GetFullPathNameW(wide, 0, NULL, NULL) : 0;
        full[i] = n ? SDL_malloc(sizeof(WCHAR) * n) : NULL;
        if (full[i] && GetFullPathNameW(wide, n, full[i], NULL) == 0) full[i][0] = L'\0';
        SDL_free(wide);
        if (full[i]) cap += 2 * wcslen(full[i]) + 3; /* space, quotes, doubled backslashes */
    }
    WCHAR *cmd = SDL_malloc(cap * sizeof(WCHAR));
    if (cmd) {
        SDL_memcpy(cmd, line, chars * sizeof(WCHAR));
        size_t at = chars;
        for (int i = 0; full && i < count; ++i) {
            const WCHAR *p = full[i];
            if (!p || !*p) continue;
            size_t n = wcslen(p), tail = 0;
            while (tail < n && p[n - 1 - tail] == L'\\') ++tail;
            cmd[at++] = L' ';
            cmd[at++] = L'"';
            SDL_memcpy(cmd + at, p, n * sizeof(WCHAR));
            at += n;
            for (size_t k = 0; k < tail; ++k) cmd[at++] = L'\\';
            cmd[at++] = L'"';
        }
        cmd[at] = L'\0';
    }
    for (int i = 0; full && i < count; ++i) SDL_free(full[i]);
    SDL_free(full);
    return cmd;
}

bool platform_detach_from_console(const char *const *files, int count)
{    DWORD pids[2];
    DWORD n = GetConsoleProcessList(pids, 2);
    if (n == 0) return false; /* no console: Explorer, a shortcut, the copy below */
    if (n == 1) {
        /* A console made just for mdv: Windows without the "detached"
         * policy, started from Explorer. Close its window right away. */
        FreeConsole();
        return false;
    }
    /* Started from a shell, which now waits for mdv to exit. The viewer
     * can run for hours, so it goes on as a copy of mdv that is detached
     * from the console, and this process ends: the prompt comes back at
     * once, as it did when mdv.exe was a GUI program. With stderr
     * redirected (mdv 2> timing.txt) mdv stays: the shell waits then. */
    HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode;
    if (!err || err == INVALID_HANDLE_VALUE || !GetConsoleMode(err, &mode)) return false;
    WCHAR exe[4096];
    DWORD len = GetModuleFileNameW(NULL, exe, (DWORD)SDL_arraysize(exe));
    if (len == 0 || len >= SDL_arraysize(exe)) return false;
    WCHAR *cmd = detached_command_line(files, count); /* CreateProcessW may write to it */
    if (!cmd) return false;
    STARTUPINFOW si;
    SDL_zero(si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    bool ok = CreateProcessW(exe, cmd, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, NULL, &si, &pi);
    SDL_free(cmd);
    if (!ok) return false;
    AllowSetForegroundWindow(pi.dwProcessId); /* its window comes to the front */
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void platform_print(const char *out_text, const char *err_text, bool box)
{
    /* 1. Redirected to a file or pipe: write the UTF-8 bytes as they are. */
    HANDLE h;
    DWORD written;
    if (out_text && redirected(STD_OUTPUT_HANDLE, &h)) {
        WriteFile(h, out_text, (DWORD)SDL_strlen(out_text), &written, NULL);
        out_text = NULL;
    }
    if (err_text && redirected(STD_ERROR_HANDLE, &h)) {
        WriteFile(h, err_text, (DWORD)SDL_strlen(err_text), &written, NULL);
        err_text = NULL;
    }
    if (!out_text && !err_text) return;
    /* What is left goes to the console in one piece. */
    char *both = NULL;
    const char *text = out_text && err_text
        ? (SDL_asprintf(&both, "%s%s", out_text, err_text) > 0 ? both : out_text)
        : out_text ? out_text : err_text;
    /* 2. Started from a console (cmd, PowerShell, Windows Terminal). */
    /* 3. No console at all: a message box (not for --png, which must
     *    never wait for a click). */
    if (!console_write(text) && box)
        SDL_ShowSimpleMessageBox(err_text ? SDL_MESSAGEBOX_ERROR : SDL_MESSAGEBOX_INFORMATION,
                                 "mdv", text, NULL);
    SDL_free(both);
}

bool platform_stdin_redirected(bool explicit_dash)
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD type = h && h != INVALID_HANDLE_VALUE ? GetFileType(h) : FILE_TYPE_UNKNOWN;
    if (type != FILE_TYPE_PIPE && type != FILE_TYPE_DISK) return false;
    if (explicit_dash) return true;
    /* Started by another program with a pipe it may never close (an IDE,
     * a launcher): no console then, and mdv must not hang before its
     * window. A shell pipeline always has one. */
    DWORD pids[1];
    return GetConsoleProcessList(pids, 1) > 0;
}

static char *read_all_stdin(size_t *len)
{
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    size_t cap = 4096, n = 0;
    char *buf = SDL_malloc(cap + 1);
    if (!buf) return NULL;
    for (;;) {
        if (n == cap) {
            if (cap >= PLATFORM_STDIN_MAX) break;
            char *b = SDL_realloc(buf, cap * 2 + 1);
            if (!b) break;
            buf = b;
            cap *= 2;
        }
        DWORD got = 0;
        if (!ReadFile(h, buf + n, (DWORD)(cap - n), &got, NULL) || got == 0) break;
        n += got;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

/* PowerShell 7.4+, cmd and Git Bash pass fzf's UTF-8 bytes on as they are;
 * Windows PowerShell 5.1 re-encodes a native pipeline with $OutputEncoding.
 * Text that is not UTF-8 is taken as the console's code page. */
static char *to_utf8(char *text, size_t len)
{
    if (len == 0 || len > SDL_MAX_SINT32) return text;
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, (int)len, NULL, 0) > 0) return text;
    UINT cp = GetConsoleCP();
    if (!cp) cp = CP_ACP;
    int wn = MultiByteToWideChar(cp, 0, text, (int)len, NULL, 0);
    WCHAR *wide = wn > 0 ? SDL_malloc(sizeof(WCHAR) * (size_t)wn) : NULL;
    if (!wide) return text;
    MultiByteToWideChar(cp, 0, text, (int)len, wide, wn);
    int un = WideCharToMultiByte(CP_UTF8, 0, wide, wn, NULL, 0, NULL, NULL);
    char *utf8 = un > 0 ? SDL_malloc((size_t)un + 1) : NULL;
    if (utf8) {
        WideCharToMultiByte(CP_UTF8, 0, wide, wn, utf8, un, NULL, NULL);
        utf8[un] = '\0';
        SDL_free(text);
        text = utf8;
    }
    SDL_free(wide);
    return text;
}

char *platform_read_stdin(size_t *len)
{
    char *text = read_all_stdin(len);
    return text ? to_utf8(text, *len) : NULL;
}

/* ------------------------------------------------------------ pipes -- */

void platform_pipe_blocking(SDL_IOStream *io)
{
    if (!io) return;
    SDL_PropertiesID props = SDL_GetIOProperties(io);
    HANDLE h = SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, NULL);
    if (h) {
        DWORD mode = PIPE_READMODE_BYTE | PIPE_WAIT;
        SetNamedPipeHandleState(h, &mode, NULL, NULL);
    }
}

long long platform_pipe_read(SDL_IOStream *io, char *dst, size_t size)
{
    SDL_PropertiesID props = SDL_GetIOProperties(io);
    HANDLE h = SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, NULL);
    if (h) {
        DWORD got = 0;
        if (!ReadFile(h, dst, (DWORD)SDL_min(size, 1u << 30), &got, NULL)) {
            return GetLastError() == ERROR_NO_DATA ? 0 : -1;
        }
        return got > 0 ? (long long)got : -1;
    }
    size_t got = SDL_ReadIO(io, dst, size);
    if (got > 0) return (long long)got;
    return SDL_GetIOStatus(io) == SDL_IO_STATUS_NOT_READY ? 0 : -1;
}

/* -------------------------------------------------------- processes -- */

/* Appends one argument quoted the way CommandLineToArgvW (and the C
 * runtime) split it back: in "...", a run of backslashes doubled before a
 * quote or the closing quote, a quote escaped. */
static void quote_arg(char *dst, size_t *at, const char *arg)
{
    if (*arg && !SDL_strpbrk(arg, " \t\"")) {
        for (const char *p = arg; *p; ++p) dst[(*at)++] = *p;
        return;
    }
    dst[(*at)++] = '"';
    for (const char *p = arg;; ++p) {
        size_t slashes = 0;
        while (*p == '\\') { ++slashes; ++p; }
        if (!*p) {
            for (size_t k = 0; k < slashes * 2; ++k) dst[(*at)++] = '\\';
            break;
        }
        if (*p == '"') slashes = slashes * 2 + 1;
        for (size_t k = 0; k < slashes; ++k) dst[(*at)++] = '\\';
        dst[(*at)++] = *p;
    }
    dst[(*at)++] = '"';
}

bool platform_open_console(const char *const *argv)
{
    size_t cap = 1;
    for (int i = 0; argv[i]; ++i) cap += 2 * SDL_strlen(argv[i]) + 3;
    char *line = SDL_malloc(cap);
    if (!line) return false;
    size_t at = 0;
    for (int i = 0; argv[i]; ++i) {
        if (i) line[at++] = ' ';
        quote_arg(line, &at, argv[i]);
    }
    line[at] = '\0';
    bool started = false;
    WCHAR *wcmd = (WCHAR *)SDL_iconv_utf8_ucs2(line);
    SDL_free(line);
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
    return started;
}

/* ---------------------------------------------------------- network -- */

/* Downloads `url` with WinHTTP (delay-loaded, so it costs nothing until the
 * first remote image). Runs on the image worker thread. Follows redirects,
 * uses the system proxy settings, and gives up on anything but HTTP 200. */
void *platform_http_get(const char *url, size_t max_bytes, size_t *out_len)
{
    void *result = NULL;
    HINTERNET session = NULL, conn = NULL, req = NULL;
    char *buf = NULL;
    size_t len = 0, cap = 0;

    int wn = MultiByteToWideChar(CP_UTF8, 0, url, -1, NULL, 0);
    if (wn <= 0) return NULL;
    wchar_t *wurl = SDL_malloc(sizeof(wchar_t) * (size_t)wn);
    if (!wurl) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, wn);

    URL_COMPONENTS uc;
    SDL_zero(uc);
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc) || !uc.lpszHostName || !uc.dwHostNameLength) goto out;
    wchar_t host[256];
    if (uc.dwHostNameLength >= SDL_arraysize(host)) goto out;
    SDL_memcpy(host, uc.lpszHostName, sizeof(wchar_t) * uc.dwHostNameLength);
    host[uc.dwHostNameLength] = 0;
    /* Path and query are contiguous in the URL; the fragment was stripped. */
    const wchar_t *path = uc.dwUrlPathLength ? uc.lpszUrlPath
                        : uc.dwExtraInfoLength ? uc.lpszExtraInfo : L"/";

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
    const wchar_t *agent = L"mdv/" MDV_VERSION_W;
    session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) /* before Windows 8.1 */
        session = WinHttpOpen(agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) goto out;
    /* resolve, connect, send, receive (ms) */
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 30000);
#ifdef WINHTTP_OPTION_DECOMPRESSION
    DWORD decomp = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(session, WINHTTP_OPTION_DECOMPRESSION, &decomp, sizeof(decomp));
#endif

    conn = WinHttpConnect(session, host, uc.nPort, 0);
    if (!conn) goto out;
    req = WinHttpOpenRequest(conn, L"GET", path, NULL, WINHTTP_NO_REFERER,
                             WINHTTP_DEFAULT_ACCEPT_TYPES,
                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!req) goto out;
    /* Never answer a server's sign-in challenge with the user's Windows
     * credentials: an image URL in a document can point anywhere. */
    DWORD autologon = WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH;
    WinHttpSetOption(req, WINHTTP_OPTION_AUTOLOGON_POLICY, &autologon, sizeof(autologon));
    if (!WinHttpSendRequest(req, L"Accept: image/*, */*;q=0.5\r\n", (DWORD)-1L,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
        goto out;
    if (!WinHttpReceiveResponse(req, NULL)) goto out;

    DWORD status = 0, size = sizeof(status);
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) ||
        status != 200)
        goto out;

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req, &avail)) goto out;
        if (avail == 0) break;
        if (len + avail > max_bytes) goto out;
        if (len + avail > cap) {
            size_t ncap = cap ? cap : 64 * 1024;
            while (ncap < len + avail) ncap *= 2;
            char *nb = SDL_realloc(buf, ncap);
            if (!nb) goto out;
            buf = nb;
            cap = ncap;
        }
        DWORD got = 0;
        if (!WinHttpReadData(req, buf + len, avail, &got)) goto out;
        if (got == 0) break;
        len += got;
    }
    if (len) {
        result = buf;
        buf = NULL;
        *out_len = len;
    }
out:
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    SDL_free(buf);
    SDL_free(wurl);
    return result;
}
