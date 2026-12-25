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
    INTRO,   // Choose the cup and the driver
    BOINK,   // The next stage on the map
    BIGI,    // The opening
    OVER,    // The ranking after a race, or the end of the game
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

int launcher_run(Guest *g, const LauncherOptions *options)
{
    static const uint8_t demos[] = {ROLLING, HISCORE, BIGI};
    static const uint32_t tracks[] = {0x002, 0x003, 0x103};
    unsigned demo = 0, track = 0;
    uint8_t state[STATE_SIZE] = {0};
    put32(state + RESULT, 1);
    g->mode = 0x13;
    if (options->program)
        return guest_run(g, options->program);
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
            part = result == 6 ? SORT : result & 255;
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
            if (options->setup)
                options->setup(options->user);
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
            part = result < 2 ? START : QUIT;
            break;
        case OVER:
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
            part = OVER;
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
