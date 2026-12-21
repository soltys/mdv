/* POSIX side of platform.h: Linux (and macOS development builds). */
#include "platform.h"

#include <SDL3/SDL.h>

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define PLATFORM_STDIN_MAX (1u << 20) /* a megabyte of file names is plenty */

/* ---------------------------------------------------------- process -- */

void platform_harden_process(void) {}

/* Started from a terminal: like a GUI program, give the prompt back. The
 * child keeps everything parsed so far (the file names read from stdin
 * too), so unlike Windows nothing is passed on. setsid(): closing the
 * terminal does not take the window with it. */
bool platform_detach_from_console(const char *const *files, int count)
{
    (void)files;
    (void)count;
    if (!isatty(STDERR_FILENO) || SDL_getenv("MDV_NO_DETACH")) return false;
    fflush(NULL);
    const pid_t pid = fork();
    if (pid < 0) return false; /* run attached */
    if (pid > 0) return true;  /* the shell's process: done */
    setsid();
    const int null = open("/dev/null", O_RDWR);
    if (null >= 0) {
        dup2(null, STDIN_FILENO);
        dup2(null, STDOUT_FILENO);
        dup2(null, STDERR_FILENO);
        if (null > STDERR_FILENO) close(null);
    }
    return false;
}

/* ---------------------------------------------------------- console -- */

void platform_print(const char *out_text, const char *err_text, bool box)
{
    (void)box;
    if (out_text) { fputs(out_text, stdout); fflush(stdout); }
    if (err_text) { fputs(err_text, stderr); fflush(stderr); }
}

bool platform_stdin_redirected(bool explicit_dash)
{
    struct stat st;
    if (fstat(0, &st) != 0) return false;
    return explicit_dash || S_ISFIFO(st.st_mode) || S_ISREG(st.st_mode);
}

static char *read_all_stdin(size_t *len)
{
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
        ssize_t got = read(0, buf + n, cap - n);
        if (got <= 0) break;
        n += (size_t)got;
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

static char *to_utf8(char *text, size_t len)
{
    (void)len;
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
    int fd = (int)SDL_GetNumberProperty(props, SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);
    if (fd >= 0) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
}

long long platform_pipe_read(SDL_IOStream *io, char *dst, size_t size)
{
    SDL_PropertiesID props = SDL_GetIOProperties(io);
    int fd = (int)SDL_GetNumberProperty(props, SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);
    if (fd >= 0) {
        for (;;) {
            ssize_t got = read(fd, dst, size);
            if (got > 0) return (long long)got;
            if (got == 0) return -1;
            if (errno == EINTR) continue;
            return errno == EAGAIN ? 0 : -1;
        }
    }
    size_t got = SDL_ReadIO(io, dst, size);
    if (got > 0) return (long long)got;
    return SDL_GetIOStatus(io) == SDL_IO_STATUS_NOT_READY ? 0 : -1;
}

/* -------------------------------------------------------- processes -- */

/* Full path of `name` on PATH (or `name` itself when it has a slash and is
 * executable); NULL if not found. SDL_free it. */
static char *find_program(const char *name)
{
    if (!name || !*name) return NULL;
    if (SDL_strchr(name, '/')) return access(name, X_OK) == 0 ? SDL_strdup(name) : NULL;
    const char *path = SDL_getenv("PATH");
    if (!path) path = "/usr/local/bin:/usr/bin:/bin";
    for (const char *p = path; *p;) {
        const char *end = SDL_strchr(p, ':');
        const size_t n = end ? (size_t)(end - p) : SDL_strlen(p);
        char *full = NULL;
        if (n && SDL_asprintf(&full, "%.*s/%s", (int)n, p, name) > 0 && access(full, X_OK) == 0) return full;
        SDL_free(full);
        p += n + (end ? 1 : 0);
    }
    return NULL;
}

/* How each terminal takes the command to run after its own name. */
typedef struct Terminal {
    const char *name;
    const char *run; /* argument before the command, NULL = none */
} Terminal;

static const Terminal TERMINALS[] = {
    {"x-terminal-emulator", "-e"}, /* Debian / Ubuntu alternatives */
    {"kitty", NULL},
    {"foot", NULL},
    {"alacritty", "-e"},
    {"wezterm", "start"},
    {"ghostty", "-e"},
    {"gnome-terminal", "--"},
    {"ptyxis", "--"},
    {"kgx", "--"},
    {"konsole", "-e"},
    {"xfce4-terminal", "-x"},
    {"mate-terminal", "-x"},
    {"tilix", "-e"},
    {"terminator", "-x"},
    {"lxterminal", "-e"},
    {"urxvt", "-e"},
    {"xterm", "-e"},
};

static const char *terminal_run_arg(const char *path)
{
    const char *base = SDL_strrchr(path, '/');
    base = base ? base + 1 : path;
    for (size_t i = 0; i < SDL_arraysize(TERMINALS); ++i) {
        if (SDL_strcmp(base, TERMINALS[i].name) == 0) return TERMINALS[i].run;
    }
    return "-e"; /* $TERMINAL of an unknown kind: the usual convention */
}

bool platform_open_console(const char *const *argv)
{
    if (!argv || !argv[0]) return false;
    char *prog = find_program(argv[0]);
    if (!prog) return false;
    char *term = find_program(SDL_getenv("TERMINAL"));
    for (size_t i = 0; !term && i < SDL_arraysize(TERMINALS); ++i) term = find_program(TERMINALS[i].name);
    if (!term) {
        SDL_free(prog);
        return false;
    }
    int n = 0;
    while (argv[n]) ++n;
    /* term [run] prog argv[1..] NULL; built before fork(), as the child of a
     * threaded process may only exec. */
    const char **args = SDL_calloc((size_t)n + 4, sizeof *args);
    bool started = false;
    if (args) {
        int k = 0;
        args[k++] = term;
        const char *run = terminal_run_arg(term);
        if (run) args[k++] = run;
        args[k++] = prog;
        for (int i = 1; i < n; ++i) args[k++] = argv[i];
        args[k] = NULL;
        /* Double fork: the terminal is nobody's child here (no zombie) and
         * lives on when mdv closes. */
        const pid_t pid = fork();
        if (pid == 0) {
            setsid();
            const int null = open("/dev/null", O_RDWR);
            if (null >= 0) {
                dup2(null, STDIN_FILENO);
                dup2(null, STDOUT_FILENO);
                dup2(null, STDERR_FILENO);
            }
            if (fork() == 0) execv(term, (char *const *)args);
            _exit(0);
        }
        if (pid > 0) {
            while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
            started = true;
        }
    }
    SDL_free(args);
    SDL_free(term);
    SDL_free(prog);
    return started;
}

/* ---------------------------------------------------------- network -- */

/* libcurl, opened on the first remote image. Only the stable part of its
 * ABI is used (option numbers are fixed by curl.h for good), so there is
 * no build dependency and a system without libcurl just shows alt text. */
enum {
    CURLOPT_WRITEDATA_ = 10001,
    CURLOPT_URL_ = 10002,
    CURLOPT_USERAGENT_ = 10018,
    CURLOPT_WRITEFUNCTION_ = 20011,
    CURLOPT_TIMEOUT_ = 13,
    CURLOPT_LOW_SPEED_LIMIT_ = 19,
    CURLOPT_LOW_SPEED_TIME_ = 20,
    CURLOPT_FOLLOWLOCATION_ = 52,
    CURLOPT_MAXREDIRS_ = 68,
    CURLOPT_CONNECTTIMEOUT_ = 78,
    CURLOPT_NOSIGNAL_ = 99,
    CURLOPT_PROTOCOLS_ = 181,       /* bit mask; the _STR forms need 7.85 */
    CURLOPT_REDIR_PROTOCOLS_ = 182,
    CURLPROTO_HTTP_ = 1,
    CURLPROTO_HTTPS_ = 2,
    CURLINFO_RESPONSE_CODE_ = 0x200002,
    CURL_GLOBAL_DEFAULT_ = 3,
};

typedef size_t (*CurlWrite)(char *, size_t, size_t, void *);

static struct {
    SDL_InitState once;
    bool ok;
    int (*global_init)(long flags);
    void *(*easy_init)(void);
    int (*easy_setopt)(void *curl, int option, ...);
    int (*easy_perform)(void *curl);
    int (*easy_getinfo)(void *curl, int info, ...);
    void (*easy_cleanup)(void *curl);
} curl;

static bool curl_load(void)
{
    if (!SDL_ShouldInit(&curl.once)) return curl.ok;
    void *lib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
    if (!lib) lib = dlopen("libcurl.so", RTLD_NOW | RTLD_LOCAL);
    if (lib) {
        *(void **)&curl.global_init = dlsym(lib, "curl_global_init");
        *(void **)&curl.easy_init = dlsym(lib, "curl_easy_init");
        *(void **)&curl.easy_setopt = dlsym(lib, "curl_easy_setopt");
        *(void **)&curl.easy_perform = dlsym(lib, "curl_easy_perform");
        *(void **)&curl.easy_getinfo = dlsym(lib, "curl_easy_getinfo");
        *(void **)&curl.easy_cleanup = dlsym(lib, "curl_easy_cleanup");
        curl.ok = curl.global_init && curl.easy_init && curl.easy_setopt && curl.easy_perform &&
                  curl.easy_getinfo && curl.easy_cleanup && curl.global_init(CURL_GLOBAL_DEFAULT_) == 0;
    }
    SDL_SetInitialized(&curl.once, true);
    return curl.ok;
}

typedef struct Download {
    char *buf;
    size_t len, cap, max;
} Download;

static size_t on_data(char *data, size_t size, size_t count, void *user)
{
    Download *d = user;
    const size_t n = size * count;
    if (n > d->max - d->len) return 0; /* too big: curl stops with an error */
    if (d->len + n > d->cap) {
        size_t cap = d->cap ? d->cap : 64 * 1024;
        while (cap < d->len + n) cap *= 2;
        if (cap > d->max) cap = d->max;
        char *b = SDL_realloc(d->buf, cap);
        if (!b) return 0;
        d->buf = b;
        d->cap = cap;
    }
    SDL_memcpy(d->buf + d->len, data, n);
    d->len += n;
    return n;
}

void *platform_http_get(const char *url, size_t max_bytes, size_t *out_len)
{
    if (!curl_load()) return NULL;
    void *h = curl.easy_init();
    if (!h) return NULL;
    Download d = {NULL, 0, 0, max_bytes};
    const long protocols = CURLPROTO_HTTP_ | CURLPROTO_HTTPS_;
    curl.easy_setopt(h, CURLOPT_URL_, url);
    curl.easy_setopt(h, CURLOPT_PROTOCOLS_, protocols);
    curl.easy_setopt(h, CURLOPT_REDIR_PROTOCOLS_, protocols);
    curl.easy_setopt(h, CURLOPT_FOLLOWLOCATION_, 1L);
    curl.easy_setopt(h, CURLOPT_MAXREDIRS_, 10L);
    curl.easy_setopt(h, CURLOPT_NOSIGNAL_, 1L); /* worker thread */
    /* As WinHTTP on Windows: 10 s to connect, give up when stalled 30 s. */
    curl.easy_setopt(h, CURLOPT_CONNECTTIMEOUT_, 10L);
    curl.easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT_, 1L);
    curl.easy_setopt(h, CURLOPT_LOW_SPEED_TIME_, 30L);
    curl.easy_setopt(h, CURLOPT_TIMEOUT_, 120L);
    curl.easy_setopt(h, CURLOPT_USERAGENT_, "mdv");
    curl.easy_setopt(h, CURLOPT_WRITEFUNCTION_, (CurlWrite)on_data);
    curl.easy_setopt(h, CURLOPT_WRITEDATA_, (void *)&d);
    long status = 0;
    const bool ok = curl.easy_perform(h) == 0 && curl.easy_getinfo(h, CURLINFO_RESPONSE_CODE_, &status) == 0 &&
                    status == 200 && d.len > 0;
    curl.easy_cleanup(h);
    if (!ok) {
        SDL_free(d.buf);
        return NULL;
    }
    *out_len = d.len;
    return d.buf;
}
