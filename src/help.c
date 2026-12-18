/* F1: the keyboard shortcuts in a panel over the window. */
#include "help.h"
#include "app.h"
#include "fonts.h"
#include "text.h"
#include "theme.h"
#include "version.h"

/* F1: every shortcut, in a panel over the whole window. {NULL, title}
 * starts a section, {NULL, NULL} the second column. In the key column
 * [Ctrl] is drawn as a key cap, a '+' right after a cap as a small plus
 * between caps, and any other text (mouse actions, ", ", " / ") as plain
 * muted words. */
static const char *const HELP[][2] = {
    {NULL, "General"},
    {"[F1]", "Show / hide this help"},
    {"[F2]", "Copy the full path (or the title bar button)"},
    {"[F5]", "Reload the file from disk"},
    {"[F12]", "Save the preview as a PNG image"},
    {"[Ctrl]+[Q]", "Quit (preview focused)"},
    {NULL, "Appearance"},
    {"[F8]", "Light / dark theme (also the sun / moon button)"},
    {"[F7]", "Sans-serif / serif text (also the Aa button)"},
    {"[Ctrl]+[=] / [\xE2\x88\x92] / [0], [Ctrl]+wheel", "Zoom in / out / 100% (numpad too)"},
    {"[Ctrl]+[Shift]+[=] / [\xE2\x88\x92] / [0]", "Text size 10 to 32 px / 16 px (remembered)"},
    {NULL, "Editor and panes"},
    {"[Ctrl]+[Shift]+[S]", "Editor beside the preview on / off"},
    {"[Ctrl]+[Shift]+[E]", "Editor only on / off"},
    {"[Ctrl]+[Shift]+[O]", "Side by side / stacked"},
    {"[Ctrl]+[Shift]+[X]", "Swap which side the editor is on"},
    {"[Ctrl]+[Shift]+[Tab]", "Move focus: editor / preview"},
    {"[Ctrl]+[Shift]+[T]", "Outline of the headings on / off"},
    {NULL, "Select and copy"},
    {"Drag, [Shift]+click", "Select text"},
    {"[Ctrl]+[A]", "Select all"},
    {"[Ctrl]+[C]", "Copy as rich text"},
    {"[Ctrl]+[Shift]+[C]", "Copy as plain text"},
    {"Code block button", "Copy the code"},
    {NULL, NULL},
    {NULL, "Files and tabs"},
    {"[Ctrl]+[O]", "Open files (preview focused)"},
    {"[Ctrl]+[Shift]+[N]", "Open files in new tabs (or drop them on mdv)"},
    {"mdv.exe a.md b.md", "Open each file in a tab (-e: with the editor)"},
    {"[Ctrl]+[PgDn] / [PgUp], [Ctrl]+[Tab]", "Next / previous tab"},
    {"[Ctrl]+[1] ... [8], [Ctrl]+[9]", "Tab 1 to 8, the last tab (preview focused)"},
    {"[Ctrl]+[Shift]+[PgUp] / [PgDn]", "Move the tab left / right (or drag it)"},
    {"[Ctrl]+[W], [Ctrl]+[F4]", "Close the tab (or its x, or a middle click)"},
    {NULL, "Moving around the preview"},
    {"Wheel, [PgUp] / [PgDn]", "Scroll (the editor follows)"},
    {"[Space], [Home] / [End]", "A page down, to the start / end"},
    {"[j] / [k]", "A line down / up (5j: five lines)"},
    {"[Ctrl]+[d] / [u] / [b]", "Half a page down / up, a page up"},
    {"[g][g] / [G]", "Start / end (42G: source line 42)"},
    {"[Shift]+wheel", "Scroll a wide code block sideways"},
    {"Scroll bar", "Drag the thumb, click above / below for a page"},
    {"Middle click", "Autoscroll: move the mouse up / down, click to stop"},
    {NULL, "Search"},
    {"[Ctrl]+[F], [/], [?]", "Search (? searches backward)"},
    {"[n] / [N], [F3] / [Shift]+[F3]", "Next / previous match"},
    {"[Esc]", "Stop tinting the matches"},
    {NULL, "Links"},
    {"Click a link", "Open it (.md files and #headings in mdv)"},
    {"[Ctrl]+click a link", "Open a .md link in a new tab (or middle click)"},
    {"[Alt]+[\xE2\x86\x90] / [\xE2\x86\x92]", "Back / forward (or the mouse side buttons)"},
};

typedef struct HelpCol {
    int first, end;   /* HELP rows [first, end) */
    float key_w;      /* key column, including the gap after it */
    float w, h;
} HelpCol;

static void help_draw_text(TTF_Font *font, const char *s, SDL_Color c, float x, float y)
{
    TTF_Text *t = TTF_CreateText(app.engine, font, s, 0);
    if (!t) return;
    TTF_SetTextColor(t, c.r, c.g, c.b, 0xFF);
    mdv_text_draw(t, x, y);
    TTF_DestroyText(t);
}

static void help_draw_len(TTF_Font *font, const char *s, size_t len, SDL_Color c, float x, float y)
{
    TTF_Text *t = TTF_CreateText(app.engine, font, s, len);
    if (!t) return;
    TTF_SetTextColor(t, c.r, c.g, c.b, 0xFF);
    mdv_text_draw(t, SDL_roundf(x), SDL_roundf(y));
    TTF_DestroyText(t);
}

/* A rectangle with corners of radius rad, as triangles. */
static void fill_round_rect(SDL_Renderer *r, SDL_FRect rc, float rad, SDL_Color c)
{
    enum { SEG = 4 };
    rad = SDL_min(rad, SDL_min(rc.w, rc.h) * 0.5f);
    const SDL_FColor fc = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
    SDL_Vertex vx[1 + 4 * (SEG + 1)];
    int idx[3 * 4 * (SEG + 1)], nv = 0, ni = 0;
    vx[nv++] = (SDL_Vertex){{rc.x + rc.w * 0.5f, rc.y + rc.h * 0.5f}, fc, {0, 0}};
    const float cx[4] = {rc.x + rc.w - rad, rc.x + rad, rc.x + rad, rc.x + rc.w - rad};
    const float cy[4] = {rc.y + rad, rc.y + rad, rc.y + rc.h - rad, rc.y + rc.h - rad};
    for (int q = 0; q < 4; ++q)
        for (int k = 0; k <= SEG; ++k) {
            /* Counter-clockwise from the right, in screen space y points down. */
            const float a = SDL_PI_F * 0.5f * ((float)q + (float)k / SEG);
            vx[nv++] = (SDL_Vertex){{cx[q] + rad * SDL_cosf(a), cy[q] - rad * SDL_sinf(a)}, fc, {0, 0}};
        }
    const int ring = nv - 1;
    for (int i = 0; i < ring; ++i) {
        idx[ni++] = 0;
        idx[ni++] = 1 + i;
        idx[ni++] = 1 + (i + 1) % ring;
    }
    SDL_RenderGeometry(r, NULL, vx, nv, idx, ni);
}

typedef struct HelpKeys {
    TTF_Font *cap, *plain;
    float cap_h;   /* key cap height */
    float row_h;   /* height of the row the caps are centred in */
    float s;
} HelpKeys;

/* Lays out (and with r, draws) one key column entry; returns its width. */
static float help_keys(const HelpKeys *k, SDL_Renderer *r, const char *spec, float x, float y)
{
    const Theme *th = &app.view.theme;
    const float s = k->s, cap_pad = 6.0f * s, gap = 3.0f * s;
    const float cap_y = SDL_roundf(y + (k->row_h - k->cap_h) * 0.5f);
    const int cap_fh = TTF_GetFontHeight(k->cap), plain_fh = TTF_GetFontHeight(k->plain);
    float cx = x;
    bool after_cap = false;
    for (const char *p = spec; *p;) {
        int tw = 0;
        if (*p == '[') {
            const char *e = SDL_strchr(p + 1, ']');
            if (!e) break;
            const size_t len = (size_t)(e - p - 1);
            TTF_GetStringSize(k->cap, p + 1, len, &tw, NULL);
            /* Single characters get square caps, longer names hug their text. */
            const float w = SDL_roundf(SDL_max((float)tw + 2 * cap_pad, k->cap_h));
            if (after_cap) cx += gap; /* [g][g]: two presses */
            if (r) {
                const float b = SDL_max(1.0f, SDL_floorf(s)), rad = SDL_roundf(4.0f * s);
                SDL_FRect box = {SDL_roundf(cx), cap_y, w, SDL_roundf(k->cap_h)};
                fill_round_rect(r, box, rad, th->rule); /* edge, heavier at the bottom */
                SDL_FRect face = {box.x + b, box.y + b, box.w - 2 * b, box.h - 3 * b};
                fill_round_rect(r, face, rad - b, th->code_bg);
                help_draw_len(k->cap, p + 1, len, th->text, box.x + SDL_floorf((w - (float)tw) * 0.5f),
                              box.y + SDL_floorf((box.h - 2 * b - (float)cap_fh) * 0.5f));
            }
            cx += w;
            p = e + 1;
            after_cap = true;
            continue;
        }
        if (*p == '+' && after_cap) {
            TTF_GetStringSize(k->plain, "+", 1, &tw, NULL);
            cx += gap;
            if (r) help_draw_len(k->plain, "+", 1, th->muted, cx, y + (k->row_h - (float)plain_fh) * 0.5f);
            cx += (float)tw + gap;
            ++p;
            after_cap = false;
            continue;
        }
        /* Plain words up to the next cap. */
        const char *e = p;
        while (*e && *e != '[') ++e;
        const size_t len = (size_t)(e - p);
        TTF_GetStringSize(k->plain, p, len, &tw, NULL);
        if (r) help_draw_len(k->plain, p, len, th->muted, cx, y + (k->row_h - (float)plain_fh) * 0.5f);
        cx += (float)tw;
        p = e;
        after_cap = false;
    }
    return cx - x;
}

void help_scroll_by(float dy)
{
    const float to = SDL_clamp(app.help.scroll + dy, 0.0f, app.help.max);
    if (to != app.help.scroll) app.dirty = true;
    app.help.scroll = to;
}

/* Keys that scroll the help when it does not fit; false = not one of them. */
static bool scroll_key(SDL_Keycode key)
{
    if (app.help.max <= 0) return false;
    const float line = 26.0f * app_scale();
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(app.renderer, &w, &h);
    const float screen = SDL_max(line, (float)h * 0.8f);
    switch (key) {
    case SDLK_DOWN: case SDLK_J: help_scroll_by(line * 2); return true;
    case SDLK_UP: case SDLK_K: help_scroll_by(-line * 2); return true;
    case SDLK_PAGEDOWN: case SDLK_SPACE: help_scroll_by(screen); return true;
    case SDLK_PAGEUP: help_scroll_by(-screen); return true;
    case SDLK_HOME: help_scroll_by(-app.help.max); return true;
    case SDLK_END: help_scroll_by(app.help.max); return true;
    default: return false;
    }
}

void help_draw(SDL_Renderer *r)
{
    if (!app.help.shown || !app.fonts_ok) return;
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    const float s = app_scale();
    const Theme *th = &app.view.theme;
    TTF_Font *title_font = fonts_get(FONT_MEDIUM, 22.0f * s);
    TTF_Font *head_font = fonts_get(FONT_MEDIUM, 13.0f * s);
    TTF_Font *cap_font = fonts_get(FONT_MEDIUM, 12.0f * s);
    TTF_Font *plain_font = fonts_get(FONT_REGULAR, 14.0f * s);
    TTF_Font *text_font = fonts_get(FONT_REGULAR, 15.0f * s);
    if (!title_font || !head_font || !cap_font || !plain_font || !text_font) return;

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0x8C);
    SDL_FRect all = {0, 0, (float)w, (float)h};
    SDL_RenderFillRect(r, &all);

    const int n = (int)SDL_arraysize(HELP);
    const float row = 26.0f * s, head = 34.0f * s, pad = 28.0f * s, gap = 40.0f * s;
    const float title_h = 40.0f * s - (head - row); /* the first heading adds it back */
    const HelpKeys keys = {cap_font, plain_font, SDL_roundf(21.0f * s), row, s};
    const int text_fh = TTF_GetFontHeight(text_font);

    /* Measure both columns. */
    HelpCol col[2] = {{0}};
    int split = n;
    for (int i = 0; i < n; ++i) if (!HELP[i][0] && !HELP[i][1]) split = i;
    col[0].first = 0;
    col[0].end = split;
    col[1].first = split < n ? split + 1 : n;
    col[1].end = n;
    float desc_w[2] = {0, 0};
    for (int c = 0; c < 2; ++c) {
        for (int i = col[c].first; i < col[c].end; ++i) {
            int tw = 0;
            if (!HELP[i][0]) {
                col[c].h += head;
                continue;
            }
            col[c].h += row;
            col[c].key_w = SDL_max(col[c].key_w, help_keys(&keys, NULL, HELP[i][0], 0, 0));
            TTF_GetStringSize(text_font, HELP[i][1], 0, &tw, NULL);
            desc_w[c] = SDL_max(desc_w[c], (float)tw);
        }
        col[c].key_w = SDL_ceilf(col[c].key_w + 20.0f * s);
        col[c].w = col[c].key_w + desc_w[c];
    }

    /* Two columns when they fit, otherwise one under the other. */
    const bool two = col[0].w + gap + col[1].w + 2 * pad <= (float)w - 32.0f * s;
    float body_w, body_h;
    if (two) {
        body_w = col[0].w + gap + col[1].w;
        body_h = SDL_max(col[0].h, col[1].h);
    } else {
        float kw = SDL_max(col[0].key_w, col[1].key_w);
        col[0].key_w = col[1].key_w = kw;
        body_w = kw + SDL_max(desc_w[0], desc_w[1]);
        body_h = col[0].h + col[1].h;
    }
    const float pw = SDL_min(body_w + 2 * pad, (float)w - 32.0f * s);
    const float ph = SDL_min(pad * 2 + title_h + body_h, (float)h - 32.0f * s);
    SDL_FRect panel = {SDL_floorf(((float)w - pw) * 0.5f), SDL_floorf(((float)h - ph) * 0.5f), pw, ph};
    SDL_SetRenderDrawColor(r, th->bg.r, th->bg.g, th->bg.b, 0xFF);
    SDL_RenderFillRect(r, &panel);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_RenderRect(r, &panel);

    SDL_Rect clip = {(int)panel.x, (int)panel.y, (int)panel.w, (int)panel.h};
    SDL_SetRenderClipRect(r, &clip);
    help_draw_text(title_font, "Keyboard shortcuts", th->heading, panel.x + pad, panel.y + pad);
    {
        /* "mdv 0.2.0" (and the build between releases), right of the title. */
        char ver[96];
        SDL_snprintf(ver, sizeof ver, "mdv %s", mdv_version_full());
        int vw = 0, vh = 0, th_h = 0;
        TTF_GetStringSize(head_font, ver, 0, &vw, &vh);
        TTF_GetStringSize(title_font, "K", 0, NULL, &th_h);
        if (panel.w - 2 * pad >= (float)vw + 260.0f * s)
            help_draw_text(head_font, ver, th->muted, panel.x + panel.w - pad - (float)vw,
                           panel.y + pad + (float)(th_h - vh) - 2.0f * s);
    }
    /* The title stays; the shortcuts scroll under it when the window is
     * too small for all of them (wheel, arrows / j k, PgUp / PgDn, Home / End). */
    const float body_top = panel.y + pad + title_h + (head - row); /* where the first heading starts */
    const float body_view = panel.y + panel.h - body_top - pad * 0.5f;
    app.help.max = SDL_max(0.0f, SDL_ceilf(body_h - (head - row) - body_view));
    app.help.scroll = SDL_clamp(app.help.scroll, 0.0f, app.help.max);
    SDL_Rect body_clip = {(int)panel.x, (int)body_top, (int)panel.w, (int)(panel.y + panel.h - body_top)};
    SDL_SetRenderClipRect(r, &body_clip);
    const float top = panel.y + pad + title_h - SDL_roundf(app.help.scroll);
    float x = panel.x + pad, y = top;
    for (int c = 0; c < 2; ++c) {
        if (c == 1 && two) {
            x += col[0].w + gap;
            y = top;
        }
        for (int i = col[c].first; i < col[c].end; ++i) {
            if (!HELP[i][0]) { /* section heading */
                help_draw_text(head_font, HELP[i][1], th->muted, x, y + head - row);
                y += head;
                continue;
            }
            help_keys(&keys, r, HELP[i][0], x, y);
            help_draw_text(text_font, HELP[i][1], th->text, x + col[c].key_w,
                           SDL_roundf(y + (row - (float)text_fh) * 0.5f));
            y += row;
        }
    }
    SDL_SetRenderClipRect(r, &clip);
    if (app.help.scroll > 0) { /* a line under the title once the list is scrolled */
        SDL_FRect line = {panel.x, body_top - 1.0f, panel.w, SDL_max(1.0f, SDL_floorf(s))};
        SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
        SDL_RenderFillRect(r, &line);
    }
    if (app.help.max > 0) {
        /* A thin scroll bar along the panel's right edge. */
        const float track_y = body_top, track_h = body_view;
        const float total = body_view + app.help.max;
        const float thumb_h = SDL_max(24.0f * s, track_h * body_view / total);
        const float thumb_y = track_y + (track_h - thumb_h) * (app.help.scroll / app.help.max);
        SDL_FRect thumb = {panel.x + panel.w - 9.0f * s, SDL_roundf(thumb_y), SDL_roundf(4.0f * s), SDL_roundf(thumb_h)};
        SDL_Color c = th->muted;
        c.a = 0x90;
        fill_round_rect(r, thumb, thumb.w * 0.5f, c);
    }
    SDL_SetRenderClipRect(r, NULL);
}

void help_toggle(void)
{
    app.help.shown = !app.help.shown;
    app.help.scroll = 0;
    app.dirty = true;
}

void help_key(SDL_Keycode key)
{
    if (scroll_key(key)) return;
    /* Any other key just closes the help. */
    const bool modifier = key == SDLK_LSHIFT || key == SDLK_RSHIFT || key == SDLK_LCTRL ||
                          key == SDLK_RCTRL || key == SDLK_LALT || key == SDLK_RALT;
    if (!modifier) {
        app.help.shown = false;
        app.dirty = true;
    }
}
