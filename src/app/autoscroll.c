/*
 * Middle-click autoscroll in the preview (see autoscroll.h).
 */
#include "autoscroll.h"

#define DEAD 15.0f /* points around the mark that do not scroll */

/* The mouse in window pixels, also when it is outside the window. */
static void mouse_pixels(SDL_Window *w, float *x, float *y)
{
    if (SDL_GetMouseFocus() == w) {
        SDL_GetMouseState(x, y);
    } else {
        int wx = 0, wy = 0;
        SDL_GetGlobalMouseState(x, y);
        SDL_GetWindowPosition(w, &wx, &wy);
        *x -= (float)wx;
        *y -= (float)wy;
    }
    const float density = SDL_GetWindowPixelDensity(w);
    *x *= density;
    *y *= density;
}

/* Mouse distance from the mark, in points: negative above it. */
static float offset(const Autoscroll *a, SDL_Window *w, float scale)
{
    float x, y;
    mouse_pixels(w, &x, &y);
    return (y - a->y) / scale;
}

bool autoscroll_start(Autoscroll *a, const View *v, float x, float y)
{
    if (!v->doc || v->doc->error || v->doc->block_count == 0) return false;
    if (v->content_height <= v->height + 1 && !view_layout_pending(v)) return false;
    a->active = true;
    a->held = true;
    a->dragged = false;
    a->x = x;
    a->y = y;
    a->tick = SDL_GetTicksNS();
    return true;
}

void autoscroll_stop(Autoscroll *a)
{
    a->active = false;
    a->held = false;
}

float autoscroll_step(Autoscroll *a, SDL_Window *w, float scale)
{
    if (!a->active) return 0;
    const Uint64 now = SDL_GetTicksNS();
    float dt = (float)(now - a->tick) / 1e9f;
    a->tick = now;
    if (dt > 0.05f) dt = 0.05f; /* after a stall, no sudden jump */
    const float d = offset(a, w, scale);
    const float past = SDL_fabsf(d) - DEAD;
    if (past <= 0) return 0;
    if (a->held) a->dragged = true;
    /* Points per second: gentle near the mark, quick far from it. */
    const float speed = past * 4.0f + past * past * 0.015f;
    return (d < 0 ? -speed : speed) * dt * scale;
}

SDL_SystemCursor autoscroll_cursor(const Autoscroll *a, SDL_Window *w, float scale)
{
    const float d = offset(a, w, scale);
    return d < -DEAD ? SDL_SYSTEM_CURSOR_N_RESIZE
         : d > DEAD  ? SDL_SYSTEM_CURSOR_S_RESIZE
                     : SDL_SYSTEM_CURSOR_NS_RESIZE;
}

bool autoscroll_event(Autoscroll *a, const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_MOUSE_BUTTON_DOWN: /* any click ends it, and only that */
        autoscroll_stop(a);
        return true;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button == SDL_BUTTON_MIDDLE && a->held) {
            a->held = false;
            /* Held and dragged: scrolling ends with the release. */
            if (a->dragged) autoscroll_stop(a);
        }
        return true;
    case SDL_EVENT_MOUSE_MOTION:
        return true;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        autoscroll_stop(a);
        return false;
    default:
        return false;
    }
}

static SDL_FColor fcolor(SDL_Color c, float alpha)
{
    return (SDL_FColor){c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, alpha};
}

/* A round badge with arrows up and down; the one against the scrolling
 * direction dimmed. */
void autoscroll_draw(const Autoscroll *a, SDL_Renderer *r, const Theme *th, SDL_Window *w, float scale)
{
    if (!a->active) return;
    const float s = scale;
    const float cx = SDL_floorf(a->x) + 0.5f, cy = SDL_floorf(a->y) + 0.5f;
    const float rad = 15.0f * s, edge = SDL_max(1.0f, SDL_floorf(s));
    enum { SEG = 40 };
    SDL_Vertex vtx[2 * (SEG + 1) + 1];
    int idx[6 * SEG];
    const SDL_FColor ring = fcolor(th->muted, 0.9f);
    const SDL_FColor fill = fcolor(th->bg, 0.92f);
    const SDL_FColor ink = fcolor(th->text, 0.85f);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    /* Disc: a fan around the centre (vertex 0). */
    int nv = 0, ni = 0;
    vtx[nv++] = (SDL_Vertex){{cx, cy}, fill, {0, 0}};
    for (int i = 0; i <= SEG; ++i) {
        const float t = (float)i * 2.0f * SDL_PI_F / SEG;
        vtx[nv++] = (SDL_Vertex){{cx + SDL_cosf(t) * (rad - edge), cy + SDL_sinf(t) * (rad - edge)}, fill, {0, 0}};
    }
    for (int i = 0; i < SEG; ++i) {
        idx[ni++] = 0;
        idx[ni++] = 1 + i;
        idx[ni++] = 2 + i;
    }
    SDL_RenderGeometry(r, NULL, vtx, nv, idx, ni);

    /* The ring around it. */
    nv = ni = 0;
    for (int i = 0; i <= SEG; ++i) {
        const float t = (float)i * 2.0f * SDL_PI_F / SEG, c = SDL_cosf(t), sn = SDL_sinf(t);
        vtx[nv++] = (SDL_Vertex){{cx + c * (rad - edge), cy + sn * (rad - edge)}, ring, {0, 0}};
        vtx[nv++] = (SDL_Vertex){{cx + c * rad, cy + sn * rad}, ring, {0, 0}};
    }
    for (int i = 0; i < SEG; ++i) {
        const int k = 2 * i;
        idx[ni++] = k; idx[ni++] = k + 1; idx[ni++] = k + 2;
        idx[ni++] = k + 1; idx[ni++] = k + 3; idx[ni++] = k + 2;
    }
    SDL_RenderGeometry(r, NULL, vtx, nv, idx, ni);

    /* Arrows and a dot in the middle. */
    const float d = offset(a, w, scale);
    const float aw = 5.0f * s, ah = 5.0f * s, gap = 4.0f * s, dot = 1.6f * s;
    SDL_FColor up = ink, down = ink;
    if (d < -DEAD) down.a = 0.35f;
    else if (d > DEAD) up.a = 0.35f;
    nv = ni = 0;
    vtx[nv++] = (SDL_Vertex){{cx, cy - gap - ah}, up, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx - aw, cy - gap}, up, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx + aw, cy - gap}, up, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx, cy + gap + ah}, down, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx + aw, cy + gap}, down, {0, 0}};
    vtx[nv++] = (SDL_Vertex){{cx - aw, cy + gap}, down, {0, 0}};
    for (int i = 0; i < 6; ++i) idx[ni++] = i;
    SDL_RenderGeometry(r, NULL, vtx, nv, idx, ni);
    const SDL_FRect sq = {cx - dot, cy - dot, 2 * dot, 2 * dot};
    SDL_SetRenderDrawColorFloat(r, ink.r, ink.g, ink.b, ink.a);
    SDL_RenderFillRect(r, &sq);
}
