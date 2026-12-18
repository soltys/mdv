/* mdv's keyboard shortcuts: the bindings and their help (see keymap.h). */
#include "keymap.h"

#define MINUS "\xE2\x88\x92"   /* − */
#define LEFT "\xE2\x86\x90"    /* ← */
#define RIGHT "\xE2\x86\x92"   /* → */

/* ------------------------------------------------------------ bindings -- */

#define C KM_CTRL
#define S KM_SHIFT
#define A KM_ALT

const KeyBinding KEYMAP_BINDINGS[] = {
    {SDLK_F1, 0, KW_ANY, ACT_HELP, 0},
    {SDLK_F2, 0, KW_ANY, ACT_COPY_PATH, 0},
    {SDLK_F5, 0, KW_ANY, ACT_RELOAD, 0},
    {SDLK_F7, 0, KW_ANY, ACT_TOGGLE_SERIF, 0},
    {SDLK_F8, 0, KW_ANY, ACT_TOGGLE_THEME, 0},
    {SDLK_F12, 0, KW_ANY, ACT_SAVE_PNG, 0},
    {SDLK_Q, C, KW_VIEWER, ACT_QUIT, 0},
    {SDLK_Q, C | S, KW_VIEWER, ACT_QUIT, 0},

    /* Panes. Ctrl+Shift, so they never clash with AltGr letters or with
     * Neovim's own Ctrl mappings. */
    {SDLK_S, C | S, KW_ANY, ACT_TOGGLE_SPLIT, 0},
    {SDLK_E, C | S, KW_ANY, ACT_TOGGLE_EDITOR_ONLY, 0},
    {SDLK_O, C | S, KW_ANY, ACT_TOGGLE_ORIENTATION, 0},
    {SDLK_X, C | S, KW_ANY, ACT_SWAP_SIDES, 0},
    {SDLK_TAB, C | S, KW_BOTH_PANES, ACT_SWITCH_FOCUS, 0},
    {SDLK_T, C | S, KW_ANY, ACT_TOGGLE_OUTLINE, 0},
    {SDLK_S, C, KW_NOTEPAD, ACT_NOTEPAD_SAVE, 0},

    /* Zoom and text size (the same keys with Shift). */
    {SDLK_EQUALS, C, KW_VIEWER, ACT_ZOOM_IN, 0},
    {SDLK_PLUS, C, KW_VIEWER, ACT_ZOOM_IN, 0},
    {SDLK_KP_PLUS, C, KW_VIEWER, ACT_ZOOM_IN, 0},
    {SDLK_MINUS, C, KW_VIEWER, ACT_ZOOM_OUT, 0},
    {SDLK_KP_MINUS, C, KW_VIEWER, ACT_ZOOM_OUT, 0},
    {SDLK_0, C, KW_VIEWER, ACT_ZOOM_RESET, 0},
    {SDLK_KP_0, C, KW_VIEWER, ACT_ZOOM_RESET, 0},
    {SDLK_EQUALS, C | S, KW_ANY, ACT_TEXT_BIGGER, 0},
    {SDLK_PLUS, C | S, KW_ANY, ACT_TEXT_BIGGER, 0},
    {SDLK_KP_PLUS, C | S, KW_ANY, ACT_TEXT_BIGGER, 0},
    {SDLK_MINUS, C | S, KW_ANY, ACT_TEXT_SMALLER, 0},
    {SDLK_KP_MINUS, C | S, KW_ANY, ACT_TEXT_SMALLER, 0},
    {SDLK_0, C | S, KW_ANY, ACT_TEXT_RESET, 0},
    {SDLK_KP_0, C | S, KW_ANY, ACT_TEXT_RESET, 0},

    /* Selecting, copying, searching (the preview). */
    {SDLK_A, C, KW_VIEWER, ACT_SELECT_ALL, 0},
    {SDLK_C, C, KW_VIEWER, ACT_COPY_RICH, 0},
    {SDLK_INSERT, C, KW_VIEWER, ACT_COPY_RICH, 0},
    {SDLK_C, C | S, KW_VIEWER, ACT_COPY_PLAIN, 0},
    {SDLK_F, C, KW_VIEWER, ACT_SEARCH, 0},
    {SDLK_F3, 0, KW_VIEWER, ACT_SEARCH_NEXT, 0},
    {SDLK_F3, S, KW_VIEWER, ACT_SEARCH_PREV, 0},

    /* Files, tabs, history. */
    {SDLK_O, C, KW_VIEWER, ACT_OPEN, 0},
    {SDLK_N, C | S, KW_ANY, ACT_OPEN, 0},
    {SDLK_LEFT, A, KW_VIEWER, ACT_BACK, 0},
    {SDLK_RIGHT, A, KW_VIEWER, ACT_FORWARD, 0},
    {SDLK_TAB, C, KW_ANY, ACT_TAB_NEXT, 0},
    {SDLK_PAGEDOWN, C, KW_ANY, ACT_TAB_NEXT, 0},
    {SDLK_PAGEUP, C, KW_ANY, ACT_TAB_PREV, 0},
    {SDLK_TAB, C | S, KW_ONE_PANE, ACT_TAB_PREV, 0},
    {SDLK_PAGEUP, C | S, KW_ANY, ACT_TAB_MOVE_LEFT, 0},
    {SDLK_PAGEDOWN, C | S, KW_ANY, ACT_TAB_MOVE_RIGHT, 0},
    {SDLK_W, C, KW_VIEWER, ACT_TAB_CLOSE, 0},
    {SDLK_F4, C, KW_ANY, ACT_TAB_CLOSE, 0},
    {SDLK_1, C, KW_VIEWER, ACT_TAB_GOTO, 0},
    {SDLK_2, C, KW_VIEWER, ACT_TAB_GOTO, 1},
    {SDLK_3, C, KW_VIEWER, ACT_TAB_GOTO, 2},
    {SDLK_4, C, KW_VIEWER, ACT_TAB_GOTO, 3},
    {SDLK_5, C, KW_VIEWER, ACT_TAB_GOTO, 4},
    {SDLK_6, C, KW_VIEWER, ACT_TAB_GOTO, 5},
    {SDLK_7, C, KW_VIEWER, ACT_TAB_GOTO, 6},
    {SDLK_8, C, KW_VIEWER, ACT_TAB_GOTO, 7},
    {SDLK_9, C, KW_VIEWER, ACT_TAB_GOTO, -1},
};
const int KEYMAP_BINDING_COUNT = (int)SDL_arraysize(KEYMAP_BINDINGS);

#undef C
#undef S
#undef A

const KeyBinding *keymap_find(SDL_Keycode key, SDL_Keymod mod, const KeyContext *ctx)
{
    if (mod & SDL_KMOD_GUI) return NULL;
    const Uint8 mods = (Uint8)(((mod & SDL_KMOD_CTRL) ? KM_CTRL : 0) | ((mod & SDL_KMOD_SHIFT) ? KM_SHIFT : 0) |
                               ((mod & SDL_KMOD_ALT) ? KM_ALT : 0));
    for (int i = 0; i < KEYMAP_BINDING_COUNT; ++i) {
        const KeyBinding *b = &KEYMAP_BINDINGS[i];
        if (b->key != key || b->mods != mods) continue;
        switch (b->when) {
        case KW_VIEWER: if (!ctx->viewer_focused) continue; break;
        case KW_BOTH_PANES: if (!ctx->both_panes) continue; break;
        case KW_ONE_PANE: if (ctx->both_panes) continue; break;
        case KW_NOTEPAD: if (!ctx->notepad_focused) continue; break;
        default: break;
        }
        return b;
    }
    return NULL;
}

/* ---------------------------------------------------------------- help -- */

/* Rows: {NULL, title, cli title} a section, {NULL, NULL, paragraph} a
 * paragraph of the --help section only, {NULL, NULL, NULL} the second F1
 * column. */
#define SECTION(title, cli_title) {NULL, title, cli_title, {ACT_NONE}}
#define PARAGRAPH(text) {NULL, NULL, text, {ACT_NONE}}
#define COLUMN {NULL, NULL, NULL, {ACT_NONE}}

const KeyHelp KEYMAP_HELP[] = {
    SECTION("General", "GENERAL"),
    {"[F1]", "Show / hide this help", "Show / hide the list of shortcuts in the window", {ACT_HELP}},
    {"[F2]", "Copy the full path (or the title bar button)",
     "Copy the full path of the open file to the clipboard (the button after the path in the title bar "
     "does the same)", {ACT_COPY_PATH}},
    {"[F5]", "Reload the file from disk",
     "Reload the file from disk, keeping the scroll position. With the editor running Neovim re-reads "
     "it, unless the buffer has unsaved changes (then nothing is reloaded). mdv also does this by "
     "itself whenever the file changes on disk (another editor, git, a script), so F5 is rarely needed",
     {ACT_RELOAD}},
    {"[F12]", "Save the preview as a PNG image",
     "Save the whole rendered document as a PNG image (asks where). The image always has the same "
     "width (the text column with its margins, 984 pixels at 100%), whatever the window's size, times "
     "the display scale and zoom, in the current light / dark theme. The same picture without a "
     "window: mdv --png FILE", {ACT_SAVE_PNG}},
    {"[Ctrl]+[Q]", "Quit (preview focused)", "Quit (when the preview has focus)", {ACT_QUIT}},

    SECTION("Appearance", "APPEARANCE"),
    {"[F8]", "Light / dark theme (also the sun / moon button)",
     "Switch between the light and dark theme; the sun / moon button in the title bar does the same. "
     "mdv keeps the choice, also after a restart; switching back to the theme Windows uses follows "
     "Windows again", {ACT_TOGGLE_THEME}},
    {"[F7]", "Sans-serif / serif text (also the Aa button)",
     "Switch the text between Open Sans and Source Serif 4. The Aa button in the title bar, left of "
     "minimize, does the same", {ACT_TOGGLE_SERIF}},
    {"[Ctrl]+[=] / [" MINUS "] / [0], [Ctrl]+wheel", "Zoom in / out / 100% (numpad too)",
     "Zoom the preview in / out, 50% to 300%, or back to 100% (numpad keys too)",
     {ACT_ZOOM_IN, ACT_ZOOM_OUT, ACT_ZOOM_RESET}},
    {"[Ctrl]+[Shift]+[=] / [" MINUS "] / [0]", "Text size 10 to 32 px / 16 px (remembered)",
     "Preview text size, 10 to 32 px, or back to 16 px (saved)",
     {ACT_TEXT_BIGGER, ACT_TEXT_SMALLER, ACT_TEXT_RESET}},

    SECTION("Editor and panes", "WINDOW LAYOUT"),
    PARAGRAPH("mdv starts as a viewer: only the rendered Markdown. With the editor shown, the window "
              "is split between the editor (Neovim) and the preview."),
    {"[Ctrl]+[Shift]+[S]", "Editor beside the preview on / off",
     "Editor beside the preview on / off (off = viewer only)", {ACT_TOGGLE_SPLIT}},
    {"[Ctrl]+[Shift]+[E]", "Editor only on / off", NULL, {ACT_TOGGLE_EDITOR_ONLY}},
    {"[Ctrl]+[Shift]+[O]", "Side by side / stacked", "Split side by side / stacked (top and bottom)",
     {ACT_TOGGLE_ORIENTATION}},
    {"[Ctrl]+[Shift]+[X]", "Swap which side the editor is on", "Swap which side (or half) the editor is on",
     {ACT_SWAP_SIDES}},
    {"[Ctrl]+[Shift]+[Tab]", "Move focus: editor / preview",
     "Move keyboard focus between editor and preview (with one pane shown: the previous tab)",
     {ACT_SWITCH_FOCUS}},
    {"[Ctrl]+[Shift]+[T]", "Outline of the headings on / off",
     "Outline on / off: the document's headings in a panel left of the preview. Click one to jump to "
     "it; the section on screen is marked as you scroll", {ACT_TOGGLE_OUTLINE}},
    {"[Ctrl]+[S]", NULL, "Save, in the Notepad-style editor (--notepad, or when Neovim is missing)",
     {ACT_NOTEPAD_SAVE}},
    PARAGRAPH("Shortcuts use Ctrl+Shift so they never clash with AltGr letters (AltGr is Ctrl+Alt on "
              "Windows) or with Neovim's own Ctrl mappings. Clicking a pane also gives it focus."),

    SECTION("Select and copy", "PREVIEW: SELECTING AND COPYING"),
    {"Drag, [Shift]+click", "Select text",
     "Select text (dragging past the edge scrolls); Shift+click extends the selection", {ACT_NONE}},
    {"[Ctrl]+[A]", "Select all", "Select everything", {ACT_SELECT_ALL}},
    {"[Ctrl]+[C]", "Copy as rich text",
     "Copy as rich text (Ctrl+Insert too): pasting into Word, Outlook, Teams or a browser keeps "
     "headings, lists, links, tables and code colours; plain-text programs get the plain text",
     {ACT_COPY_RICH}},
    {"[Ctrl]+[Shift]+[C]", "Copy as plain text", "Copy as plain text only", {ACT_COPY_PLAIN}},
    {"Code block button", "Copy the code",
     "Hover a code block and click the button in its top-right corner to copy its code as plain text "
     "(no fences, no language name)", {ACT_NONE}},

    COLUMN,

    SECTION("Files and tabs", "FILES AND TABS"),
    PARAGRAPH("Every open file has a tab. The tab strip under the title bar appears once a second file "
              "is open; with one file mdv looks as it always did. Each tab keeps its own scroll "
              "position and back / forward history, and switching back to a tab is instant. A file "
              "already open in a tab is not opened twice: its tab is shown."),
    {"[Ctrl]+[O]", "Open files (preview focused)",
     "Open files (file dialog, several can be picked), each in a new tab, when the preview has focus",
     {ACT_OPEN}},
    {"[Ctrl]+[Shift]+[N]", "Open files in new tabs (or drop them on mdv)",
     "The same in both panes. Dropping files on the window opens them in new tabs too", {ACT_OPEN}},
    {"mdv.exe a.md b.md", "Open each file in a tab (-e: with the editor)", NULL, {ACT_NONE}},
    {"[Ctrl]+[PgDn] / [PgUp], [Ctrl]+[Tab]", "Next / previous tab", NULL, {ACT_TAB_NEXT, ACT_TAB_PREV}},
    {"[Ctrl]+[1] ... [8], [Ctrl]+[9]", "Tab 1 to 8, the last tab (preview focused)", NULL, {ACT_TAB_GOTO}},
    {"[Ctrl]+[Shift]+[PgUp] / [PgDn]", "Move the tab left / right (or drag it)", NULL,
     {ACT_TAB_MOVE_LEFT, ACT_TAB_MOVE_RIGHT}},
    {"[Ctrl]+[W], [Ctrl]+[F4]", "Close the tab (or its x, or a middle click)",
     "Close the tab (Ctrl+W with the preview focused, Ctrl+F4 anywhere), also the tab's x button or a "
     "middle click on it. Closing the last tab leaves an empty window", {ACT_TAB_CLOSE}},
    {"+", NULL,
     "The button after the last tab opens files; with one file open it is in the title bar, left of Aa",
     {ACT_NONE}},
    PARAGRAPH("mdv watches the file of the tab on screen for changes. A tab that was in the background "
              "is read again when it is shown, if its file changed meanwhile. The editor is one Neovim "
              "for all tabs: each tab is a buffer, switching tabs switches the buffer (unsaved edits "
              "stay in it), and switching buffers in Neovim (:bnext, gf) shows that file's tab. "
              "Closing a tab drops its buffer unless it has unsaved changes."),
    PARAGRAPH("With the editor running, files are opened in Neovim and the preview follows its buffer. "
              "Closing the window asks Neovim to quit, so unsaved changes are never lost silently: "
              "Neovim refuses and tells you why."),

    SECTION("Moving around the preview", "PREVIEW: SCROLLING (Vim-style keys work too)"),
    {"Wheel, [PgUp] / [PgDn]", "Scroll (the editor follows)",
     "Scroll the pane under the mouse, or a page up / down; the editor follows", {ACT_NONE}},
    {"[Space], [Home] / [End]", "A page down, to the start / end",
     "A page down (Shift+Space: up), to the start / end of the document", {ACT_NONE}},
    {"[j] / [k]", "A line down / up (5j: five lines)", "A line down / up, like the arrow keys (5j: five lines)",
     {ACT_NONE}},
    {"[Ctrl]+[d] / [u] / [b]", "Half a page down / up, a page up",
     "Half a page down / up, a page up (Ctrl+F is find)", {ACT_NONE}},
    {"[g][g] / [G]", "Start / end (42G: source line 42)",
     "Start / end of the document; 42G or 42gg jumps to source line 42", {ACT_NONE}},
    {"[Shift]+wheel", "Scroll a wide code block sideways",
     "Scroll a wide code block sideways (a horizontal wheel or touchpad works too; a thin bar shows "
     "where you are)", {ACT_NONE}},
    {"Scroll bar", "Drag the thumb, click above / below for a page", NULL, {ACT_NONE}},
    {"Middle click", "Autoscroll: move the mouse up / down, click to stop",
     "Autoscroll, as in a browser: move the mouse up / down to scroll, faster further from where you "
     "clicked; a click (or releasing after a drag) stops it", {ACT_NONE}},

    SECTION("Search", "PREVIEW: SEARCH"),
    {"[Ctrl]+[F], [/], [?]", "Search (? searches backward)",
     "Search forward (? backward); the first match is shown as you type. Enter keeps the match, Esc "
     "cancels and goes back", {ACT_SEARCH}},
    {"[n] / [N], [F3] / [Shift]+[F3]", "Next / previous match",
     "Next / previous match (wraps around, with a message). The search bar and these show which match "
     "it is and how many there are: \"3 of 12\"", {ACT_SEARCH_NEXT, ACT_SEARCH_PREV}},
    {"[Esc]", "Stop tinting the matches", "Stop tinting the matches of the last search", {ACT_NONE}},
    PARAGRAPH("Search is case-insensitive unless the text contains a capital letter. The current match "
              "is selected, so Ctrl+C copies it."),

    SECTION("Links", "PREVIEW: LINKS"),
    {"Click a link", "Open it (.md files and #headings in mdv)",
     "Open the link. Web and mailto: links open in the browser / mail program. Links to Markdown files "
     "open in mdv (in Neovim when the editor runs). Other local files open with their usual program. "
     "Programs and scripts (.exe, .bat, .ps1, .lnk, ...), other URL schemes and files on another "
     "computer's share ask first. %20-style escapes and file:// links are understood. #anchors jump "
     "to the heading with that GitHub-style anchor (\"## Hello, World!\" is #hello-world), in this "
     "file or, as in other.md#setup, in the file the link opens", {ACT_NONE}},
    {"[Ctrl]+click a link", "Open a .md link in a new tab (or middle click)",
     "On a link to a Markdown file: open it in a new tab behind the current one (a middle click too)",
     {ACT_NONE}},
    {"[Alt]+[" LEFT "] / [" RIGHT "]", "Back / forward (or the mouse side buttons)",
     "Back / forward after following a link or opening a file (the mouse's side buttons too); mdv "
     "returns to where you were scrolled", {ACT_BACK, ACT_FORWARD}},
};
const int KEYMAP_HELP_COUNT = (int)SDL_arraysize(KEYMAP_HELP);

/* ------------------------------------------------------------ --help -- */

typedef struct Buf {
    char *s;
    size_t len, cap;
} Buf;

static void add(Buf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = SDL_max(b->cap * 2, b->len + n + 1);
        char *p = SDL_realloc(b->s, cap);
        if (!p) return;
        b->s = p;
        b->cap = cap;
    }
    SDL_memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

static void adds(Buf *b, const char *s) { add(b, s, SDL_strlen(s)); }

static void spaces(Buf *b, int n)
{
    while (n-- > 0) add(b, " ", 1);
}

/* Columns a UTF-8 string takes (one per code point). */
static int columns(const char *s, size_t n)
{
    int c = 0;
    for (size_t i = 0; i < n; ++i) c += ((unsigned char)s[i] & 0xC0) != 0x80;
    return c;
}

/* Words of text from column `col` (already there) up to column 80, later
 * lines starting at `indent`. */
static void wrap(Buf *b, const char *text, int col, int indent)
{
    const char *p = text;
    bool first = true;
    while (*p) {
        while (*p == ' ') ++p;
        const char *e = p;
        while (*e && *e != ' ') ++e;
        if (e == p) break;
        const int w = columns(p, (size_t)(e - p));
        if (!first && col + 1 + w > 80) {
            adds(b, "\n");
            spaces(b, indent);
            col = indent;
            first = true;
        }
        if (!first) {
            add(b, " ", 1);
            ++col;
        }
        add(b, p, (size_t)(e - p));
        col += w;
        first = false;
        p = e;
    }
    adds(b, "\n");
}

/* "[Ctrl]+[Shift]+[S]" -> "Ctrl+Shift+S", "[g][g]" -> "gg". */
static char *plain_keys(const char *spec)
{
    char *out = SDL_malloc(SDL_strlen(spec) + 1);
    if (!out) return NULL;
    size_t n = 0;
    for (const char *p = spec; *p; ++p) {
        if (*p != '[' && *p != ']') out[n++] = *p;
    }
    out[n] = 0;
    return out;
}

char *keymap_cli_help(void)
{
    Buf b = {0};
    bool first_section = true;
    for (int i = 0; i < KEYMAP_HELP_COUNT; ++i) {
        const KeyHelp *h = &KEYMAP_HELP[i];
        if (!h->keys && h->text) { /* section */
            if (!first_section) adds(&b, "\n");
            adds(&b, h->more ? h->more : h->text);
            adds(&b, "\n");
            first_section = false;
            continue;
        }
        if (!h->keys && h->more) { /* paragraph */
            const bool after_title = i > 0 && !KEYMAP_HELP[i - 1].keys && KEYMAP_HELP[i - 1].text;
            adds(&b, after_title ? "    " : "\n    ");
            wrap(&b, h->more, 4, 4);
            /* A paragraph before the first row gets a blank line after it. */
            if (i + 1 < KEYMAP_HELP_COUNT && KEYMAP_HELP[i + 1].keys) adds(&b, "\n");
            continue;
        }
        if (!h->keys) continue; /* F1 column break */
        char *keys = plain_keys(h->keys);
        if (!keys) continue;
        const int kw = columns(keys, SDL_strlen(keys));
        adds(&b, "    ");
        adds(&b, keys);
        const char *text = h->more ? h->more : h->text;
        if (kw <= 19) {
            spaces(&b, 20 - kw);
            wrap(&b, text, 24, 24);
        } else {
            adds(&b, "\n");
            spaces(&b, 24);
            wrap(&b, text, 24, 24);
        }
        SDL_free(keys);
    }
    return b.s;
}
