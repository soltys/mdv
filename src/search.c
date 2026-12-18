/* Preview search: incremental, Vim-style keys. */
#include "search.h"
#include "app.h"
#include "fonts.h"
#include "overlays.h"
#include "text.h"
#include "theme.h"

void search_begin(bool backward)
{
    if (!app.view.doc) return;
    app.search.active = true;
    app.search.back = backward;
    app.search.query[0] = '\0';
    app.search.found = false;
    app.search.origin = view_top_pos(&app.view);
    app.search.scroll0 = app.view.scroll;
    app.dirty = true;
}

/* Incremental: every change searches again from where the search began. */
static void search_update(void)
{
    view_set_highlight(&app.view, app.search.query);
    if (app.search.query[0] &&
        view_search(&app.view, app.search.query, app.search.origin, !app.search.back, NULL,
                    &app.search.index, &app.search.total)) {
        app.search.found = true;
    } else {
        app.search.found = false;
        app.search.index = app.search.total = 0;
        view_select_clear(&app.view);
        view_scroll_to(&app.view, app.search.scroll0);
    }
    app.viewer_scrolled = true;
    app.dirty = true;
}

void search_end(bool keep)
{
    app.search.active = false;
    if (keep && app.search.query[0]) {
        SDL_strlcpy(app.search.last, app.search.query, sizeof app.search.last);
        app.search.last_back = app.search.back;
        char msg[300];
        if (!app.search.found) SDL_snprintf(msg, sizeof msg, "Not found: %s", app.search.query);
        else if (app.search.total > 1) {
            SDL_snprintf(msg, sizeof msg, "Match %d of %d  \xC2\xB7  F3 or n: next, Shift+F3 or N: previous",
                         app.search.index, app.search.total);
        } else {
            SDL_snprintf(msg, sizeof msg, "Match 1 of 1");
        }
        /* Longer than usual: there is a hint to read. */
        toast_show_ms(msg, app.search.found && app.search.total > 1 ? 3500 : 1500);
    } else {
        view_set_highlight(&app.view, NULL);
        view_select_clear(&app.view);
        view_scroll_to(&app.view, app.search.scroll0);
        app.viewer_scrolled = true;
    }
    app.dirty = true;
}

/* n / N: the next match in the search's direction, or against it. */
void search_next(bool reverse)
{
    if (!app.search.last[0]) return;
    view_set_highlight(&app.view, app.search.last);
    const bool forward = app.search.last_back == reverse;
    SelPos from;
    if (view_has_selection(&app.view)) {
        from = view_selection_start(&app.view);
        if (forward) from.off += 1; /* past the current match */
    } else {
        from = view_top_pos(&app.view);
    }
    bool wrapped = false;
    int index = 0, total = 0;
    if (view_search(&app.view, app.search.last, from, forward, &wrapped, &index, &total)) {
        char msg[160];
        SDL_snprintf(msg, sizeof msg, "Match %d of %d%s", index, total,
                     !wrapped ? "" : forward ? " (hit bottom, continuing at top)"
                                             : " (hit top, continuing at bottom)");
        toast_show(msg);
    } else {
        char msg[300];
        SDL_snprintf(msg, sizeof msg, "Not found: %s", app.search.last);
        toast_show(msg);
    }
    app.viewer_scrolled = true;
    app.dirty = true;
}

void search_key(const SDL_KeyboardEvent *k)
{
    switch (k->key) {
    case SDLK_ESCAPE:
        search_end(false);
        break;
    case SDLK_RETURN: case SDLK_KP_ENTER:
        search_end(true);
        break;
    case SDLK_BACKSPACE: {
        size_t n = SDL_strlen(app.search.query);
        if (n == 0) { search_end(false); break; }
        while (n > 0 && ((unsigned char)app.search.query[n - 1] & 0xC0) == 0x80) --n; /* UTF-8 */
        app.search.query[n > 0 ? n - 1 : 0] = '\0';
        search_update();
        break;
    }
    default:
        break; /* the text arrives as SDL_EVENT_TEXT_INPUT */
    }
}

void search_text(const char *text)
{
    SDL_strlcat(app.search.query, text, sizeof app.search.query);
    search_update();
}

/* "/query" along the bottom of the preview while typing a search. */
void search_draw_bar(SDL_Renderer *r)
{
    if (!app.search.active || !app.fonts_ok || !app_viewer_visible()) return;
    const float s = app_scale();
    const Theme *th = &app.view.theme;
    TTF_Font *font = fonts_get(FONT_MONO, 14.0f * s);
    if (!font) return;
    const float h = SDL_floorf(30.0f * s);
    const SDL_FRect *vr = &app.viewer_rect;
    SDL_FRect bar = {vr->x, vr->y + vr->h - h, vr->w, h};
    SDL_SetRenderDrawColor(r, th->code_bg.r, th->code_bg.g, th->code_bg.b, 0xFF);
    SDL_RenderFillRect(r, &bar);
    SDL_SetRenderDrawColor(r, th->rule.r, th->rule.g, th->rule.b, 0xFF);
    SDL_FRect line = {bar.x, bar.y, bar.w, SDL_max(1.0f, SDL_floorf(s))};
    SDL_RenderFillRect(r, &line);

    char buf[300];
    SDL_snprintf(buf, sizeof buf, "%c%s", app.search.back ? '?' : '/', app.search.query);
    TTF_Text *t = TTF_CreateText(app.engine, font, buf, 0);
    if (!t) return;
    int tw = 0, tht = 0;
    TTF_GetTextSize(t, &tw, &tht);
    const float x = bar.x + 12.0f * s, y = bar.y + SDL_floorf((h - (float)tht) * 0.5f);
    TTF_SetTextColor(t, th->text.r, th->text.g, th->text.b, 0xFF);
    mdv_text_draw(t, x, y);
    TTF_DestroyText(t);
    SDL_FRect caret = {x + (float)tw + 1.0f, y, SDL_max(2.0f, SDL_floorf(2.0f * s)), (float)tht};
    SDL_SetRenderDrawColor(r, th->accent.r, th->accent.g, th->accent.b, 0xFF);
    SDL_RenderFillRect(r, &caret);
    if (app.search.query[0]) {
        /* Right end: "3 of 12" (which match is selected, how many there are). */
        char count[48];
        if (app.search.found) SDL_snprintf(count, sizeof count, "%d of %d", app.search.index, app.search.total);
        else SDL_strlcpy(count, "no match", sizeof count);
        TTF_Text *m = TTF_CreateText(app.engine, font, count, 0);
        if (m) {
            int mw = 0, mh = 0;
            TTF_GetTextSize(m, &mw, &mh);
            TTF_SetTextColor(m, th->muted.r, th->muted.g, th->muted.b, 0xFF);
            mdv_text_draw(m, bar.x + bar.w - (float)mw - 12.0f * s, y);
            TTF_DestroyText(m);
        }
    }
}
