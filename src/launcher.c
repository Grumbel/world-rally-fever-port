/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "launcher.h"
#include "bytes.h"

/* The programs share their state behind the visible part of the video
   memory: eight drivers and a record that says what to do next. */
enum {
    STATE = VIDEO + 0xfa00,
    DRIVERS = 8,
    DRIVER_SIZE = 24,
    RECORD = DRIVERS * DRIVER_SIZE,
    TRACK = RECORD + 7, // Inverted country and stage
    RESULT = RECORD + 11,
    SCORE = RECORD + 15,
    DEMO = RECORD + 19,
    STATE_SIZE = RECORD + 27,
    DEMO_MAGIC = 0x12345678,
};

typedef enum {
    ROAD,    // A race
    START,   // The main menu
    SETUP,
    INTRO,   // Pictures between the races
    BOINK,   // The next stage on the map
    BIGI,    // The opening
    GAME,    // A new game: choose the car and the cup
    CREDITS,
    SPLIT,   // Logos
    FADE,    // To the menu
    FADE_TO_SPLIT,
    SORT,    // Check for a high score
    HISCORE,
    ROLLING, // A demonstration race
    QUIT = 255
} Part;

static const char *const programs[] = {
    "ROAD.EXE",          "START\\START.EXE",     "SETUP\\SETUP.EXE",   "GO\\INTRO2.EXE",
    "GO\\BOINK.EXE",     "BIGI\\BIGI.EXE",       "GO\\GOV.EXE",        "CREDITS\\CREDITS.EXE",
    "LOGO\\SPLIT.EXE",   "LOGO\\FADE.EXE",       "LOGO\\FADE.EXE",     "HISCORE\\HISORT.EXE",
    "HISCORE\\HISCORE.EXE", "ROLLING.EXE",
};

static void new_game(uint8_t *s)
{
    static const uint32_t cars[DRIVERS] = {9, 9, 8, 1, 5, 2, 7, 8};
    static const uint32_t times[DRIVERS] = {0x1369, 0x13f6, 0x1400, 0, 0x1428, 0, 0, 0};
    for (uint32_t i = 0; i < DRIVERS; i++, s += DRIVER_SIZE) {
        put32(s, i);
        s[4] = (s[4] & ~1) | !i; // The first driver is the player.
        put32(s + 8, cars[i]);
        put32(s + 16, times[i]);
        if (!i)
            put32(s + 20, 0x582);
    }
    put32(s + 3, 0xffffffff);
    put32(s + 7, 0xfffffcfc);
    put32(s + 11, 3);
}

int launcher_run(Guest *g, const LauncherOptions *options)
{
    static const uint8_t demos[] = {ROLLING, HISCORE, BIGI};
    static const uint32_t tracks[] = {0x00000002, 0x00000300, 0x00010003};
    unsigned demo = 0, track = 0;
    bool fresh = true;
    uint8_t state[STATE_SIZE] = {0};
    put32(state + RESULT, 1);
    g->mode = 0x13;
    Part part = options->menu ? START : SETUP;
    if (options->demo >= 0) {
        part = ROLLING;
        put32(state + TRACK, ~(uint32_t)options->demo);
        put32(state + DEMO, DEMO_MAGIC);
    }
    while (part != QUIT) {
        if (part >= SDL_arraysize(programs)) {
            fprintf(stderr, "The game asked for unknown part %d\n", part);
            return 1;
        }
        if (part == GAME && fresh)
            new_game(state);
        bool fade = part == FADE || part == FADE_TO_SPLIT;
        g->dos.drive = 2;
        g->dos.cwd[0][0] = 0;
        if (!fade)
            memcpy(g->mem + STATE, state, sizeof state);
        if (g->trace) {
            fprintf(stderr, "state");
            for (unsigned i = RECORD; i < STATE_SIZE; i++)
                fprintf(stderr, " %02x", state[i]);
            fputc('\n', stderr);
        }
        int code = guest_run(g, programs[part]);
        if (code || SDL_GetAtomicInt(&g->quit))
            return code < 0 ? 1 : code;
        if (!fade)
            memcpy(state, g->mem + STATE, sizeof state);
        uint32_t result = get32(state + RESULT);
        switch (part) {
        case ROAD:
            part = START;
            part = ROAD;
            break;
        case START:
            part = result & 255;
            if (part == SETUP)
                put32(state + RESULT, 0);
            else if (part == HISCORE) {
                demo = 2;
                put32(state + RESULT, 1);
            } else if (part == BIGI) { // Nobody touched the menu.
                part = demos[demo];
                if (part == ROLLING) {
                    put32(state + TRACK, ~tracks[track]);
                    put32(state + DEMO, DEMO_MAGIC);
                    track = (track + 1) % SDL_arraysize(tracks);
                }
                if (part == HISCORE)
                    put32(state + RESULT, 0);
                demo = (demo + 1) % SDL_arraysize(demos);
            }
            break;
        case SETUP:
            part = result == 1 ? FADE_TO_SPLIT : START;
            put32(state + RESULT, result != 1);
            break;
        case INTRO:
            part = result == 0 ? BOINK : result == 1 ? START : QUIT;
            break;
        case BOINK:
            part = ROAD;
            break;
        case BIGI:
            part = START;
            if (result)
                put32(state + RESULT, 1);
            break;
        case GAME:
            part = result == 0 ? BOINK : result == 1 ? START : result == 2 ? CREDITS : QUIT;
            break;
        case SPLIT:
            put32(state + SCORE, 0xffffffff);
            part = BIGI;
            break;
        case FADE_TO_SPLIT:
            part = SPLIT;
            memset(g->mem + VIDEO, 0, 0x10000); // FADE returns to text mode.
            g->mode = 0x13;
            break;
        case SORT:
            part = GAME;
            break;
        case HISCORE:
        case ROLLING:
            part = START;
            put32(state + RESULT, 1);
            break;
        default:
            part = START;
        }
    }
    return 0;
}
