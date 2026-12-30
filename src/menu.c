/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "menu.h"
#include "state.h"
#include "stereo.h"

typedef enum {
    CONTINUE,
    SAVE,
    LOAD,
    CHEAT,
    GAME_GRAPHICS,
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

static const char *const labels[ITEMS] = {
    "Continue",   "Save",       "Load",  "Cheats",  "Graphics",      "Races",     "3D depth",
    "Widescreen", "Fullscreen", "Music", "Effects", "Center screen", "Main menu", "Quit"};
static const char *const views[VIEWS] = {"original", "native", "side by side", "anaglyph"};

enum { TOP = 34, STEP = 10, ROWS = 14, LEFT = 32, VALUE = 136, CHOICE_VALUE = 168 };
enum { PREVIEW_X = 200, PREVIEW_Y = 60 };
enum { PREVIEW_WIDTH = 96, PREVIEW_HEIGHT = 60, LETTER = 8, MESSAGE_MS = 2500 };

bool menu_init(Menu *m, Settings *settings, const char *saves)
{
    m->settings = settings;
    m->saves = saves;
    m->surface = SDL_CreateSurface(SCREEN_WIDTH, SCREEN_HEIGHT, SDL_PIXELFORMAT_RGBA32);
    m->renderer = m->surface ? SDL_CreateSoftwareRenderer(m->surface) : NULL;
    return m->renderer != NULL;
}

void menu_quit(Menu *m)
{
    SDL_DestroyRenderer(m->renderer);
    SDL_DestroySurface(m->surface);
}

void menu_path(const Menu *m, int number, char path[1200])
{
    snprintf(path, 1200, "%s/state-%d.wrf", m->saves, number);
}

void menu_name(int number, char name[16])
{
    if (number == QUICK_SAVE)
        snprintf(name, 16, "Quick");
    else
        snprintf(name, 16, "Save %d", number);
}

/* The settings of the page, or null if it has something else */
static const ChoiceInfo *choices(const Menu *m, int *count, int **values)
{
    if (m->at != MENU_CHEAT_PAGE && m->at != MENU_GRAPHICS_PAGE)
        return NULL;
    bool cheats = m->at == MENU_CHEAT_PAGE;
    *count = cheats ? (int)CHEATS : (int)GRAPHICS;
    *values = cheats ? m->settings->cheats : m->settings->graphics;
    return cheats ? cheat_info : graphics_info;
}

/* Rows above the states */
static int first_state(const Menu *m)
{
    return m->at == MENU_SAVE_PAGE;
}

/* Index of the state at the cursor, or -1 */
static int state_here(const Menu *m)
{
    int i = m->item - first_state(m);
    bool list = m->at == MENU_SAVE_PAGE || m->at == MENU_LOAD_PAGE;
    return list && i >= 0 && i < m->count ? i : -1;
}

/* Read the picture of the state at the cursor. */
static void look(Menu *m)
{
    char path[1200];
    int i = state_here(m);
    m->readable = false;
    if (i < 0)
        return;
    menu_path(m, m->states[i].number, path);
    m->readable = state_page(path, &m->page);
}

static int rows(const Menu *m)
{
    int count, *values;
    if (choices(m, &count, &values))
        return count + 1; // And one to reset all of them
    switch (m->at) {
    case MENU_SAVE_PAGE:
    case MENU_LOAD_PAGE:
        return first_state(m) + m->count;
    default:
        return ITEMS;
    }
}

void menu_refresh(Menu *m)
{
    m->count = 0;
    for (int n = 0; n <= LAST_SAVE; n++) {
        SDL_PathInfo info;
        char path[1200];
        menu_path(m, n, path);
        if (!SDL_GetPathInfo(path, &info))
            continue;
        int i = m->count++;
        for (; i > 0 && m->states[i - 1].time < info.modify_time; i--)
            m->states[i] = m->states[i - 1];
        m->states[i].number = n;
        m->states[i].time = info.modify_time;
    }
    m->item = SDL_clamp(m->item, 0, SDL_max(rows(m) - 1, 0));
    m->sure = false;
    look(m);
}

static void go(Menu *m, MenuPage page, int item)
{
    m->at = page;
    m->item = item;
    menu_refresh(m);
}

void menu_open(Menu *m)
{
    m->open = true;
    m->message_end = 0;
    SDL_zeroa(m->stick);
    go(m, MENU_MAIN_PAGE, CONTINUE);
}

/* The number after the highest one, or a gap. Returns -1 if all are used. */
static int free_number(const Menu *m)
{
    bool used[LAST_SAVE + 2] = {false};
    int last = QUICK_SAVE;
    for (int i = 0; i < m->count; i++) {
        used[m->states[i].number] = true;
        last = SDL_max(last, m->states[i].number);
    }
    if (last < LAST_SAVE)
        return last + 1;
    for (int n = QUICK_SAVE + 1; n <= LAST_SAVE; n++)
        if (!used[n])
            return n;
    return -1;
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
    return m->at != MENU_MAIN_PAGE || item != CENTER || m->headset;
}

static void move(Menu *m, int by)
{
    int count = rows(m);
    if (!count)
        return;
    do
        m->item = (m->item + by + count) % count;
    while (!shown(m, m->item));
    m->sure = false;
    look(m);
}

static MenuAction change_choice(const ChoiceInfo *c, int *v, int by)
{
    *v += by * c->step;
    if (c->values) // These start over.
        *v = *v > c->last ? c->first : *v < c->first ? c->last : *v;
    else
        *v = SDL_clamp(*v, c->first, c->last);
    return MENU_CHANGED;
}

static MenuAction change(Menu *m, int by)
{
    Settings *s = m->settings;
    int count, *values;
    const ChoiceInfo *info = choices(m, &count, &values);
    m->sure = false;
    if (info)
        return m->item < count ? change_choice(&info[m->item], &values[m->item], by) : MENU_NOTHING;
    if (m->at != MENU_MAIN_PAGE)
        return MENU_NOTHING;
    switch (m->item) {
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

static MenuAction choose_state(Menu *m)
{
    int i = state_here(m);
    if (m->at == MENU_LOAD_PAGE) {
        if (i < 0)
            return MENU_NOTHING;
        m->chosen = m->states[i].number;
        return MENU_LOAD;
    }
    if (i < 0) {
        m->chosen = free_number(m);
        if (m->chosen >= 0)
            return MENU_SAVE;
        menu_message(m, "All %d saves are used", LAST_SAVE);
        return MENU_NOTHING;
    }
    if (!m->sure) {
        m->sure = true;
        return MENU_NOTHING;
    }
    m->chosen = m->states[i].number;
    return MENU_SAVE;
}

static MenuAction choose(Menu *m)
{
    if (m->at == MENU_SAVE_PAGE || m->at == MENU_LOAD_PAGE)
        return choose_state(m);
    int count, *values;
    const ChoiceInfo *info = choices(m, &count, &values);
    if (info) {
        if (m->item < count)
            return info[m->item].values ? change(m, 1) : MENU_NOTHING;
        for (int i = 0; i < count; i++)
            values[i] = info[i].normal;
        return MENU_CHANGED;
    }
    if ((m->item == MAIN || m->item == QUIT) && !m->sure) {
        m->sure = true;
        return MENU_NOTHING;
    }
    switch (m->item) {
    case CONTINUE:
        return MENU_CLOSE;
    case SAVE:
        go(m, MENU_SAVE_PAGE, 0);
        return MENU_NOTHING;
    case LOAD:
        go(m, MENU_LOAD_PAGE, 0);
        return MENU_NOTHING;
    case CHEAT:
        go(m, MENU_CHEAT_PAGE, 0);
        return MENU_NOTHING;
    case GAME_GRAPHICS:
        go(m, MENU_GRAPHICS_PAGE, 0);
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

/* From a submenu to the item that leads there */
static MenuAction leave(Menu *m)
{
    static const Item items[] = {
        [MENU_SAVE_PAGE] = SAVE,
        [MENU_LOAD_PAGE] = LOAD,
        [MENU_CHEAT_PAGE] = CHEAT,
        [MENU_GRAPHICS_PAGE] = GAME_GRAPHICS,
    };
    if (m->at == MENU_MAIN_PAGE)
        return MENU_CLOSE;
    go(m, MENU_MAIN_PAGE, items[m->at]);
    return MENU_NOTHING;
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
        return leave(m);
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

static void setting(const Menu *m, int item, char out[32])
{
    const Settings *s = m->settings;
    int cheats = 0;
    *out = 0;
    switch (item) {
    case CHEAT:
        for (int i = 0; i < CHEATS; i++)
            cheats += s->cheats[i] != cheat_info[i].normal;
        if (cheats)
            snprintf(out, 32, "%d on", cheats);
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

static SDL_DateTime state_time(const Menu *m, int i)
{
    SDL_DateTime t;
    if (!SDL_TimeToDateTime(m->states[i].time, &t, true))
        SDL_zero(t);
    return t;
}

/* The text of a row and, with arrows if it can change, its value */
static void row(const Menu *m, int item, char label[32], char out[32])
{
    int count, *values;
    const ChoiceInfo *info = choices(m, &count, &values);
    *out = 0;
    if (m->at == MENU_MAIN_PAGE) {
        snprintf(label, 32, "%s", labels[item]);
        setting(m, item, out);
    } else if (info) {
        if (item == count) {
            snprintf(label, 32, m->at == MENU_CHEAT_PAGE ? "All off" : "Reset");
            return;
        }
        const ChoiceInfo *c = &info[item];
        int v = values[item];
        snprintf(label, 32, "%s", c->label);
        if (c->values)
            snprintf(out, 32, "%s", c->values[v]);
        else
            snprintf(out, 32, "%d%%", v);
    } else if (item < first_state(m))
        snprintf(label, 32, "New save");
    else {
        char name[16];
        SDL_DateTime t = state_time(m, item - first_state(m));
        menu_name(m->states[item - first_state(m)].number, name);
        snprintf(label, 32, "%-7s %02d-%02d %02d:%02d", name, t.month % 100, t.day % 100,
                 t.hour % 100, t.minute % 100);
    }
}

static void paint_preview(Menu *m)
{
    box(m, (SDL_FRect){PREVIEW_X - 1, PREVIEW_Y - 1, PREVIEW_WIDTH + 2, PREVIEW_HEIGHT + 2},
        0xa0a0a0, 255);
    box(m, (SDL_FRect){PREVIEW_X, PREVIEW_Y, PREVIEW_WIDTH, PREVIEW_HEIGHT}, 0, 255);
    if (!m->readable) { // Of another version, or damaged
        text(m, PREVIEW_X + (PREVIEW_WIDTH - 10 * LETTER) / 2, PREVIEW_Y + 26, 0x808080,
             "unreadable");
        return;
    }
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
        static const char *const titles[] = {"World Rally Fever", "Save", "Load", "Cheats",
                                             "Graphics"};
        const char *title = titles[m->at];
        text(m, (SCREEN_WIDTH - (int)SDL_strlen(title) * LETTER) / 2, 18, 0xffb020, title);
        int count = rows(m), first = SDL_clamp(m->item - ROWS / 2, 0, SDL_max(count - ROWS, 0));
        if (!count)
            text(m, LEFT, TOP, 0x9090b0, "No saves yet");
        for (int i = first, y = TOP; i < count && y < TOP + ROWS * STEP; i++) {
            if (!shown(m, i))
                continue;
            bool chosen = i == m->item;
            uint32_t color = chosen ? 0xffffff : 0x9090b0;
            char label[32], v[32], line[40];
            row(m, i, label, v);
            if (chosen)
                text(m, LEFT - 12, y, 0xff6010, ">");
            text(m, LEFT, y, color,
                 chosen && m->sure ? m->at == MENU_SAVE_PAGE ? "Replace it?" : "Really?" : label);
            bool arrows = chosen && !(m->at == MENU_MAIN_PAGE && i == CHEAT);
            snprintf(line, sizeof line, arrows ? "<%s>" : " %s", v);
            if (*v)
                text(m, (m->at == MENU_MAIN_PAGE ? VALUE : CHOICE_VALUE) - LETTER, y, color, line);
            y += STEP;
        }
        if (state_here(m) >= 0)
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
