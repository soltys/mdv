#ifndef MDV_NAVIGATE_H
#define MDV_NAVIGATE_H

/* Moving around documents: following links, #anchors, the back / forward
 * history of each tab. */

#include <stdbool.h>
#include <stddef.h>
#include "tabs.h"

/* A link in the document was clicked. new_tab: Ctrl+click or middle
 * click, a Markdown file opens in a new tab behind the one on screen. */
void nav_open_link(const char *url, size_t len, bool new_tab);
/* The diagram of a ```mermaid / ```plantuml / ... block, in the browser. */
void nav_open_diagram(int item);
/* Following a link, dropping a file or picking one in the open dialog:
 * the place left behind goes on the back list. */
void nav_to_file(const char *path, const char *anchor);
/* "#heading" in the document on screen. */
void nav_jump_to_anchor(const char *anchor);
void nav_jump_to_block(int block);
/* Before jumping: where to come back to. */
void nav_remember_location(void);
/* Alt+Left / Alt+Right, the mouse's back / forward buttons. */
void nav_history(bool forward);
/* After a tab's document arrives: its #anchor, or where it was scrolled. */
void nav_apply_pending_position(void);

void history_push(HistoryEntry *stack, int *count, const char *path, float scroll);
void history_clear(HistoryEntry *stack, int *count);

#endif
