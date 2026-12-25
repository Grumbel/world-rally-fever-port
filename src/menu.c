/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "menu.h"
#include "state.h"
#include "stereo.h"

typedef enum {
    CONTINUE,
    SAVE,
    LOAD,
    VIEW,
    DEPTH,
    WIDE,
    FULLSCREEN,
    MUSIC,
    EFFECTS,
    CENTER,
    MAIN,
    QUIT,
    ITEMS
} Item;

static const char *const labels[ITEMS] = {"Continue", "Save state",    "Load state", "Races",
                                          "3D depth", "Widescreen",    "Fullscreen", "Music",
                                          "Effects",  "Center screen", "Main menu",  "Quit"};
static const char *const views[VIEWS] = {"original", "native", "side by side", "anaglyph"};

enum { TOP = 36, STEP = 12, LEFT = 32, VALUE = 136, PREVIEW_X = 200, PREVIEW_Y = 92 };
enum { PREVIEW_WIDTH = 96, PREVIEW_HEIGHT = 60, LETTER = 8, MESSAGE_MS = 2500 };

bool menu_init(Menu *m, Settings *settings)
{
    m->settings = settings;
    m->surface = SDL_CreateSurface(SCREEN_WIDTH, SCREEN_HEIGHT, SDL_PIXELFORMAT_RGBA32);
    m->renderer = m->surface ? SDL_CreateSoftwareRenderer(m->surface) : NULL;
    return m->renderer != NULL;
}

void menu_quit(Menu *m)
{
    SDL_DestroyRenderer(m->renderer);
    SDL_DestroySurface(m->surface);
}

void menu_open(Menu *m)
{
    m->open = true;
    m->sure = false;
    m->item = CONTINUE;
    m->message_end = 0;
    SDL_zeroa(m->stick);
}

void menu_look(Menu *m, const char *path)
{
    SDL_PathInfo info;
    SDL_DateTime t;
    m->used = SDL_GetPathInfo(path, &info) && state_page(path, &m->page);
    m->sure = false;
    if (!m->used || !SDL_TimeToDateTime(info.modify_time, &t, true))
        SDL_zero(t);
    snprintf(m->date, sizeof m->date, "%04d-%02d-%02d", t.year % 10000, t.month % 100, t.day % 100);
    snprintf(m->time, sizeof m->time, "%02d:%02d", t.hour % 100, t.minute % 100);
}

void menu_message(Menu *m, const char *format, ...)
{
    va_list list;
    va_start(list, format);
    vsnprintf(m->message, sizeof m->message, format, list);
    va_end(list);
    m->message_end = SDL_GetTicks() + MESSAGE_MS;
}

static bool shown(const Menu *m, int item)
{
    return item != CENTER || m->headset;
}

static void move(Menu *m, int by)
{
    do
        m->item = (m->item + by + ITEMS) % ITEMS;
    while (!shown(m, m->item));
    m->sure = false;
}

static MenuAction change(Menu *m, int by)
{
    Settings *s = m->settings;
    m->sure = false;
    switch (m->item) {
    case SAVE:
    case LOAD:
        s->slot = (s->slot - 1 + by + SLOTS) % SLOTS + 1;
        break;
    case VIEW:
        s->view = (s->view + by + VIEWS) % VIEWS;
        break;
    case DEPTH:
        s->depth = SDL_clamp(s->depth + 10 * by, 0, MAX_DEPTH);
        break;
    case WIDE:
        s->wide = !s->wide;
        break;
    case FULLSCREEN:
        s->fullscreen = !s->fullscreen;
        break;
    case MUSIC:
        s->music = SDL_clamp(s->music + by, 0, LOUDEST);
        break;
    case EFFECTS:
        s->effects = SDL_clamp(s->effects + by, 0, LOUDEST);
        break;
    default:
        return MENU_NOTHING;
    }
    return MENU_CHANGED;
}

static MenuAction choose(Menu *m)
{
    bool ask = (m->item == SAVE && m->used) || m->item == MAIN || m->item == QUIT;
    if (ask && !m->sure) {
        m->sure = true;
        return MENU_NOTHING;
    }
    switch (m->item) {
    case CONTINUE:
        return MENU_CLOSE;
    case SAVE:
        return MENU_SAVE;
    case LOAD:
        if (m->used)
            return MENU_LOAD;
        menu_message(m, "Slot %d is empty", m->settings->slot);
        return MENU_NOTHING;
    case CENTER:
        return MENU_CENTER;
    case MAIN:
        return MENU_MAIN;
    case QUIT:
        return MENU_QUIT;
    case VIEW:
    case WIDE:
    case FULLSCREEN:
        return change(m, 1);
    default:
        return MENU_NOTHING;
    }
}

static MenuAction stick(Menu *m, int axis, int value)
{
    enum { PRESS = 20000, RELEASE = 12000 };
    int old = m->stick[axis], limit = old ? RELEASE : PRESS;
    int next = value > limit ? 1 : value < -limit ? -1 : 0;
    m->stick[axis] = next;
    if (next == old || !next)
        return MENU_NOTHING;
    if (axis == SDL_GAMEPAD_AXIS_LEFTX)
        return change(m, next);
    move(m, next);
    return MENU_NOTHING;
}

MenuAction menu_event(Menu *m, const SDL_Event *e)
{
    int key = 0;
    if (e->type == SDL_EVENT_KEY_DOWN) {
        key = e->key.scancode;
        bool arrow = key == SDL_SCANCODE_UP || key == SDL_SCANCODE_DOWN ||
                     key == SDL_SCANCODE_LEFT || key == SDL_SCANCODE_RIGHT;
        if (e->key.repeat && !arrow)
            return MENU_NOTHING;
    } else if (e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        switch (e->gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            key = SDL_SCANCODE_UP;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            key = SDL_SCANCODE_DOWN;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            key = SDL_SCANCODE_LEFT;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            key = SDL_SCANCODE_RIGHT;
            break;
        case SDL_GAMEPAD_BUTTON_SOUTH:
        case SDL_GAMEPAD_BUTTON_START:
            key = SDL_SCANCODE_RETURN;
            break;
        case SDL_GAMEPAD_BUTTON_EAST:
        case SDL_GAMEPAD_BUTTON_BACK:
            key = SDL_SCANCODE_ESCAPE;
            break;
        }
    } else if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
               (e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX || e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY))
        return stick(m, e->gaxis.axis, e->gaxis.value);
    switch (key) {
    case SDL_SCANCODE_UP:
        move(m, -1);
        break;
    case SDL_SCANCODE_DOWN:
        move(m, 1);
        break;
    case SDL_SCANCODE_LEFT:
        return change(m, -1);
    case SDL_SCANCODE_RIGHT:
        return change(m, 1);
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
    case SDL_SCANCODE_SPACE:
        return choose(m);
    case SDL_SCANCODE_ESCAPE:
        return MENU_CLOSE;
    }
    return MENU_NOTHING;
}

static void text(Menu *m, int x, int y, uint32_t color, const char *s)
{
    SDL_SetRenderDrawColor(m->renderer, 0, 0, 0, 255);
    SDL_RenderDebugText(m->renderer, x + 1, y + 1, s);
    SDL_SetRenderDrawColor(m->renderer, color >> 16, color >> 8, color, 255);
    SDL_RenderDebugText(m->renderer, x, y, s);
}

static void box(Menu *m, SDL_FRect r, uint32_t color, int alpha)
{
    SDL_SetRenderDrawColor(m->renderer, color >> 16, color >> 8, color, alpha);
    SDL_RenderFillRect(m->renderer, &r);
}

static void value(const Menu *m, int item, char out[32])
{
    const Settings *s = m->settings;
    *out = 0;
    switch (item) {
    case SAVE:
    case LOAD:
        snprintf(out, 32, "Slot %d", s->slot);
        break;
    case VIEW:
        snprintf(out, 32, "%s", views[s->view]);
        break;
    case DEPTH:
        snprintf(out, 32, "%d%%", s->depth);
        break;
    case WIDE:
    case FULLSCREEN:
        snprintf(out, 32, "%s", (item == WIDE ? s->wide : s->fullscreen) ? "on" : "off");
        break;
    case MUSIC:
    case EFFECTS:
        snprintf(out, 32, "%d", item == MUSIC ? s->music : s->effects);
        break;
    }
}

static void paint_preview(Menu *m)
{
    box(m, (SDL_FRect){PREVIEW_X - 1, PREVIEW_Y - 1, PREVIEW_WIDTH + 2, PREVIEW_HEIGHT + 2},
        0xa0a0a0, 255);
    box(m, (SDL_FRect){PREVIEW_X, PREVIEW_Y, PREVIEW_WIDTH, PREVIEW_HEIGHT}, 0, 255);
    if (!m->used) {
        text(m, PREVIEW_X + (PREVIEW_WIDTH - 5 * LETTER) / 2, PREVIEW_Y + 26, 0x808080, "empty");
        return;
    }
    text(m, PREVIEW_X + 8, PREVIEW_Y + PREVIEW_HEIGHT + 5, 0xc0c0c0, m->date);
    text(m, PREVIEW_X + 28, PREVIEW_Y + PREVIEW_HEIGHT + 15, 0xc0c0c0, m->time);
    SDL_FlushRenderer(m->renderer);
    // Averages of the pixels that each one covers
    for (int y = 0; y < PREVIEW_HEIGHT; y++)
        for (int x = 0; x < PREVIEW_WIDTH; x++) {
            int sum[3] = {0}, n = 0;
            for (int v = y * SCREEN_HEIGHT / PREVIEW_HEIGHT;
                 v < (y + 1) * SCREEN_HEIGHT / PREVIEW_HEIGHT; v++)
                for (int u = x * SCREEN_WIDTH / PREVIEW_WIDTH;
                     u < (x + 1) * SCREEN_WIDTH / PREVIEW_WIDTH; u++, n++)
                    for (int i = 0; i < 3; i++)
                        sum[i] += m->page.palette[m->page.pixels[v * SCREEN_WIDTH + u] * 3 + i];
            uint8_t *out = (uint8_t *)m->surface->pixels + (PREVIEW_Y + y) * m->surface->pitch +
                           (PREVIEW_X + x) * 4;
            for (int i = 0; i < 3; i++)
                out[i] = sum[i] * 255 / (63 * n);
        }
}

const void *menu_paint(Menu *m)
{
    bool message = SDL_GetTicks() < m->message_end;
    if (!m->open && !message)
        return NULL;
    SDL_SetRenderDrawBlendMode(m->renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(m->renderer, 0, 0, 0, 0);
    SDL_RenderClear(m->renderer);
    if (m->open) {
        box(m, (SDL_FRect){16, 10, 288, 180}, 0x101030, 216);
        text(m, (SCREEN_WIDTH - 17 * LETTER) / 2, 18, 0xffb020, "World Rally Fever");
        for (int i = 0, y = TOP; i < ITEMS; i++) {
            if (!shown(m, i))
                continue;
            bool chosen = i == m->item;
            uint32_t color = chosen ? 0xffffff : 0x9090b0;
            char v[32], line[40];
            value(m, i, v);
            if (chosen)
                text(m, LEFT - 12, y, 0xff6010, ">");
            text(m, LEFT, y, color,
                 chosen && m->sure ? i == SAVE ? "Replace it?" : "Really?" : labels[i]);
            snprintf(line, sizeof line, chosen ? "<%s>" : " %s", v);
            if (*v)
                text(m, VALUE - LETTER, y, color, line);
            y += STEP;
        }
        if (m->item == SAVE || m->item == LOAD)
            paint_preview(m);
    }
    if (message) {
        int width = SDL_strlen(m->message) * LETTER;
        SDL_FRect r = {(SCREEN_WIDTH - width) / 2 - 6, 176, width + 12, 14};
        box(m, r, 0x101030, 232);
        text(m, r.x + 6, r.y + 3, 0xffffff, m->message);
    }
    SDL_FlushRenderer(m->renderer);
    return m->surface->pixels;
}
