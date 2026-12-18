#ifndef MDV_EDITPANE_H
#define MDV_EDITPANE_H

/* The editor pane: Neovim (nvim.c, drawn by editor.c) or, without Neovim
 * or with --notepad, the Notepad pane (notepad.c). Starting it, feeding it
 * keys and mouse, its text to the preview, and scroll sync both ways. */

#include <SDL3/SDL.h>
#include <stdbool.h>

/* Launches Neovim (spawned on a thread; editpane_ensure_nvim waits). */
void editpane_begin_nvim(const char *file);
/* Neovim is running, starting it if needed. */
bool editpane_ensure_nvim(void);
/* The Notepad pane is there, creating it if needed. */
bool editpane_ensure_notepad(void);
/* Neovim was asked to edit path: until its buffer text for that file
 * arrives, texts for other files are from before and are dropped. */
void editpane_nvim_edit(const char *path);
/* Reads what Neovim sent (redraws, buffer text, notices, scrolling). */
void editpane_pump_nvim(void);
/* The preview follows the editor's top line. */
void editpane_follow(void);
/* Keys and text typed into Neovim. */
void editpane_key(const SDL_KeyboardEvent *k);
void editpane_text(const char *text);
/* A mouse button / wheel / drag at window pixel (x, y). */
void editpane_mouse(const char *button, const char *action, float x, float y);
/* Once per batch of events: the Notepad pane's place, file and focus. */
void editpane_sync_notepad(void);
/* The Notepad pane's text -> the preview. */
void editpane_notepad_preview(void);
/* What the Notepad pane reported (focus, new text, scrolling). */
void editpane_notepad_events(void);
/* Ctrl+S in the Notepad pane. */
void editpane_notepad_save(void);
/* Viewer -> editor scroll sync, once per batch of input events. */
void editpane_sync_to_viewer(void);
/* The editor's file has unsaved changes and mdv should ask before it
 * quits: true when it asked (or Neovim decides); false to quit now. */
bool editpane_quit_needs_confirmation(void);

#endif
