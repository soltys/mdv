/* Toast, link status bubble and tooltips, drawn over the panes. */
#include "overlays.h"
#include "app.h"
#include "chrome.h"
#include "fonts.h"
#include "links.h"
#include "paths.h"
#include "text.h"
#include "theme.h"

static Uint32 SDLCALL toast_expired(void *userdata, SDL_TimerID id, Uint32 interval)
{
    (void)userdata; (void)id; (void)interval;
    app_wake(); /* the wake handler redraws once the toast is due */
    return 0;
}

void toast_show_ms(const char *msg, Uint32 ms)
{
    SDL_utf8strlcpy(app.toast.text, msg, sizeof app.toast.text);
    utf8_scrub(app.toast.text); /* file names from percent-decoded links */
    app.toast.until = SDL_GetTicks() + ms;
    SDL_AddTimer(ms + 50, toast_expired, NULL);
    app.dirty = true;
}

void toast_show(const char *msg) { toast_show_ms(msg, 1500); }

bool toast_visible(void)
{
    return app.toast.text[0] && SDL_GetTicks() < app.toast.until;
}

/* The link under the mouse changed (url NULL: none). Shown as written,
 * with %20 and friends decoded, like a browser's status bubble. */
void link_status_set(const char *url, size_t len)
{
    char buf[sizeof app.hover_url];
    len = SDL_min(len, sizeof buf - 1);
    if (url) SDL_memcpy(buf, url, len);
    buf[url ? len : 0] = 0;
    link_percent_decode(buf);
    utf8_scrub(buf); /* "%C3" alone, or a character cut at the end */
    for (char *p = buf; *p; ++p) {
        if ((unsigned char)*p < 0x20) *p = ' '; /* a line break in the target */
    }
    if (SDL_strcmp(buf, app.hover_url) == 0) return;
    SDL_strlcpy(app.hover_url, buf, sizeof app.hover_url);
    app.dirty = true;
}

/* The hovered link's target in the preview's bottom-left corner (bottom
 * right while the mouse is near that corner), above the search bar. */
void link_status_draw(SDL_Renderer *r)
{
    if (!app.hover_url[0] || !app.fonts_ok || !app_viewer_visible() || app.help.shown) return;
    const float s = app_scale();
    const Theme *th = &app.view.theme;
    TTF_Font *font = fonts_get(FONT_REGULAR, 12.0f * s);
    if (!font) return;
    const SDL_FRect *vr = &app.viewer_rect;
    const float pad_x = SDL_floorf(8.0f * s), pad_y = SDL_floorf(4.0f * s);
    const float max_w = SDL_floorf(vr->w * 0.6f) - 2 * pad_x;
    if (max_w < 40.0f * s) return;

    /* Too long: cut at the end with an ellipsis, on a UTF-8 boundary. */
    char buf[sizeof app.hover_url + 4];
    SDL_strlcpy(buf, app.hover_url, sizeof app.hover_url);
    size_t len = SDL_strlen(buf);
    int fit_w = 0;
    size_t fit_len = 0;
    if (TTF_MeasureString(font, buf, len, (int)max_w, &fit_w, &fit_len) && fit_len < len) {
        int ell_w = 0, ell_h = 0;
        TTF_GetStringSize(font, "\xE2\x80\xA6", 0, &ell_w, &ell_h);
        TTF_MeasureString(font, buf, len, SDL_max(0, (int)max_w - ell_w), &fit_w, &fit_len);
        while (fit_len > 0 && ((unsigned char)buf[fit_len] & 0xC0) == 0x80) --fit_len;
        SDL_memcpy(buf + fit_len, "\xE2\x80\xA6", 4);
    }
    TTF_Text *t = TTF_CreateText(app.engine, font, buf, 0);
    if (!t) return;
    int tw = 0, tht = 0;
    TTF_GetTextSize(t, &tw, &tht);
    const float w = (float)tw + 2 * pad_x, h = (float)tht + 2 * pad_y;
    float bottom = vr->y + vr->h;
    if (app.search.active) bottom -= SDL_floorf(30.0f * s); /* the search bar */
    SDL_FRect box = {vr->x, bottom - h, w, h};
    float mx, my;
    SDL_GetMouseState(&mx, &my);
    app_to_pixels(&mx, &my);
    if (mx < box.x + box.w + 20.0f * s && my > box.y - 20.0f * s) {
        box.x = vr->x + vr->w - w; /* out of the mouse's way */
    }
    const float line = SDL_max(1.0f, SDL_floorf(s));
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_RenderFillRect(r, &box);
    SDL_FRect inner = {box.x + line, box.y + line, box.w - 2 * line, box.h - 2 * line};
    SDL_SetRenderDrawColor(r, th->code_bg.r, th->code_bg.g, th->code_bg.b, 0xFF);
    SDL_RenderFillRect(r, &inner);
    TTF_SetTextColor(t, th->muted.r, th->muted.g, th->muted.b, 0xFF);
    mdv_text_draw(t, box.x + pad_x, box.y + pad_y);
    TTF_DestroyText(t);
}

void toast_draw(SDL_Renderer *r)
{
    if (!app.toast.text[0] || !app.fonts_ok) return;
    if (SDL_GetTicks() >= app.toast.until) {
        app.toast.text[0] = '\0';
        return;
    }
    float scale = app_scale();
    TTF_Font *font = fonts_get(FONT_MEDIUM, 14.0f * scale);
    if (!font) return;
    TTF_Text *text = TTF_CreateText(app.engine, font, app.toast.text, 0);
    if (!text) return;
    int tw = 0, th = 0;
    TTF_GetTextSize(text, &tw, &th);
    const SDL_FRect *area = app.viewer_rect.w > 0 ? &app.viewer_rect : &app.editor_rect;
    float pad_x = 16 * scale, pad_y = 8 * scale;
    const float w = (float)tw, h = (float)th;
    SDL_FRect box = {area->x + SDL_floorf((area->w - w) * 0.5f) - pad_x,
                     area->y + area->h - h - 2 * pad_y - 24 * scale,
                     w + 2 * pad_x, h + 2 * pad_y};
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    if (app.dark) SDL_SetRenderDrawColor(r, 0xE6, 0xE6, 0xEA, 0xF0);
    else SDL_SetRenderDrawColor(r, 0x24, 0x27, 0x2E, 0xF0);
    SDL_RenderFillRect(r, &box);
    if (app.dark) TTF_SetTextColor(text, 0x1E, 0x1E, 0x2E, 0xFF);
    else TTF_SetTextColor(text, 0xFF, 0xFF, 0xFF, 0xFF);
    mdv_text_draw(text, box.x + pad_x, box.y + pad_y);
    TTF_DestroyText(text);
}

/* Tooltips: shown for a button the mouse has rested on for a moment,
 * hidden again by a click until the mouse moves to another button. */
#define TOOLTIP_DELAY_MS 600
static struct {
    const char *text;      /* current candidate */
    SDL_FRect anchor;
    Uint64 since;
    bool clicked;
} tip;

static Uint32 SDLCALL tooltip_due(void *userdata, SDL_TimerID id, Uint32 interval)
{
    (void)userdata; (void)id; (void)interval;
    app_chrome_changed(); /* posts a redraw */
    return 0;
}

void tooltip_hide_for_click(void) { tip.clicked = true; }

void tooltip_draw(SDL_Renderer *r)
{
    if (!app.fonts_ok || app.help.shown) return;
    SDL_FRect anchor;
    const char *text = chrome_tooltip(app.view.serif, app.dark, &anchor);
    static char tab_tip[1100];
    if (!text && app.tabs.count > 1 && app.tabbar.hover_part != TABPART_NONE) {
        const TabBar *tb = &app.tabbar;
        if (tb->hover_part == TABPART_PLUS) {
            anchor = tb->plus;
            text = "Open files in new tabs (Ctrl+O)";
        } else if (tb->hover >= 0 && tb->hover < app.tabs.count && tb->hover < tb->count) {
            if (tb->hover_part == TABPART_CLOSE) {
                anchor = tb->close[tb->hover];
                text = "Close (Ctrl+W)";
            } else {
                anchor = tb->rects[tb->hover];
                const char *p = app.tabs.v[tb->hover]->path;
                char *abs = p ? path_absolute(p) : NULL;
                SDL_strlcpy(tab_tip, abs ? abs : "New tab", sizeof tab_tip);
                SDL_free(abs);
                text = tab_tip;
            }
        }
    }
    int code_button = 0;
    if (!text && app_viewer_visible() && SDL_GetMouseFocus() == app.window &&
        (code_button = view_hovered_button_rect(&app.view, &anchor)) != 0) {
        anchor.x += app.viewer_rect.x;
        anchor.y += app.viewer_rect.y;
        static char diagram_tip[96];
        const char *site = code_button == 2 ? view_diagram_site(&app.view, app.view.hover_code) : NULL;
        if (code_button == 3) {
            text = view_shows_code(&app.view, app.view.hover_code) ? "Show the diagram" : "Show the code";
        } else if (site) {
            SDL_snprintf(diagram_tip, sizeof diagram_tip, "Open the diagram on %s", site);
            text = diagram_tip;
        } else {
            text = "Copy the code";
        }
    }
    const bool same = text && tip.text && SDL_strcmp(text, tip.text) == 0 &&
                      anchor.x == tip.anchor.x && anchor.y == tip.anchor.y;
    if (!same) {
        tip.text = text;
        tip.anchor = anchor;
        tip.clicked = false;
        tip.since = SDL_GetTicks();
        if (text) SDL_AddTimer(TOOLTIP_DELAY_MS + 10, tooltip_due, NULL);
        return;
    }
    if (!text || tip.clicked || SDL_GetTicks() - tip.since < TOOLTIP_DELAY_MS) return;

    const float s = app_scale();
    TTF_Font *font = fonts_get(FONT_REGULAR, 12.0f * s);
    if (!font) return;
    TTF_Text *t = TTF_CreateText(app.engine, font, text, 0);
    if (!t) return;
    int tw = 0, th = 0;
    TTF_GetTextSize(t, &tw, &th);
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    const float pad_x = SDL_roundf(8 * s), pad_y = SDL_roundf(4 * s), gap = SDL_roundf(6 * s);
    SDL_FRect box = {0, 0, (float)tw + 2 * pad_x, (float)th + 2 * pad_y};
    box.x = SDL_roundf(anchor.x + (anchor.w - box.w) * 0.5f);
    box.x = SDL_clamp(box.x, 4 * s, (float)w - box.w - 4 * s);
    box.y = anchor.y + anchor.h + gap;
    if (box.y + box.h > (float)h) box.y = anchor.y - gap - box.h;
    const Theme *thm = &app.view.theme;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, thm->rule.r, thm->rule.g, thm->rule.b, 0xFF);
    SDL_FRect border = {box.x - 1, box.y - 1, box.w + 2, box.h + 2};
    SDL_RenderFillRect(r, &border);
    SDL_SetRenderDrawColor(r, thm->code_bg.r, thm->code_bg.g, thm->code_bg.b, 0xFF);
    SDL_RenderFillRect(r, &box);
    TTF_SetTextColor(t, thm->text.r, thm->text.g, thm->text.b, 0xFF);
    mdv_text_draw(t, box.x + pad_x, box.y + pad_y);
    TTF_DestroyText(t);
}
