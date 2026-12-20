#ifndef MDV_LOADER_H
#define MDV_LOADER_H

/* Reading and parsing documents on worker threads, and handing them to
 * the main thread:
 *   font thread     TTF_Init, FreeType/HarfBuzz, the first fonts (startup)
 *   loader thread   one per file read: read, tree-sitter parse, blocks;
 *                   a new page is handed over before its code is coloured,
 *                   then the same thread highlights the code and the main
 *                   loop applies the colours (loader_apply_colours)
 *   preload thread  after the first page is up: the other command-line
 *                   files, one after the other, for their tabs
 *   parse thread    the editor's text (live preview), at most one at a time
 * Finished documents go on a lock-free list; the main loop takes them with
 * loader_take_documents() and gives each to the tab it was read for. */

#include <SDL3/SDL.h>
#include <stdbool.h>
#include "document.h"

typedef struct Tab Tab;

typedef struct Loader {
    SDL_Thread *font_thread;
    bool start_serif;          /* the font thread opens Source Serif 4 first */
    /* Documents finished by worker threads, not yet taken by the main
     * thread: a list through Document.next_loaded, newest first, pushed
     * and taken atomically. */
    void *loaded;
    SDL_AtomicInt pending;     /* reads and parses not finished yet */
    SDL_AtomicInt colouring;   /* code highlighting still running */
    /* Live preview: at most one parse of editor text in flight; the
     * newest text waits here meanwhile. */
    bool parsing;
    char *queued_name, *queued_text;
    size_t queued_len;
} Loader;

/* Starts loading the fonts (the font thread). */
void loader_start_fonts(bool serif);
/* Waits for the font thread; true when the fonts loaded. */
bool loader_wait_fonts(void);
/* True when the font thread is done (no wait). */
bool loader_fonts_ready(void);

/* Reads tab t's file on a worker thread. */
void loader_load_tab(Tab *t);
/* Starts parsing editor text, or queues it if a parse is running. Takes
 * name and text (SDL_malloc). */
void loader_parse_preview(char *name, char *text, size_t len);
/* After the first page is up: the files of the other tabs, read one after
 * the other in the background. */
void loader_preload_tabs(void);
/* Main thread: takes the finished documents and gives each to its tab. */
void loader_take_documents(void);
/* Puts doc on screen in the tab on screen (keeps the scroll position for
 * the same file, follows the editor, outline, title, file watch). */
void loader_show_document(Document *doc);
/* Frees cached images that no open tab's document uses. */
void loader_sweep_images(void);
/* Main thread: once the page on screen has its code colours, applies them
 * and lays it out again. */
void loader_apply_colours(void);
/* Nothing is being read or waiting to be taken. */
bool loader_idle(void);
/* Code colours are still coming for a document (or the one on screen). */
bool loader_colours_pending(void);
/* At exit: frees documents nobody took. */
void loader_shutdown(void);

#endif
