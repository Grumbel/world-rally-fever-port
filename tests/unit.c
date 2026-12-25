/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* Checks that need no game data. */
#undef NDEBUG
#include "bytes.h"
#include "input.h"
#include "menu.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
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
        .gbutton = {.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN, .button = SDL_GAMEPAD_BUTTON_START}};
    input_event(&in, &e);
    assert(in.held[0x1c] == 1); // Enter in a menu
    // The race starts before the release, which must still reach Enter.
    SDL_SetAtomicInt(&g.racing, 1);
    e.type = SDL_EVENT_GAMEPAD_BUTTON_UP;
    input_event(&in, &e);
    assert(!in.held[0x1c]);
    e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    input_event(&in, &e);
    assert(in.held[0x01] == 1); // Escape in a race
    input_release(&in);
    assert(!in.held[0x01]);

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

static void test_menu(void)
{
    static Menu m;
    Settings s = settings_default, read = settings_default;
    assert(menu_init(&m, &s));
    assert(!menu_paint(&m));
    menu_open(&m);
    assert(menu_paint(&m));
    press(&m, SDL_SCANCODE_DOWN);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_SAVE);
    m.used = true; // Replacing a state and quitting take a second press.
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_NOTHING);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_SAVE);
    assert(press(&m, SDL_SCANCODE_LEFT) == MENU_CHANGED && s.slot == SLOTS);
    press(&m, SDL_SCANCODE_UP);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_CLOSE);
    press(&m, SDL_SCANCODE_UP);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_NOTHING);
    assert(press(&m, SDL_SCANCODE_RETURN) == MENU_QUIT);
    menu_quit(&m);

    char path[] = "/tmp/wrf-unit-XXXXXX";
    int fd = mkstemp(path);
    assert(fd >= 0);
    s.depth = 150;
    assert(settings_save(&s, path));
    settings_load(&read, path);
    assert(read.slot == SLOTS && read.depth == 150 && read.wide == 1);
    lseek(fd, 0, SEEK_END);
    dprintf(fd, "slot 99\nnonsense\nmusic 3\n");
    settings_load(&read, path);
    assert(read.slot == SLOTS && read.music == 3); // There is no slot 99.
    close(fd);
    unlink(path);
}

int main(void)
{
    test_sound();
    test_input();
    test_menu();
    puts("ok");
}
