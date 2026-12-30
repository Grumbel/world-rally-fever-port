/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Checks that need no game data. */
#undef NDEBUG
#include "bytes.h"
#include "input.h"
#include "menu.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

enum { BASE = 0x220 };

static void dsp(Sound *s, uint8_t v)
{
    sound_out(s, BASE + 0xc, v, 0);
}

static void test_sound(void)
{
    static uint8_t mem[1 << 20];
    static Sound s;
    s.mem = mem;
    sound_reset(&s);
    sound_out(&s, BASE + 6, 1, 0);
    sound_out(&s, BASE + 6, 0, 0);
    assert(sound_in(&s, BASE + 0xa) == 0xaa);

    // What the races do: 16 bits through byte channel 1, with 0, 1 and 3 enabled
    sound_out(&s, BASE + 4, 0x81, 0);
    sound_out(&s, BASE + 5, 0x0b, 0);
    sound_out(&s, 0x0c, 0, 0);
    const uint8_t dma[][2] = {{2, 0x20}, {2, 0x02}, {3, 0xd7}, {3, 0x09}, {0x83, 1}};
    for (unsigned i = 0; i < 5; i++)
        sound_out(&s, dma[i][0], dma[i][1], 0);
    assert(s.dma[1].address == 0x220 && s.dma[1].count == 0x9d7 && s.dma[1].page == 1);
    const uint8_t play[] = {0x41, 0xac, 0x44, 0xb6, 0x10, 0x75, 0x02};
    for (unsigned i = 0; i < sizeof play; i++)
        dsp(&s, play[i]);
    assert(s.channel == 1 && s.wide && s.sign && !s.stereo && s.repeat);
    assert(s.rate == 44100 && s.block == 630);
    uint64_t block = 630 * SDL_NS_PER_SECOND / 44100;
    assert(!sound_tick(&s, block - 1));
    assert(sound_tick(&s, block));
    assert(!sound_tick(&s, block + 1));
    assert(sound_tick(&s, 2 * block));
}

static void test_input(void)
{
    static Guest g;
    static Input in = {.guest = &g};
    g.lock = SDL_CreateMutex();
    uint8_t config[68] = {[0x0d] = 0x48, 0x50, 0x4b, 0x4d, 0x2c, 0x36};
    input_bind(&in, config, sizeof config);
    assert(in.bound[ACCELERATE] == 0x48 && in.bound[WEAPON] == 0x2c && in.bound[JUMP] == 0x36);

    SDL_Event e = {
        .gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .button = SDL_GAMEPAD_BUTTON_SOUTH}};
    input_event(&in, &e);
    assert(in.held[0x1c] == 1); // Enter in a menu
    // The race starts before the release, which must still reach Enter.
    SDL_SetAtomicInt(&g.racing, 1);
    e.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    input_event(&in, &e);
    assert(!in.held[0x1c]);
    e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    input_event(&in, &e);
    assert(in.held[0x2c] == 1 && !in.held[0x1c]); // The chosen key in a race
    input_release(&in);
    assert(!in.held[0x2c]);

    // Trigger and button hold the same key.
    SDL_Event t = {.gaxis = {.type = SDL_EVENT_GAMEPAD_AXIS_MOTION,
                             .axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                             .value = 32767}};
    input_event(&in, &t);
    e.gbutton.button = SDL_GAMEPAD_BUTTON_WEST;
    input_event(&in, &e);
    t.gaxis.value = 0;
    input_event(&in, &t);
    assert(in.held[0x48] == 1);
}

static MenuAction press(Menu *m, SDL_Scancode key)
{
    SDL_Event e = {.key = {.type = SDL_EVENT_KEY_DOWN, .scancode = key, .down = true}};
    return menu_event(m, &e);
}

static void touch(const char *directory, int number, int seconds)
{
    char path[1200];
    struct timespec times[2] = {{.tv_sec = seconds}, {.tv_sec = seconds}};
    snprintf(path, sizeof path, "%s/state-%d.wrf", directory, number);
    int fd = open(path, O_CREAT | O_WRONLY, 0600);
    assert(fd >= 0 && !futimens(fd, times));
    close(fd);
}

static void test_menu(void)
{
    static Menu m;
    Settings s = settings_default, read = settings_default;
    char directory[] = "/tmp/wrf-unit-XXXXXX", path[1200];
    assert(mkdtemp(directory));
    assert(menu_init(&m, &s, directory));
    assert(!menu_paint(&m));
    menu_open(&m);
    assert(menu_paint(&m));
    press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_RETURN);
    assert(m.at == MENU_SAVE_PAGE && !m.count);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_SAVE && m.chosen == 1);
    press(&m, SDL_SCANCODE_ESCAPE);
    assert(m.at == MENU_MAIN_PAGE);
    press(&m, SDL_SCANCODE_DOWN); // Nothing to load
    press(&m, SDL_SCANCODE_RETURN);
    assert(m.at == MENU_LOAD_PAGE && menu_paint(&m));
    press(&m, SDL_SCANCODE_DOWN);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_NOTHING);

    // The newest comes first. Replacing one takes a second press.
    touch(directory, 0, 3000);
    touch(directory, 2, 1000);
    touch(directory, 5, 2000);
    menu_open(&m);
    press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_RETURN);
    assert(m.count == 3 && m.states[0].number == 0 && m.states[2].number == 2);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_SAVE && m.chosen == 6);
    press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_DOWN);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_NOTHING && menu_paint(&m));
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_SAVE && m.chosen == 5);
    // A gap when the highest number is in use
    touch(directory, LAST_SAVE, 500);
    menu_open(&m);
    press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_RETURN);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_SAVE && m.chosen == 1);
    for (int i = 0; i <= LAST_SAVE; i++) {
        menu_path(&m, i, path);
        unlink(path);
    }

    // Cheats: a switch, a number with limits, and all off
    menu_open(&m);
    for (int i = 0; i < 3; i++)
        press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_RETURN);
    assert(m.at == MENU_CHEAT_PAGE);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_CHANGED && s.cheats[CHEAT_CREDITS] == 1);
    press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_LEFT);
    assert(s.cheats[CHEAT_SPEED] == 100);
    press(&m, SDL_SCANCODE_RIGHT);
    assert(s.cheats[CHEAT_SPEED] == 110 && menu_paint(&m));
    Settings cheating = s;
    press(&m, SDL_SCANCODE_UP);
    press(&m, SDL_SCANCODE_UP);
    press(&m, SDL_SCANCODE_UP);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_CHANGED);
    assert(!memcmp(&s, &settings_default, sizeof s));

    // Graphics: these start over at their first value, which may not be zero.
    menu_open(&m);
    for (int i = 0; i < 4; i++)
        press(&m, SDL_SCANCODE_DOWN);
    press(&m, SDL_SCANCODE_RETURN);
    assert(m.at == MENU_GRAPHICS_PAGE);
    press(&m, SDL_SCANCODE_DOWN);
    assert(press(&m, SDL_SCANCODE_RIGHT) == MENU_CHANGED && s.graphics[GRAPHICS_PAN] == 1);
    assert(menu_paint(&m));
    uint8_t config[68] = {[0x3b] = 3, 3, 4, 1, 1, 1, 1};
    assert(graphics_write(s.graphics, config, sizeof config));
    assert(config[0x3b] == 3 && config[0x3c] == 1 && config[0x3d] == 4 && config[0x41] == 1);
    assert(!graphics_write(s.graphics, config, sizeof config));
    config[0x3c] = 0; // Out of range
    config[0x40] = 0;
    graphics_read(s.graphics, config, sizeof config);
    assert(s.graphics[GRAPHICS_PAN] == 1 && !s.graphics[GRAPHICS_DUST]);
    press(&m, SDL_SCANCODE_UP);
    press(&m, SDL_SCANCODE_UP);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_CHANGED);
    assert(!memcmp(&s, &settings_default, sizeof s));

    menu_open(&m);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_CLOSE);
    press(&m, SDL_SCANCODE_UP);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_NOTHING);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_QUIT);
    menu_quit(&m);

    snprintf(path, sizeof path, "%s/settings.txt", directory);
    cheating.depth = 150;
    assert(settings_save(&cheating, path));
    settings_load(&read, path);
    assert(!memcmp(&read, &cheating, sizeof read));
    FILE *file = fopen(path, "a");
    fprintf(file, "cheat-speed 900\nnonsense\nslot 3\nmusic 3\n");
    fclose(file);
    settings_load(&read, path);
    assert(read.cheats[CHEAT_SPEED] == 110 && read.music == 3); // 900 is too fast.
    for (int i = 0; i < CHEATS; i++) {
        const ChoiceInfo *c = &cheat_info[i];
        assert(settings_default.cheats[i] == c->normal);
        assert(!c->values || (c->values[c->last] && c->step == 1 && !c->first));
    }
    for (int i = 0; i < GRAPHICS; i++) {
        const ChoiceInfo *c = &graphics_info[i];
        assert(settings_default.graphics[i] == c->normal && c->values[c->last]);
    }
    unlink(path);
    assert(!rmdir(directory));
}

int main(void)
{
    test_sound();
    test_input();
    test_menu();
    puts("ok");
}
