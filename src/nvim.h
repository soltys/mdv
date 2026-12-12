#ifndef MDV_NVIM_H
#define MDV_NVIM_H

#include <stdbool.h>
#include <stdint.h>
#include <SDL3/SDL.h>
#include "msgpack.h"

/* The editor pane's Neovim: `nvim --embed -u <config> [file]`, driven over
 * msgpack-RPC on its stdin/stdout as an external UI (ext_linegrid).
 *
 * The config is nvim/init.lua from the repo, embedded in mdv.exe and written
 * to <SDL pref path>/init.lua (only when its content changed). With --embed
 * Neovim waits for a UI to attach before sourcing the config, so the process
 * is started on demand, the first time the editor is shown. */

/* The embedded config (nvim/init.lua) installs its plugins with vim.pack,
 * which Neovim has built in since 0.12. An older nvim is not used. */
#define NVIM_MIN_MAJOR 0
#define NVIM_MIN_MINOR 12
#define NVIM_VERSION(major, minor, patch) \
    ((((major) & 0xFF) << 16) | (((minor) & 0xFF) << 8) | ((patch) & 0xFF))
#define NVIM_MIN_VERSION NVIM_VERSION(NVIM_MIN_MAJOR, NVIM_MIN_MINOR, 0)

typedef struct NvCell {
    char text[28];      /* UTF-8 grapheme; "" = right half of a wide char */
    uint8_t len;
    int hl;
} NvCell;

typedef struct NvHl {
    uint32_t fg, bg, sp;
    bool has_fg, has_bg, has_sp;
    bool bold, italic, underline, undercurl, strikethrough, reverse;
} NvHl;

enum { NV_CURSOR_BLOCK, NV_CURSOR_VERTICAL, NV_CURSOR_HORIZONTAL };

typedef struct NvModeInfo {
    int shape;
    int percentage;
    int attr_id;
} NvModeInfo;

typedef struct Nvim {
    /* process */
    SDL_Process *process;
    SDL_IOStream *in;
    SDL_IOStream *out;
    char *config_path;
    char *error;
    int version;             /* NVIM_VERSION() of the running nvim, 0 unknown */
    bool too_old;            /* nvim answered but is older than NVIM_MIN_VERSION */
    char *early;             /* bytes read past the version check's reply */
    size_t early_len;

    /* reader thread -> main thread queue */
    SDL_Thread *reader;
    SDL_Mutex *lock;
    MpMsg *queue;
    int queue_len, queue_cap;
    SDL_AtomicInt exited;
    Uint32 wake_event;

    /* UI state, main thread only */
    bool attached;
    int rows, cols;
    NvCell *cells;
    bool *row_dirty;
    int cursor_row, cursor_col;
    NvHl *hls;
    int hl_count;
    uint32_t def_fg, def_bg, def_sp;
    NvModeInfo modes[32];
    int mode_count, mode_idx;
    bool busy;
    bool flushed;        /* a complete frame is ready to draw */
    bool colors_changed;

    /* RPC */
    uint32_t next_msgid;
    int64_t channel;         /* mdv's channel id, from the version check */
    uint32_t text_request;   /* msgid of the pending buffer-text request */
    bool text_changed;       /* mdv_changed seen, not yet requested */
    bool text_dirty_again;   /* changed again while a request was in flight */
    char *buf_name;          /* result of the last text request */
    char *buf_text;
    size_t buf_text_len;
    bool buf_ready;
    int top_line;            /* first visible buffer line (1-based), mdv_scroll */
    bool at_end;             /* the last buffer line is on screen (and not the first) */
    bool scrolled;
    char notice[128];        /* mdv_notice text for a toast, "" when none */
} Nvim;

/* Starts the process on a background thread. `file` may be NULL. Before
 * mdv attaches, the thread asks nvim for its version; one older than
 * NVIM_MIN_VERSION is stopped again (error set, too_old true). */
void nvim_start_async(Nvim *nv, const char *file, Uint32 wake_event);

/* Waits for the background start to finish; true if nvim is running. */
bool nvim_wait_started(Nvim *nv);

/* Attaches mdv as Neovim's UI with the given grid size. */
bool nvim_attach(Nvim *nv, int cols, int rows);

/* Applies queued messages from Neovim. Returns true when anything that
 * affects drawing or the preview happened. Main thread only. */
bool nvim_process(Nvim *nv);

bool nvim_has_exited(Nvim *nv);

void nvim_resize(Nvim *nv, int cols, int rows);
void nvim_input(Nvim *nv, const char *keys);
void nvim_input_mouse(Nvim *nv, const char *button, const char *action,
                      const char *mods, int row, int col);
void nvim_edit_file(Nvim *nv, const char *path);
/* A tab with this file was closed: Neovim drops its buffer, unless it has
 * unsaved changes or is on screen. */
void nvim_forget_file(Nvim *nv, const char *path);
/* F5: re-reads the buffer's file unless it has unsaved changes. */
void nvim_reload(Nvim *nv);
/* The open file changed on disk: re-read it if the buffer has no unsaved
 * edits (auto-reload). */
void nvim_checktime(Nvim *nv);
/* Scrolls the editor so `line` (1-based) is at the top (viewer -> editor
 * sync); 0 shows the end of the file. */
void nvim_scroll_to_line(Nvim *nv, int line);
void nvim_request_quit(Nvim *nv);
/* Requests buffer name + text; the answer sets buf_ready. */
void nvim_request_text(Nvim *nv);

/* The version of `nvim` on PATH (NVIM_VERSION), or -1 when it is not
 * there. Known for free once the editor's Neovim has started; otherwise
 * runs `nvim --version` once (blocking, a few tens of ms) and remembers. */
int nvim_path_version(void);

/* "Neovim 0.12 or newer is required (found 0.10.4)". */
void nvim_version_error(char *dst, size_t size, int version);

const NvHl *nvim_hl(const Nvim *nv, int id);

void nvim_stop(Nvim *nv);

#endif
