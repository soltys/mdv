#include "nvim.h"
#include "assets.h"
#include "timing.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#endif

static SDL_Thread *start_thread;
static char *start_file;

/* ------------------------------------------------------------ startup -- */

#ifdef _WIN32
/* Before the rename to mdv the program was called md and kept this file in
 * %APPDATA%\md. Removed once, when mdv writes its own copy; the folder goes
 * too when nothing else is in it. */
static void remove_old_config(void)
{
    const char *appdata = SDL_getenv("APPDATA");
    if (!appdata || !*appdata) return;
    char *old = NULL;
    if (SDL_asprintf(&old, "%s\\md\\init.lua", appdata) > 0) SDL_RemovePath(old);
    SDL_free(old);
    old = NULL;
    if (SDL_asprintf(&old, "%s\\md", appdata) > 0) SDL_RemovePath(old);
    SDL_free(old);
}
#endif

/* Writes the embedded init.lua next to mdv's other per-user data, skipping
 * the write when the file on disk is already identical. */
static char *install_config(void)
{
    const void *data;
    size_t size;
    if (!asset_get(ASSET_NVIM_INIT, &data, &size)) {
        SDL_SetError("embedded nvim config missing");
        return NULL;
    }
    char *dir = SDL_GetPrefPath(NULL, "mdv");
    if (!dir) return NULL;
    char *path = NULL;
    SDL_asprintf(&path, "%sinit.lua", dir);
    SDL_free(dir);
    if (!path) return NULL;

    size_t old_size = 0;
    void *old = SDL_LoadFile(path, &old_size);
    bool same = old && old_size == size && SDL_memcmp(old, data, size) == 0;
    SDL_free(old);
    if (!same && !SDL_SaveFile(path, data, size)) {
        SDL_free(path);
        return NULL;
    }
#ifdef _WIN32
    if (!same) remove_old_config();
#endif
    return path;
}

/* SDL creates the pipes non-blocking; the reader thread wants to sleep in
 * read() and writes should never be partial, so switch them to blocking. */
static void make_blocking(SDL_IOStream *io)
{
    if (!io) return;
    SDL_PropertiesID props = SDL_GetIOProperties(io);
#ifdef _WIN32
    HANDLE h = SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, NULL);
    if (h) {
        DWORD mode = PIPE_READMODE_BYTE | PIPE_WAIT;
        SetNamedPipeHandleState(h, &mode, NULL, NULL);
    }
#else
    int fd = (int)SDL_GetNumberProperty(props, SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);
    if (fd >= 0) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) & ~O_NONBLOCK);
#endif
}

/* Version of the nvim found on PATH, packed by NVIM_VERSION(); 0 = not
 * checked yet, -1 = not found. Set by the embed check or nvim_path_version. */
static SDL_AtomicInt path_version;

static void format_version(char *dst, size_t size, int v)
{
    SDL_snprintf(dst, size, "%d.%d.%d", (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

void nvim_version_error(char *dst, size_t size, int version)
{
    char found[24];
    format_version(found, sizeof found, version);
    SDL_snprintf(dst, size, "Neovim %d.%d or newer is required (found %s)",
                 NVIM_MIN_MAJOR, NVIM_MIN_MINOR, found);
}

static long long read_some(SDL_IOStream *io, char *dst, size_t size);
static uint32_t begin_request(Nvim *nv, MpBuf *b, const char *method, uint32_t nparams);

/* Before anything else, asks the fresh nvim for nvim_get_api_info: with
 * --embed it answers requests while it waits for a UI, and has not sourced
 * the config yet, so a too old Neovim never runs it. One round trip on the
 * start thread, no second process. Keeps the channel id for nvim_attach and
 * any bytes past the reply for the reader thread. Returns the packed
 * version, or 0 when nvim did not answer. */
static int check_api_version(Nvim *nv)
{
    MpBuf b = {0};
    uint32_t id = begin_request(nv, &b, "nvim_get_api_info", 0);
    bool sent = b.len && SDL_WriteIO(nv->in, b.data, b.len) == b.len;
    mp_buf_free(&b);
    if (!sent) return 0;

    size_t cap = 1 << 14, len = 0;
    char *buf = SDL_malloc(cap);
    int version = 0;
    for (bool done = false; buf && !done;) {
        if (cap - len < 4096) {
            char *bigger = SDL_realloc(buf, cap * 2);
            if (!bigger) break;
            buf = bigger;
            cap *= 2;
        }
        long long got = read_some(nv->out, buf + len, cap - len);
        if (got == 0) { SDL_Delay(1); continue; }
        if (got < 0) break; /* nvim exited */
        len += (size_t)got;

        size_t pos = 0;
        while (!done) {
            MpMsg msg;
            size_t used = mp_decode(buf + pos, len - pos, &msg);
            if (used == 0) break;
            if (used == SIZE_MAX) { done = true; break; }
            pos += used;
            const MpObj *m = &msg.root;
            if (mp_int(mp_at(m, 0)) == 1 && (uint32_t)mp_int(mp_at(m, 1)) == id) {
                const MpObj *result = mp_at(m, 3);
                const MpObj *ver = mp_map_get(mp_at(result, 1), "version");
                nv->channel = mp_int(mp_at(result, 0));
                int major = (int)mp_int(mp_map_get(ver, "major"));
                int minor = (int)mp_int(mp_map_get(ver, "minor"));
                int patch = (int)mp_int(mp_map_get(ver, "patch"));
                version = ver ? NVIM_VERSION(major, minor, patch)
                              : 1; /* no version map: ancient, too old */
                done = true;
                if (pos < len) {
                    nv->early = SDL_malloc(len - pos);
                    if (nv->early) {
                        SDL_memcpy(nv->early, buf + pos, len - pos);
                        nv->early_len = len - pos;
                    }
                }
            }
            mp_msg_free(&msg);
        }
        if (!done && pos) {
            SDL_memmove(buf, buf + pos, len - pos);
            len -= pos;
        }
    }
    SDL_free(buf);
    return version;
}

static int SDLCALL start_thread_main(void *userdata)
{
    Nvim *nv = userdata;
    TIMING_THREAD("nvim");

    nv->config_path = install_config();
    TIMING_MARK("write Neovim config");
    if (!nv->config_path) {
        SDL_asprintf(&nv->error, "Cannot write Neovim config: %s", SDL_GetError());
        return -1;
    }

    const char *args[6];
    int n = 0;
    args[n++] = "nvim";
    args[n++] = "--embed";
    args[n++] = "-u";
    args[n++] = nv->config_path;
    if (start_file) args[n++] = start_file;
    args[n] = NULL;

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true); /* no console */
    nv->process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    TIMING_MARK("spawn nvim --embed");

    if (!nv->process) {
        SDL_asprintf(&nv->error, "Cannot start nvim (is it on PATH?): %s", SDL_GetError());
        return -1;
    }
    nv->in = SDL_GetProcessInput(nv->process);
    nv->out = SDL_GetProcessOutput(nv->process);
    make_blocking(nv->in);
    make_blocking(nv->out);

    nv->version = check_api_version(nv);
    TIMING_MARK("Neovim version check");
    if (nv->version > 0) SDL_SetAtomicInt(&path_version, nv->version);
    if (nv->version < NVIM_MIN_VERSION) {
        if (nv->version > 0) {
            nv->too_old = true;
            char msg[96];
            nvim_version_error(msg, sizeof msg, nv->version);
            nv->error = SDL_strdup(msg);
        } else {
            nv->error = SDL_strdup("Neovim did not answer");
        }
        SDL_KillProcess(nv->process, true); /* no need to wait for it */
        SDL_DestroyProcess(nv->process);
        nv->process = NULL;
        nv->in = nv->out = NULL;
        SDL_free(nv->early);
        nv->early = NULL;
        nv->early_len = 0;
        return -1;
    }
    return 0;
}

int nvim_path_version(void)
{
    int known = SDL_GetAtomicInt(&path_version);
    if (known) return known;

    const char *args[] = { "nvim", "--version", NULL };
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true); /* no console */
    SDL_Process *proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);

    int version = -1;
    if (proc) {
        /* First line: "NVIM v0.12.6" (dev builds: "NVIM v0.13.0-dev-123+g..."). */
        char *out = SDL_ReadProcess(proc, NULL, NULL);
        const char *v = out ? SDL_strstr(out, "NVIM v") : NULL;
        if (v) {
            char *end;
            long major = SDL_strtol(v + 6, &end, 10);
            long minor = *end == '.' ? SDL_strtol(end + 1, &end, 10) : 0;
            long patch = *end == '.' ? SDL_strtol(end + 1, &end, 10) : 0;
            version = NVIM_VERSION((int)major, (int)minor, (int)patch);
            if (version == 0) version = 1;
        }
        SDL_free(out);
        SDL_DestroyProcess(proc);
    }
    SDL_SetAtomicInt(&path_version, version);
    return version;
}

void nvim_start_async(Nvim *nv, const char *file, Uint32 wake_event)
{
    SDL_zerop(nv);
    nv->wake_event = wake_event;
    nv->next_msgid = 1;
    start_file = file ? SDL_strdup(file) : NULL;
    start_thread = SDL_CreateThread(start_thread_main, "mdv-nvim", nv);
    if (!start_thread) start_thread_main(nv);
}

bool nvim_wait_started(Nvim *nv)
{
    if (start_thread) {
        SDL_WaitThread(start_thread, NULL);
        start_thread = NULL;
    }
    SDL_free(start_file);
    start_file = NULL;
    return nv->process != NULL;
}

/* ------------------------------------------------------------- reader -- */

static void wake(Nvim *nv)
{
    if (!nv->wake_event) return;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = nv->wake_event;
    SDL_PushEvent(&ev);
}

/* One read of whatever is available. SDL_ReadIO is avoided on purpose: on
 * POSIX it follows a short read with a second read() to rule out EOF, which
 * on a blocking pipe waits for nvim's *next* output, so the tail of every
 * burst (a response, the last redraw) arrived late. Returns bytes read,
 * 0 when nothing is ready, -1 on EOF or error. */
static long long read_some(SDL_IOStream *io, char *dst, size_t size)
{
    SDL_PropertiesID props = SDL_GetIOProperties(io);
#ifdef _WIN32
    HANDLE h = SDL_GetPointerProperty(props, SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER, NULL);
    if (h) {
        DWORD got = 0;
        if (!ReadFile(h, dst, (DWORD)SDL_min(size, 1u << 30), &got, NULL)) {
            return GetLastError() == ERROR_NO_DATA ? 0 : -1;
        }
        return got > 0 ? (long long)got : -1;
    }
#else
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
#endif
    size_t got = SDL_ReadIO(io, dst, size);
    if (got > 0) return (long long)got;
    return SDL_GetIOStatus(io) == SDL_IO_STATUS_NOT_READY ? 0 : -1;
}

static int SDLCALL reader_main(void *userdata)
{
    Nvim *nv = userdata;
    size_t cap = 1 << 16, len = 0;
    char *buf = SDL_malloc(cap);
    /* Bytes that came after the version check's reply, decoded first. */
    size_t early = nv->early_len;
    if (early) {
        while (cap < early + 16384) cap *= 2;
        buf = SDL_realloc(buf, cap);
        SDL_memcpy(buf, nv->early, early);
        SDL_free(nv->early);
        nv->early = NULL;
        nv->early_len = 0;
    }

    for (;;) {
        if (cap - len < 16384) {
            cap *= 2;
            buf = SDL_realloc(buf, cap);
        }
        if (early) {
            len = early;
            early = 0;
        } else {
            long long got = read_some(nv->out, buf + len, cap - len);
            if (got == 0) { SDL_Delay(2); continue; } /* not ready (non-blocking fallback) */
            if (got < 0) break; /* EOF or error: nvim is gone */
            len += (size_t)got;
        }

        size_t pos = 0;
        bool queued = false;
        for (;;) {
            MpMsg msg;
            size_t used = mp_decode(buf + pos, len - pos, &msg);
            if (used == 0) break;
            if (used == SIZE_MAX) { len = pos = 0; break; } /* resync: drop */
            pos += used;
            SDL_LockMutex(nv->lock);
            if (nv->queue_len == nv->queue_cap) {
                nv->queue_cap = nv->queue_cap ? nv->queue_cap * 2 : 64;
                nv->queue = SDL_realloc(nv->queue, sizeof(MpMsg) * (size_t)nv->queue_cap);
            }
            nv->queue[nv->queue_len++] = msg;
            SDL_UnlockMutex(nv->lock);
            queued = true;
        }
        if (pos) {
            SDL_memmove(buf, buf + pos, len - pos);
            len -= pos;
        }
        if (queued) wake(nv);
    }
    SDL_free(buf);
    SDL_SetAtomicInt(&nv->exited, 1);
    wake(nv);
    return 0;
}

/* ---------------------------------------------------------------- rpc -- */

static void send(Nvim *nv, MpBuf *b)
{
    if (nv->in && b->len) SDL_WriteIO(nv->in, b->data, b->len);
    mp_buf_free(b);
}

/* Starts a notification [2, method, params]; caller writes params array. */
static void begin_notify(MpBuf *b, const char *method, uint32_t nparams)
{
    mp_w_array(b, 3);
    mp_w_int(b, 2);
    mp_w_cstr(b, method);
    mp_w_array(b, nparams);
}

static uint32_t begin_request(Nvim *nv, MpBuf *b, const char *method, uint32_t nparams)
{
    uint32_t id = nv->next_msgid++;
    mp_w_array(b, 4);
    mp_w_int(b, 0);
    mp_w_int(b, id);
    mp_w_cstr(b, method);
    mp_w_array(b, nparams);
    return id;
}

static void exec_lua_notify(Nvim *nv, const char *code, const char *arg)
{
    MpBuf b = {0};
    begin_notify(&b, "nvim_exec_lua", 2);
    mp_w_cstr(&b, code);
    if (arg) { mp_w_array(&b, 1); mp_w_cstr(&b, arg); }
    else mp_w_array(&b, 0);
    send(nv, &b);
}

/* Lua run once after attaching: tell mdv when the buffer text changes and
 * where the window is scrolled, for the live preview and scroll sync. */
static const char attach_lua[] =
    "local ch = ...\n"
    "vim.g.mdv_channel = ch\n"
    "local g = vim.api.nvim_create_augroup('mdv_ui', { clear = true })\n"
    "vim.api.nvim_create_autocmd({ 'TextChanged', 'TextChangedI', 'TextChangedP', 'BufWinEnter', 'BufWritePost' }, {\n"
    "  group = g, callback = function() vim.rpcnotify(ch, 'mdv_changed') end })\n"
    "local last = ''\n"
    "vim.api.nvim_create_autocmd({ 'CursorMoved', 'CursorMovedI', 'WinScrolled', 'BufWinEnter' }, {\n"
    "  group = g, callback = function()\n"
    "    local top, bot = vim.fn.line('w0'), vim.fn.line('w$')\n"
    "    local at_end = top > 1 and bot >= vim.api.nvim_buf_line_count(0)\n"
    "    local key = top .. (at_end and 'e' or '')\n"
    "    if key ~= last then last = key; vim.rpcnotify(ch, 'mdv_scroll', top, at_end) end\n"
    "  end })\n";

bool nvim_attach(Nvim *nv, int cols, int rows)
{
    if (!nv->process || nv->attached) return nv->attached;
    nv->lock = SDL_CreateMutex();
    nv->reader = SDL_CreateThread(reader_main, "mdv-nvim-rpc", nv);
    if (!nv->reader) return false;

    MpBuf b = {0};
    begin_notify(&b, "nvim_ui_attach", 3);
    mp_w_int(&b, SDL_max(cols, 1));
    mp_w_int(&b, SDL_max(rows, 1));
    mp_w_map(&b, 2);
    mp_w_cstr(&b, "rgb");          mp_w_bool(&b, true);
    mp_w_cstr(&b, "ext_linegrid"); mp_w_bool(&b, true);
    send(nv, &b);

    /* The autocmds need mdv's channel id, known from the version check. */
    begin_notify(&b, "nvim_exec_lua", 2);
    mp_w_cstr(&b, attach_lua);
    mp_w_array(&b, 1);
    mp_w_int(&b, nv->channel);
    send(nv, &b);
    nv->attached = true;
    return true;
}

void nvim_resize(Nvim *nv, int cols, int rows)
{
    if (!nv->attached) return;
    MpBuf b = {0};
    begin_notify(&b, "nvim_ui_try_resize", 2);
    mp_w_int(&b, SDL_max(cols, 1));
    mp_w_int(&b, SDL_max(rows, 1));
    send(nv, &b);
}

void nvim_input(Nvim *nv, const char *keys)
{
    if (!nv->attached || !keys || !*keys) return;
    MpBuf b = {0};
    begin_notify(&b, "nvim_input", 1);
    mp_w_cstr(&b, keys);
    send(nv, &b);
}

void nvim_input_mouse(Nvim *nv, const char *button, const char *action,
                      const char *mods, int row, int col)
{
    if (!nv->attached) return;
    MpBuf b = {0};
    begin_notify(&b, "nvim_input_mouse", 6);
    mp_w_cstr(&b, button);
    mp_w_cstr(&b, action);
    mp_w_cstr(&b, mods);
    mp_w_int(&b, 0); /* grid 0 = global grid (no ext_multigrid) */
    mp_w_int(&b, row);
    mp_w_int(&b, col);
    send(nv, &b);
}

void nvim_edit_file(Nvim *nv, const char *path)
{
    exec_lua_notify(nv, "vim.cmd.edit(vim.fn.fnameescape(...))", path);
}

void nvim_forget_file(Nvim *nv, const char *path)
{
    if (!nv->attached) return;
    exec_lua_notify(nv,
        "local want = vim.fs.normalize(vim.fn.fnamemodify(..., ':p'))\n"
        "local win = vim.fn.has('win32') == 1\n"
        "if win then want = want:lower() end\n"
        "for _, b in ipairs(vim.api.nvim_list_bufs()) do\n"
        "  local name = vim.api.nvim_buf_get_name(b)\n"
        "  if name ~= '' then\n"
        "    name = vim.fs.normalize(name)\n"
        "    if win then name = name:lower() end\n"
        "    if name == want and b ~= vim.api.nvim_get_current_buf() and not vim.bo[b].modified then\n"
        "      pcall(vim.api.nvim_buf_delete, b, {})\n"
        "    end\n"
        "  end\n"
        "end\n",
        path);
}

void nvim_reload(Nvim *nv)
{
    if (!nv->attached) return;
    /* Re-reads the file unless that would throw away unsaved edits; the
     * answer comes back as an mdv_notice for a toast. */
    exec_lua_notify(nv,
        "local ch = vim.g.mdv_channel\n"
        "local function say(m) if ch then vim.rpcnotify(ch, 'mdv_notice', m) end end\n"
        "if vim.api.nvim_buf_get_name(0) == '' then return say('No file to reload') end\n"
        "if vim.bo.modified then return say('Not reloaded: the editor has unsaved changes') end\n"
        "local view = vim.fn.winsaveview()\n"
        "local ok, err = pcall(vim.cmd, 'silent edit')\n"
        "vim.fn.winrestview(view)\n"
        "if ch then vim.rpcnotify(ch, 'mdv_changed') end\n"
        "say(ok and ('Reloaded ' .. vim.fn.expand('%:t')) or ('Reload failed: ' .. tostring(err)))\n",
        NULL);
}

void nvim_checktime(Nvim *nv)
{
    if (!nv->attached) return;
    /* The file changed on disk: Neovim re-reads it (autoread) unless the
     * buffer has unsaved edits, which are never thrown away. */
    exec_lua_notify(nv,
        "if vim.api.nvim_buf_get_name(0) ~= '' and not vim.bo.modified then\n"
        "  pcall(vim.cmd, 'silent! checktime')\n"
        "  if vim.g.mdv_channel then vim.rpcnotify(vim.g.mdv_channel, 'mdv_changed') end\n"
        "end\n",
        NULL);
}

void nvim_scroll_to_line(Nvim *nv, int line)
{
    if (!nv->attached) return;
    char arg[16];
    SDL_snprintf(arg, sizeof arg, "%d", line);
    /* Moves the cursor only when it would end up off screen, then sets the
     * top line, like scrolling with the mouse wheel. */
    exec_lua_notify(nv,
        "local l = tonumber(...)\n"
        "local w = vim.api.nvim_get_current_win()\n"
        "local n = vim.api.nvim_buf_line_count(0)\n"
        "if l <= 0 then\n" /* the preview is at its end: show the end of the file */
        "  vim.api.nvim_win_set_cursor(w, { n, 0 })\n"
        "  vim.fn.winrestview({ topline = math.max(1, n - vim.api.nvim_win_get_height(w) + 1) })\n"
        "  return\n"
        "end\n"
        "l = math.max(1, math.min(l, n))\n"
        "local h = vim.api.nvim_win_get_height(w)\n"
        "local so = math.min(vim.wo[w].scrolloff, math.floor((h - 1) / 2))\n"
        "local c = vim.api.nvim_win_get_cursor(w)[1]\n"
        "local lo, hi = l + so, l + h - 1 - so\n"
        "if c < lo or c > hi then\n"
        "  vim.api.nvim_win_set_cursor(w, { math.min(lo, n), 0 })\n"
        "end\n"
        "vim.fn.winrestview({ topline = l })", arg);
}

void nvim_request_quit(Nvim *nv)
{
    /* Leaves any mode first; with unsaved changes nvim refuses and says so. */
    nvim_input(nv, "<C-\\><C-n>:qa<CR>");
}

void nvim_request_text(Nvim *nv)
{
    if (!nv->attached) return;
    if (nv->text_request) { nv->text_dirty_again = true; return; }
    MpBuf b = {0};
    nv->text_request = begin_request(nv, &b, "nvim_exec_lua", 2);
    mp_w_cstr(&b, "return { vim.api.nvim_buf_get_name(0), "
                  "table.concat(vim.api.nvim_buf_get_lines(0, 0, -1, false), '\\n') }");
    mp_w_array(&b, 0);
    send(nv, &b);
    nv->text_changed = false;
}

/* ------------------------------------------------------------- redraw -- */

const NvHl *nvim_hl(const Nvim *nv, int id)
{
    static const NvHl none = {0};
    if (id <= 0 || id >= nv->hl_count) return &none;
    return &nv->hls[id];
}

static NvCell *cell(Nvim *nv, int row, int col)
{
    return &nv->cells[(size_t)row * (size_t)nv->cols + (size_t)col];
}

static void grid_resize(Nvim *nv, int cols, int rows)
{
    if (cols == nv->cols && rows == nv->rows) return;
    NvCell *cells = SDL_calloc((size_t)cols * (size_t)rows, sizeof(NvCell));
    for (int r = 0; r < rows && r < nv->rows; ++r) {
        for (int c = 0; c < cols && c < nv->cols; ++c) {
            cells[(size_t)r * (size_t)cols + (size_t)c] = *cell(nv, r, c);
        }
    }
    for (size_t i = 0; i < (size_t)cols * (size_t)rows; ++i) {
        if (cells[i].len == 0 && cells[i].text[0] == 0 && cells[i].hl == 0) {
            cells[i].text[0] = ' ';
            cells[i].len = 1;
        }
    }
    SDL_free(nv->cells);
    SDL_free(nv->row_dirty);
    nv->cells = cells;
    nv->cols = cols;
    nv->rows = rows;
    nv->row_dirty = SDL_calloc((size_t)rows, sizeof(bool));
    for (int r = 0; r < rows; ++r) nv->row_dirty[r] = true;
}

static void grid_clear(Nvim *nv)
{
    for (int r = 0; r < nv->rows; ++r) {
        for (int c = 0; c < nv->cols; ++c) {
            NvCell *x = cell(nv, r, c);
            x->text[0] = ' ';
            x->text[1] = 0;
            x->len = 1;
            x->hl = 0;
        }
        nv->row_dirty[r] = true;
    }
}

static void grid_line(Nvim *nv, const MpObj *a)
{
    int row = (int)mp_int(mp_at(a, 1));
    int col = (int)mp_int(mp_at(a, 2));
    const MpObj *cells = mp_at(a, 3);
    if (row < 0 || row >= nv->rows || !cells) return;
    int hl = 0;
    for (uint32_t i = 0; i < cells->len; ++i) {
        const MpObj *c = mp_at(cells, i);
        const MpObj *text = mp_at(c, 0);
        if (c && c->len >= 2) hl = (int)mp_int(mp_at(c, 1));
        int repeat = c && c->len >= 3 ? (int)mp_int(mp_at(c, 2)) : 1;
        for (int k = 0; k < repeat && col < nv->cols; ++k, ++col) {
            NvCell *x = cell(nv, row, col);
            size_t n = text && text->type == MP_STR ? text->len : 0;
            if (n >= sizeof(x->text)) n = sizeof(x->text) - 1;
            if (n) SDL_memcpy(x->text, text->v.s, n);
            x->text[n] = 0;
            x->len = (uint8_t)n;
            x->hl = hl;
        }
    }
    nv->row_dirty[row] = true;
}

static void grid_scroll(Nvim *nv, const MpObj *a)
{
    int top = (int)mp_int(mp_at(a, 1)), bot = (int)mp_int(mp_at(a, 2));
    int left = (int)mp_int(mp_at(a, 3)), right = (int)mp_int(mp_at(a, 4));
    int rows = (int)mp_int(mp_at(a, 5));
    if (top < 0 || bot > nv->rows || left < 0 || right > nv->cols || rows == 0) return;
    size_t width = (size_t)(right - left) * sizeof(NvCell);
    if (rows > 0) {
        for (int r = top; r < bot - rows; ++r) {
            SDL_memcpy(cell(nv, r, left), cell(nv, r + rows, left), width);
            nv->row_dirty[r] = true;
        }
    } else {
        for (int r = bot - 1; r >= top - rows; --r) {
            SDL_memcpy(cell(nv, r, left), cell(nv, r + rows, left), width);
            nv->row_dirty[r] = true;
        }
    }
}

static void hl_define(Nvim *nv, const MpObj *a)
{
    int id = (int)mp_int(mp_at(a, 0));
    const MpObj *attrs = mp_at(a, 1);
    if (id <= 0 || id > 1 << 20) return;
    if (id >= nv->hl_count) {
        int n = SDL_max(id + 1, nv->hl_count * 2);
        nv->hls = SDL_realloc(nv->hls, sizeof(NvHl) * (size_t)n);
        SDL_memset(nv->hls + nv->hl_count, 0, sizeof(NvHl) * (size_t)(n - nv->hl_count));
        nv->hl_count = n;
    }
    NvHl *h = &nv->hls[id];
    SDL_zerop(h);
    const MpObj *v;
    if ((v = mp_map_get(attrs, "foreground"))) { h->fg = (uint32_t)mp_int(v); h->has_fg = true; }
    if ((v = mp_map_get(attrs, "background"))) { h->bg = (uint32_t)mp_int(v); h->has_bg = true; }
    if ((v = mp_map_get(attrs, "special")))    { h->sp = (uint32_t)mp_int(v); h->has_sp = true; }
    h->bold = mp_int(mp_map_get(attrs, "bold")) != 0;
    h->italic = mp_int(mp_map_get(attrs, "italic")) != 0;
    h->underline = mp_int(mp_map_get(attrs, "underline")) != 0;
    h->undercurl = mp_int(mp_map_get(attrs, "undercurl")) != 0;
    h->strikethrough = mp_int(mp_map_get(attrs, "strikethrough")) != 0;
    h->reverse = mp_int(mp_map_get(attrs, "reverse")) != 0;
    nv->colors_changed = true;
}

static void mode_info_set(Nvim *nv, const MpObj *a)
{
    const MpObj *list = mp_at(a, 1);
    nv->mode_count = 0;
    for (uint32_t i = 0; list && i < list->len && i < 32; ++i) {
        const MpObj *m = mp_at(list, i);
        NvModeInfo *mi = &nv->modes[nv->mode_count++];
        const MpObj *shape = mp_map_get(m, "cursor_shape");
        mi->shape = mp_str_eq(shape, "vertical") ? NV_CURSOR_VERTICAL
                  : mp_str_eq(shape, "horizontal") ? NV_CURSOR_HORIZONTAL : NV_CURSOR_BLOCK;
        const MpObj *pct = mp_map_get(m, "cell_percentage");
        mi->percentage = pct ? (int)mp_int(pct) : 100;
        mi->attr_id = (int)mp_int(mp_map_get(m, "attr_id"));
    }
}

static void handle_redraw(Nvim *nv, const MpObj *events)
{
    for (uint32_t i = 0; events && i < events->len; ++i) {
        const MpObj *ev = mp_at(events, i);
        const MpObj *name = mp_at(ev, 0);
        if (!name) continue;
        for (uint32_t k = 1; k < ev->len; ++k) {
            const MpObj *a = mp_at(ev, k);
            if (mp_str_eq(name, "grid_line")) grid_line(nv, a);
            else if (mp_str_eq(name, "grid_scroll")) grid_scroll(nv, a);
            else if (mp_str_eq(name, "grid_cursor_goto")) {
                int r = (int)mp_int(mp_at(a, 1)), c = (int)mp_int(mp_at(a, 2));
                if (nv->cursor_row < nv->rows) nv->row_dirty[nv->cursor_row] = true;
                nv->cursor_row = r;
                nv->cursor_col = c;
                if (r >= 0 && r < nv->rows) nv->row_dirty[r] = true;
            } else if (mp_str_eq(name, "grid_clear")) grid_clear(nv);
            else if (mp_str_eq(name, "grid_resize")) {
                grid_resize(nv, (int)mp_int(mp_at(a, 1)), (int)mp_int(mp_at(a, 2)));
            } else if (mp_str_eq(name, "hl_attr_define")) hl_define(nv, a);
            else if (mp_str_eq(name, "default_colors_set")) {
                nv->def_fg = (uint32_t)mp_int(mp_at(a, 0));
                nv->def_bg = (uint32_t)mp_int(mp_at(a, 1));
                nv->def_sp = (uint32_t)mp_int(mp_at(a, 2));
                nv->colors_changed = true;
                for (int r = 0; r < nv->rows; ++r) nv->row_dirty[r] = true;
            } else if (mp_str_eq(name, "mode_info_set")) mode_info_set(nv, a);
            else if (mp_str_eq(name, "mode_change")) {
                nv->mode_idx = (int)mp_int(mp_at(a, 1));
                if (nv->cursor_row < nv->rows) nv->row_dirty[nv->cursor_row] = true;
            } else if (mp_str_eq(name, "busy_start")) nv->busy = true;
            else if (mp_str_eq(name, "busy_stop")) nv->busy = false;
            else if (mp_str_eq(name, "flush")) nv->flushed = true;
        }
        if (mp_str_eq(name, "flush") && ev->len == 1) nv->flushed = true;
    }
}

static void handle_response(Nvim *nv, const MpObj *msg)
{
    uint32_t id = (uint32_t)mp_int(mp_at(msg, 1));
    const MpObj *err = mp_at(msg, 2);
    const MpObj *result = mp_at(msg, 3);
    if (id != nv->text_request) return;
    nv->text_request = 0;
    if (err && err->type != MP_NIL) return;
    const MpObj *name = mp_at(result, 0);
    const MpObj *text = mp_at(result, 1);
    SDL_free(nv->buf_name);
    SDL_free(nv->buf_text);
    nv->buf_name = name && name->type == MP_STR ? SDL_strndup(name->v.s, name->len) : SDL_strdup("");
    if (text && text->type == MP_STR) {
        nv->buf_text = SDL_strndup(text->v.s, text->len);
        nv->buf_text_len = text->len;
    } else {
        nv->buf_text = SDL_strdup("");
        nv->buf_text_len = 0;
    }
    nv->buf_ready = true;
    if (nv->text_dirty_again) {
        nv->text_dirty_again = false;
        nv->text_changed = true;
    }
}

bool nvim_process(Nvim *nv)
{
    if (!nv->lock) return false;
    SDL_LockMutex(nv->lock);
    MpMsg *queue = nv->queue;
    int count = nv->queue_len;
    nv->queue = NULL;
    nv->queue_len = nv->queue_cap = 0;
    SDL_UnlockMutex(nv->lock);

    bool changed = false;
    for (int i = 0; i < count; ++i) {
        const MpObj *m = &queue[i].root;
        int64_t type = mp_int(mp_at(m, 0));
        if (type == 2) {
            const MpObj *method = mp_at(m, 1);
            if (mp_str_eq(method, "redraw")) {
                handle_redraw(nv, mp_at(m, 2));
                changed = true;
            } else if (mp_str_eq(method, "mdv_changed")) {
                nv->text_changed = true;
                changed = true;
            } else if (mp_str_eq(method, "mdv_notice")) {
                const MpObj *msg = mp_at(mp_at(m, 2), 0);
                if (msg && msg->type == MP_STR) {
                    size_t n = SDL_min(msg->len, sizeof nv->notice - 1);
                    SDL_memcpy(nv->notice, msg->v.s, n);
                    nv->notice[n] = 0;
                    changed = true;
                }
            } else if (mp_str_eq(method, "mdv_scroll")) {
                const MpObj *args = mp_at(m, 2);
                const MpObj *end = mp_at(args, 1);
                nv->top_line = (int)mp_int(mp_at(args, 0));
                nv->at_end = end && end->type == MP_BOOL && end->v.b;
                nv->scrolled = true;
                changed = true;
            }
        } else if (type == 1) {
            handle_response(nv, m);
            changed = true;
        }
        mp_msg_free(&queue[i]);
    }
    SDL_free(queue);
    return changed;
}

bool nvim_has_exited(Nvim *nv)
{
    return SDL_GetAtomicInt(&nv->exited) != 0;
}

void nvim_stop(Nvim *nv)
{
    nvim_wait_started(nv);
    if (nv->process) {
        /* The pipes are owned by the process object and closed with it. */
        SDL_KillProcess(nv->process, false);
        SDL_WaitProcess(nv->process, true, NULL);
        if (nv->reader) SDL_WaitThread(nv->reader, NULL);
        SDL_DestroyProcess(nv->process);
    }
    if (nv->lock) {
        for (int i = 0; i < nv->queue_len; ++i) mp_msg_free(&nv->queue[i]);
        SDL_free(nv->queue);
        SDL_DestroyMutex(nv->lock);
    }
    SDL_free(nv->cells);
    SDL_free(nv->row_dirty);
    SDL_free(nv->hls);
    SDL_free(nv->buf_name);
    SDL_free(nv->buf_text);
    SDL_free(nv->config_path);
    SDL_free(nv->error);
    SDL_free(nv->early);
    SDL_zerop(nv);
}
