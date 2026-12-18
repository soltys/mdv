/* POSIX side of platform.h. Builds for Linux and macOS are for
 * development and tests only: what Windows needs a console or WinHTTP for
 * is a plain no-op here. */
#include "platform.h"

#include <SDL3/SDL.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#define PLATFORM_STDIN_MAX (1u << 20) /* a megabyte of file names is plenty */

/* ---------------------------------------------------------- process -- */

void platform_harden_process(void) {}

bool platform_detach_from_console(const char *const *files, int count)
{
    (void)files;
    (void)count;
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

bool platform_open_console(const char *command_line)
{
    (void)command_line;
    return false;
}

/* ---------------------------------------------------------- network -- */

void *platform_http_get(const char *url, size_t max_bytes, size_t *out_len)
{
    (void)url;
    (void)max_bytes;
    (void)out_len;
    return NULL;
}
