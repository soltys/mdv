/*
 * The Notepad editor pane (see notepad.h).
 *
 * Layout of windows: mdv's SDL window -> a container child of our own
 * class (it receives the control's notifications: change, scroll) -> the
 * rich edit control (RICHEDIT50W from msftedit.dll, loaded on first use so
 * it costs nothing when the editor is never opened). The control is
 * subclassed to give mdv's shortcuts back to mdv: they are pushed as SDL
 * key events, so mdv handles them exactly like keys typed in its window.
 *
 * Files are read and written as UTF-8 (a BOM is kept if the file had one;
 * other bytes fall back to the ANSI code page) and keep their line ends
 * (CRLF or LF, by what the file used).
 */
#include "notepad.h"
#include "assets.h"

#ifdef _WIN32
#include <windows.h>
#include <richedit.h>

typedef struct Kept { /* unsaved text of a file not on screen */
    char *path;
    WCHAR *text;
    bool crlf, bom;
    Uint64 disk_hash;
} Kept;

static struct {
    SDL_Window *window;
    HWND parent, box, edit;
    WNDPROC edit_proc;
    Uint32 wake_event;
    int events;
    bool loading;        /* setting text: not a change by the user */
    bool swallow_char;   /* a shortcut was handed to mdv: drop its WM_CHAR */
    HFONT font;
    HANDLE font_res;
    int font_px;
    COLORREF bg, fg;
    HBRUSH bg_brush;
    bool dark;
    /* The file shown. */
    char *path;
    bool crlf, bom;
    Uint64 disk_hash;    /* of the bytes last read or written */
    Kept *kept;
    int kept_count;
} np;

static Uint64 hash_bytes(const void *p, size_t n)
{
    Uint64 h = 1469598103934665603ull;
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h ^ n;
}

static void post(int what)
{
    bool queued = np.events != 0;
    np.events |= what;
    if (queued) return; /* one wake until mdv takes them */
    SDL_Event e;
    SDL_zero(e);
    e.type = np.wake_event;
    e.user.code = NOTEPAD_EVENT_CODE;
    SDL_PushEvent(&e);
}

int notepad_take_events(void)
{
    int e = np.events;
    np.events = 0;
    return e;
}

/* ---------------------------------------------------------- keys ------ */

static SDL_Keycode sdl_key(WPARAM vk)
{
    if (vk >= 'A' && vk <= 'Z') return SDLK_A + (SDL_Keycode)(vk - 'A');
    if (vk >= '0' && vk <= '9') return SDLK_0 + (SDL_Keycode)(vk - '0');
    if (vk >= VK_F1 && vk <= VK_F12) return SDLK_F1 + (SDL_Keycode)(vk - VK_F1);
    switch (vk) {
    case VK_TAB:   return SDLK_TAB;
    case VK_PRIOR: return SDLK_PAGEUP;
    case VK_NEXT:  return SDLK_PAGEDOWN;
    default:       return SDLK_UNKNOWN;
    }
}

/* mdv's shortcuts: everything else is the editor's (Ctrl+Z/Y/A/C/X/V,
 * Ctrl+Shift+arrows to select words, ...). */
static bool is_mdv_shortcut(WPARAM vk, bool ctrl, bool shift, bool alt)
{
    if (vk >= VK_F1 && vk <= VK_F12) return true;
    if (!ctrl || alt) return false; /* Ctrl+Alt = AltGr */
    if (vk == VK_TAB || vk == VK_PRIOR || vk == VK_NEXT) return true;
    if (shift) return (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9');
    return vk == 'S' || vk == 'W' || vk == 'O' || vk == VK_F4;
}

static void push_key(WPARAM vk, LPARAM lp, bool ctrl, bool shift, bool alt)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.timestamp = SDL_GetTicksNS();
    e.key.windowID = SDL_GetWindowID(np.window);
    e.key.key = sdl_key(vk);
    e.key.scancode = SDL_GetScancodeFromKey(e.key.key, NULL);
    e.key.mod = (ctrl ? SDL_KMOD_LCTRL : 0) | (shift ? SDL_KMOD_LSHIFT : 0) | (alt ? SDL_KMOD_LALT : 0);
    e.key.down = true;
    e.key.repeat = (lp & 0x40000000) != 0;
    SDL_PushEvent(&e);
}

static LRESULT CALLBACK edit_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        bool alt = GetKeyState(VK_MENU) < 0;
        if (is_mdv_shortcut(wp, ctrl, shift, alt) && sdl_key(wp) != SDLK_UNKNOWN) {
            push_key(wp, lp, ctrl, shift, alt);
            np.swallow_char = true;
            return 0;
        }
        np.swallow_char = false;
        break;
    }
    case WM_CHAR:
    case WM_SYSCHAR:
        if (np.swallow_char) {
            np.swallow_char = false;
            return 0;
        }
        break;
    case WM_SETFOCUS:
        post(NOTEPAD_FOCUSED);
        break;
    case WM_MOUSEWHEEL: {
        LRESULT r = CallWindowProcW(np.edit_proc, h, msg, wp, lp);
        post(NOTEPAD_SCROLLED);
        return r;
    }
    default:
        break;
    }
    return CallWindowProcW(np.edit_proc, h, msg, wp, lp);
}

static LRESULT CALLBACK box_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        if ((HWND)lp == np.edit) {
            if (HIWORD(wp) == EN_CHANGE && !np.loading) post(NOTEPAD_CHANGED | NOTEPAD_SCROLLED);
            else if (HIWORD(wp) == EN_VSCROLL) post(NOTEPAD_SCROLLED);
        }
        return 0;
    case WM_NOTIFY: {
        const NMHDR *n = (const NMHDR *)lp;
        if (n->hwndFrom == np.edit && n->code == EN_SELCHANGE && !np.loading) post(NOTEPAD_SCROLLED);
        return 0;
    }
    case WM_SIZE:
        if (np.edit) MoveWindow(np.edit, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        return 0;
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        if (np.bg_brush) FillRect((HDC)wp, &rc, np.bg_brush);
        return 1;
    }
    default:
        return DefWindowProcW(h, msg, wp, lp);
    }
}

/* ------------------------------------------------------- creation ----- */

bool notepad_available(void)
{
    return true;
}

/* Dark scroll bars: uxtheme's undocumented dark mode switches (Windows 10
 * 1809+), looked up at run time; without them the bars stay light. */
static void theme_scrollbars(bool dark)
{
    static bool looked;
    static HMODULE ux;
    typedef int(WINAPI * SetPreferredAppMode)(int);
    typedef BOOL(WINAPI * AllowDarkModeForWindow)(HWND, BOOL);
    typedef HRESULT(WINAPI * SetWindowThemeFn)(HWND, LPCWSTR, LPCWSTR);
    static AllowDarkModeForWindow allow_window;
    static SetWindowThemeFn set_theme;
    if (!looked) {
        looked = true;
        ux = LoadLibraryExW(L"uxtheme.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (ux) {
            SetPreferredAppMode mode = (SetPreferredAppMode)(void (*)(void))GetProcAddress(ux, MAKEINTRESOURCEA(135));
            allow_window = (AllowDarkModeForWindow)(void (*)(void))GetProcAddress(ux, MAKEINTRESOURCEA(133));
            set_theme = (SetWindowThemeFn)(void (*)(void))GetProcAddress(ux, "SetWindowTheme");
            if (mode) mode(1); /* AllowDark */
        }
    }
    if (allow_window) allow_window(np.edit, dark);
    if (set_theme) set_theme(np.edit, dark ? L"DarkMode_Explorer" : L"Explorer", NULL);
}

bool notepad_create(SDL_Window *window, Uint32 wake_event)
{
    if (np.edit) return true;
    HWND parent = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                               SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (!parent) return false;
    if (!LoadLibraryExW(L"msftedit.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32)) return false;
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSW wc;
    SDL_zero(wc);
    wc.lpfnWndProc = box_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_IBEAM);
    wc.lpszClassName = L"mdv_notepad";
    RegisterClassW(&wc); /* fails harmlessly if already there */
    /* mdv's renderer must not paint over the pane. */
    SetWindowLongPtrW(parent, GWL_STYLE, GetWindowLongPtrW(parent, GWL_STYLE) | WS_CLIPCHILDREN);
    np.box = CreateWindowExW(0, L"mdv_notepad", L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 10, 10,
                             parent, NULL, inst, NULL);
    if (!np.box) return false;
    np.edit = CreateWindowExW(0, MSFTEDIT_CLASS, L"",
                              WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE |
                                  ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN | ES_NOHIDESEL,
                              0, 0, 10, 10, np.box, NULL, inst, NULL);
    if (!np.edit) {
        DestroyWindow(np.box);
        np.box = NULL;
        return false;
    }
    np.window = window;
    np.parent = parent;
    np.wake_event = wake_event;
    SendMessageW(np.edit, EM_SETTEXTMODE, TM_PLAINTEXT | TM_MULTILEVELUNDO | TM_MULTICODEPAGE, 0);
    SendMessageW(np.edit, EM_EXLIMITTEXT, 0, 0x7FFFFFFE); /* the default is 32K */
    SendMessageW(np.edit, EM_SETUNDOLIMIT, 1000, 0);
    SendMessageW(np.edit, EM_SETTARGETDEVICE, 0, 1);      /* no wrapping, like Notepad */
    SendMessageW(np.edit, EM_SETEVENTMASK, 0, ENM_CHANGE | ENM_SCROLL | ENM_SELCHANGE);
    SendMessageW(np.edit, EM_SETOPTIONS, ECOOP_OR, ECO_SELECTIONBAR);
    np.edit_proc = (WNDPROC)SetWindowLongPtrW(np.edit, GWLP_WNDPROC, (LONG_PTR)edit_proc);

    /* The same mono face as the Neovim pane, from the embedded fonts. */
    const void *data;
    size_t size;
    if (asset_get(ASSET_ROBOTO_MONO, &data, &size)) {
        DWORD n = 0;
        np.font_res = AddFontMemResourceEx((void *)data, (DWORD)size, NULL, &n);
    }
    return true;
}

void notepad_destroy(void)
{
    if (np.box) DestroyWindow(np.box);
    np.box = np.edit = NULL;
    if (np.font) DeleteObject(np.font);
    if (np.bg_brush) DeleteObject(np.bg_brush);
    if (np.font_res) RemoveFontMemResourceEx(np.font_res);
    np.font = NULL;
    np.bg_brush = NULL;
    np.font_res = NULL;
}

/* Font and colours go together: in a plain-text control the character
 * format applies to all text, and WM_SETFONT resets it. */
static void apply_format(void)
{
    if (!np.edit) return;
    if (np.font) SendMessageW(np.edit, WM_SETFONT, (WPARAM)np.font, TRUE);
    CHARFORMAT2W cf;
    SDL_zero(cf);
    cf.cbSize = sizeof cf;
    cf.dwMask = CFM_COLOR;
    cf.crTextColor = np.fg;
    np.loading = true;
    SendMessageW(np.edit, EM_SETCHARFORMAT, SCF_DEFAULT, (LPARAM)&cf);
    SendMessageW(np.edit, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
    np.loading = false;
    SendMessageW(np.edit, EM_SETBKGNDCOLOR, 0, (LPARAM)np.bg);
    int m = np.font_px > 0 ? np.font_px / 2 : 6;
    SendMessageW(np.edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(m, m));
}

void notepad_set_font_px(int px)
{
    if (!np.edit || px == np.font_px) return;
    np.font_px = px;
    HFONT f = CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FIXED_PITCH | FF_MODERN, L"RobotoMono Nerd Font Mono");
    if (!f) return;
    if (np.font) DeleteObject(np.font);
    np.font = f;
    apply_format();
}

static COLORREF colorref(SDL_Color c)
{
    return RGB(c.r, c.g, c.b);
}

void notepad_set_colors(SDL_Color bg, SDL_Color fg, bool dark)
{
    if (!np.edit) return;
    if (np.bg_brush && np.bg == colorref(bg) && np.fg == colorref(fg) && np.dark == dark) return;
    np.bg = colorref(bg);
    np.fg = colorref(fg);
    np.dark = dark;
    if (np.bg_brush) DeleteObject(np.bg_brush);
    np.bg_brush = CreateSolidBrush(np.bg);
    theme_scrollbars(dark);
    apply_format();
    InvalidateRect(np.box, NULL, TRUE);
}

void notepad_set_rect(const SDL_FRect *r)
{
    static RECT shown;
    static bool visible;
    if (!np.box) return;
    if (!r || r->w < 1 || r->h < 1) {
        if (!visible) return;
        visible = false;
        if (GetFocus() == np.edit) SetFocus(np.parent);
        ShowWindow(np.box, SW_HIDE);
        return;
    }
    int x = (int)SDL_floorf(r->x), y = (int)SDL_floorf(r->y);
    int w = (int)SDL_ceilf(r->x + r->w) - x, h = (int)SDL_ceilf(r->y + r->h) - y;
    RECT want = {x, y, x + w, y + h};
    if (visible && EqualRect(&want, &shown)) return; /* called once per batch of events */
    visible = true;
    shown = want;
    SetWindowPos(np.box, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void notepad_focus(bool want)
{
    if (!np.edit) return;
    /* Only inside the active window: SetFocus would bring mdv to the
     * front while the user works in another program. */
    if (GetActiveWindow() != np.parent) return;
    HWND f = GetFocus();
    if (want && f != np.edit && IsWindowVisible(np.box)) SetFocus(np.edit);
    else if (!want && f == np.edit) SetFocus(np.parent);
}

/* ---------------------------------------------------------- text ------ */

/* The control's text (lines end in \r), SDL_malloc'ed. */
static WCHAR *get_wide(size_t *out_len)
{
    GETTEXTLENGTHEX gl = {GTL_NUMCHARS | GTL_PRECISE, 1200};
    LRESULT n = SendMessageW(np.edit, EM_GETTEXTLENGTHEX, (WPARAM)&gl, 0);
    if (n < 0) n = 0;
    WCHAR *w = SDL_malloc(((size_t)n + 1) * sizeof(WCHAR));
    if (!w) return NULL;
    GETTEXTEX gt;
    SDL_zero(gt);
    gt.cb = (DWORD)(((size_t)n + 1) * sizeof(WCHAR));
    gt.flags = GT_DEFAULT;
    gt.codepage = 1200;
    LRESULT got = SendMessageW(np.edit, EM_GETTEXTEX, (WPARAM)&gt, (LPARAM)w);
    if (got < 0) got = 0;
    w[got] = 0;
    if (out_len) *out_len = (size_t)got;
    return w;
}

/* Wide -> UTF-8 with the given line end for \r (and \r\n, \n). */
static char *to_utf8(const WCHAR *w, size_t n, const char *eol, size_t *out_len)
{
    int bytes = n ? WideCharToMultiByte(CP_UTF8, 0, w, (int)n, NULL, 0, NULL, NULL) : 0;
    char *u = SDL_malloc((size_t)bytes + 1);
    if (!u) return NULL;
    if (bytes) WideCharToMultiByte(CP_UTF8, 0, w, (int)n, u, bytes, NULL, NULL);
    u[bytes] = 0;
    size_t eol_len = SDL_strlen(eol), lines = 0;
    for (int i = 0; i < bytes; i++) lines += u[i] == '\r' || u[i] == '\n';
    char *out = SDL_malloc((size_t)bytes + lines * eol_len + 1);
    if (!out) {
        SDL_free(u);
        return NULL;
    }
    size_t o = 0;
    for (int i = 0; i < bytes; i++) {
        if (u[i] == '\r' || u[i] == '\n') {
            if (u[i] == '\r' && i + 1 < bytes && u[i + 1] == '\n') i++;
            SDL_memcpy(out + o, eol, eol_len);
            o += eol_len;
        } else {
            out[o++] = u[i];
        }
    }
    out[o] = 0;
    SDL_free(u);
    if (out_len) *out_len = o;
    return out;
}

char *notepad_text(size_t *len)
{
    if (!np.edit) return NULL;
    size_t n;
    WCHAR *w = get_wide(&n);
    if (!w) return NULL;
    char *u = to_utf8(w, n, "\n", len);
    SDL_free(w);
    return u;
}

static void set_wide(const WCHAR *w, bool modified)
{
    np.loading = true;
    SendMessageW(np.edit, WM_SETREDRAW, FALSE, 0);
    SetWindowTextW(np.edit, w);
    apply_format();
    SendMessageW(np.edit, EM_EMPTYUNDOBUFFER, 0, 0);
    SendMessageW(np.edit, EM_SETMODIFY, modified, 0);
    SendMessageW(np.edit, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(np.edit, NULL, TRUE);
    np.loading = false;
}

/* Reads a file into wide text; notes BOM, line ends and the bytes' hash. */
static WCHAR *read_file(const char *path, bool *crlf, bool *bom, Uint64 *hash)
{
    size_t size = 0;
    char *bytes = SDL_LoadFile(path, &size);
    if (!bytes) return NULL;
    *hash = hash_bytes(bytes, size);
    const char *p = bytes;
    size_t n = size;
    *bom = n >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF;
    if (*bom) p += 3, n -= 3;
    *crlf = SDL_strstr(p, "\r\n") != NULL; /* SDL_LoadFile ends the bytes with a 0 */
    UINT cp = CP_UTF8;
    int wn = n ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, (int)n, NULL, 0) : 0;
    if (n && wn == 0) { /* not UTF-8 */
        cp = CP_ACP;
        wn = MultiByteToWideChar(CP_ACP, 0, p, (int)n, NULL, 0);
    }
    WCHAR *w = SDL_malloc(((size_t)wn + 1) * sizeof(WCHAR));
    if (w) {
        if (wn) MultiByteToWideChar(cp, 0, p, (int)n, w, wn);
        w[wn] = 0;
    }
    SDL_free(bytes);
    return w;
}

static int kept_find(const char *path)
{
    for (int i = 0; i < np.kept_count; i++) {
        if (SDL_strcmp(np.kept[i].path, path) == 0) return i;
    }
    return -1;
}

static void kept_drop(int i)
{
    SDL_free(np.kept[i].path);
    SDL_free(np.kept[i].text);
    np.kept[i] = np.kept[--np.kept_count];
}

/* The file on screen, with unsaved text, goes into the kept list. */
static void keep_current(void)
{
    if (!np.path || !notepad_modified()) return;
    Kept *k = SDL_realloc(np.kept, sizeof(Kept) * (size_t)(np.kept_count + 1));
    if (!k) return;
    np.kept = k;
    int i = kept_find(np.path);
    if (i >= 0) kept_drop(i);
    Kept *e = &np.kept[np.kept_count++];
    e->path = SDL_strdup(np.path);
    e->text = get_wide(NULL);
    e->crlf = np.crlf;
    e->bom = np.bom;
    e->disk_hash = np.disk_hash;
}

bool notepad_open_file(const char *path)
{
    if (!np.edit || !path) return false;
    if (np.path && SDL_strcmp(np.path, path) == 0) return true;
    keep_current();
    int i = kept_find(path);
    WCHAR *w;
    bool modified = false;
    if (i >= 0) {
        w = np.kept[i].text;
        np.kept[i].text = NULL;
        np.crlf = np.kept[i].crlf;
        np.bom = np.kept[i].bom;
        np.disk_hash = np.kept[i].disk_hash;
        kept_drop(i);
        modified = true;
    } else {
        w = read_file(path, &np.crlf, &np.bom, &np.disk_hash);
        if (!w) { /* a new file: saving creates it */
            np.crlf = true;
            np.bom = false;
            np.disk_hash = 0;
        }
    }
    set_wide(w ? w : L"", modified);
    SDL_free(w);
    SDL_free(np.path);
    np.path = SDL_strdup(path);
    return true;
}

const char *notepad_file(void)
{
    return np.edit ? np.path : NULL;
}

bool notepad_modified(void)
{
    return np.edit && SendMessageW(np.edit, EM_GETMODIFY, 0, 0) != 0;
}

static bool write_file(const char *path, const WCHAR *w, size_t n, bool crlf, bool bom, Uint64 *hash)
{
    size_t len;
    char *u = to_utf8(w, n, crlf ? "\r\n" : "\n", &len);
    if (!u) return false;
    SDL_IOStream *io = SDL_IOFromFile(path, "wb");
    bool ok = io != NULL;
    if (ok && bom) ok = SDL_WriteIO(io, "\xEF\xBB\xBF", 3) == 3;
    if (ok) ok = SDL_WriteIO(io, u, len) == len;
    if (io && !SDL_CloseIO(io)) ok = false;
    if (ok && hash) {
        /* What the file now holds, so the change notice that follows is
         * recognised as this save. */
        size_t size;
        void *back = SDL_LoadFile(path, &size);
        *hash = back ? hash_bytes(back, size) : 0;
        SDL_free(back);
    }
    SDL_free(u);
    return ok;
}

bool notepad_save(void)
{
    if (!np.edit || !np.path) return false;
    size_t n;
    WCHAR *w = get_wide(&n);
    if (!w) return false;
    bool ok = write_file(np.path, w, n, np.crlf, np.bom, &np.disk_hash);
    SDL_free(w);
    if (ok) SendMessageW(np.edit, EM_SETMODIFY, FALSE, 0);
    return ok;
}

int notepad_unsaved_count(void)
{
    return np.kept_count + (notepad_modified() ? 1 : 0);
}

bool notepad_save_all(void)
{
    bool ok = !notepad_modified() || notepad_save();
    for (int i = np.kept_count - 1; i >= 0; i--) {
        Kept *k = &np.kept[i];
        if (k->text && write_file(k->path, k->text, (size_t)lstrlenW(k->text), k->crlf, k->bom, NULL)) {
            kept_drop(i);
        } else {
            ok = false;
        }
    }
    return ok;
}

static bool load_again(void)
{
    bool crlf, bom;
    Uint64 hash;
    WCHAR *w = read_file(np.path, &crlf, &bom, &hash);
    if (!w) return false;
    /* Keep the caret and the scroll position where they can be. */
    CHARRANGE sel;
    SendMessageW(np.edit, EM_EXGETSEL, 0, (LPARAM)&sel);
    LRESULT first = SendMessageW(np.edit, EM_GETFIRSTVISIBLELINE, 0, 0);
    set_wide(w, false);
    SDL_free(w);
    np.crlf = crlf;
    np.bom = bom;
    np.disk_hash = hash;
    np.loading = true;
    SendMessageW(np.edit, EM_EXSETSEL, 0, (LPARAM)&sel);
    SendMessageW(np.edit, EM_LINESCROLL, 0, first - SendMessageW(np.edit, EM_GETFIRSTVISIBLELINE, 0, 0));
    np.loading = false;
    return true;
}

bool notepad_reload(void)
{
    return np.edit && np.path && load_again();
}

bool notepad_check_disk(void)
{
    if (!np.edit || !np.path || notepad_modified()) return false;
    size_t size;
    void *bytes = SDL_LoadFile(np.path, &size);
    if (!bytes) return false;
    Uint64 h = hash_bytes(bytes, size);
    SDL_free(bytes);
    if (h == np.disk_hash) return false; /* our own save, or no change */
    return load_again();
}

/* ---------------------------------------------------- scroll sync ----- */

int notepad_top_line(bool *at_end)
{
    if (!np.edit) return 0;
    LRESULT first = SendMessageW(np.edit, EM_GETFIRSTVISIBLELINE, 0, 0);
    LRESULT total = SendMessageW(np.edit, EM_GETLINECOUNT, 0, 0);
    RECT rc;
    GetClientRect(np.edit, &rc);
    POINTL pt = {0, rc.bottom - 1};
    LRESULT ch = SendMessageW(np.edit, EM_CHARFROMPOS, 0, (LPARAM)&pt);
    LRESULT last = SendMessageW(np.edit, EM_EXLINEFROMCHAR, 0, ch);
    if (at_end) *at_end = first > 0 && last >= total - 1;
    return (int)first + 1;
}

void notepad_scroll_to_line(int line)
{
    if (!np.edit) return;
    LRESULT first = SendMessageW(np.edit, EM_GETFIRSTVISIBLELINE, 0, 0);
    LRESULT target = line <= 0 ? SendMessageW(np.edit, EM_GETLINECOUNT, 0, 0) : line - 1;
    SendMessageW(np.edit, EM_LINESCROLL, 0, target - first);
}

#else /* not Windows */

bool notepad_available(void) { return false; }
bool notepad_create(SDL_Window *window, Uint32 wake_event) { (void)window; (void)wake_event; return false; }
void notepad_destroy(void) {}
int notepad_take_events(void) { return 0; }
void notepad_set_rect(const SDL_FRect *r) { (void)r; }
void notepad_set_font_px(int px) { (void)px; }
void notepad_set_colors(SDL_Color bg, SDL_Color fg, bool dark) { (void)bg; (void)fg; (void)dark; }
void notepad_focus(bool want) { (void)want; }
bool notepad_open_file(const char *path) { (void)path; return false; }
const char *notepad_file(void) { return NULL; }
char *notepad_text(size_t *len) { (void)len; return NULL; }
bool notepad_modified(void) { return false; }
bool notepad_save(void) { return false; }
int notepad_unsaved_count(void) { return 0; }
bool notepad_save_all(void) { return true; }
bool notepad_reload(void) { return false; }
bool notepad_check_disk(void) { return false; }
int notepad_top_line(bool *at_end) { if (at_end) *at_end = false; return 0; }
void notepad_scroll_to_line(int line) { (void)line; }

#endif
