/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "launcher.h"
#include "bytes.h"

/* The programs share their state behind the visible part of the video
   memory: eight drivers and a record that says what to do next. */
enum {
    STATE = VIDEO + 0xfa00,
    DRIVERS = 8,
    DRIVER_SIZE = 24,
    RECORD = DRIVERS * DRIVER_SIZE,
    TRACK = RECORD + RECORD_TRACK,
    RESULT = RECORD + 11,
    SCORE = RECORD + 15,
    DEMO = RECORD + 19,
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
    Launcher *l = &g->launcher; // Loading a state changes it while a program runs.
    uint8_t *state = l->state;
    *l = (Launcher){.part = QUIT};
    put32(state + RESULT, 1);
    g->mode = 0x13;
    if (options->program)
        return guest_run(g, options->program);
    l->part = options->menu ? START : SETUP;
    if (options->demo >= 0) {
        l->part = ROLLING;
        put32(state + TRACK, ~(uint32_t)options->demo);
        put32(state + DEMO, DEMO_MAGIC);
    }
    while (l->part != QUIT) {
        if (l->part >= SDL_arraysize(programs)) {
            fprintf(stderr, "The game asked for unknown part %u\n", l->part);
            return 1;
        }
        bool fade = l->part == FADE || l->part == FADE_TO_SPLIT;
        g->dos.drive = 2;
        g->dos.cwd[0][0] = 0;
        if (!fade) {
            memcpy(g->mem + STATE, state, sizeof l->state);
            if (l->part != ROLLING)
                cheats_record(g, g->mem + STATE + RECORD, l->part == BOINK || l->part == ROAD);
        }
        if (g->trace) {
            fprintf(stderr, "state");
            for (unsigned i = RECORD; i < sizeof l->state; i++)
                fprintf(stderr, " %02x", state[i]);
            fputc('\n', stderr);
        }
        int code = guest_run(g, programs[l->part]);
        if (code || SDL_GetAtomicInt(&g->quit))
            return code < 0 ? 1 : code;
        if (g->restart) { // Like the option for the menu
            g->restart = false;
            sound_cd_stop(&g->sound, g->now);
            memset(g->mem + VIDEO, 0, 0x10000);
            g->mode = 0x13;
            memset(state, 0, sizeof l->state);
            put32(state + RESULT, 1);
            l->part = START;
            continue;
        }
        fade = l->part == FADE || l->part == FADE_TO_SPLIT; // A state may have been loaded.
        if (!fade) {
            uint32_t track = get32(state + TRACK);
            memcpy(state, g->mem + STATE, sizeof l->state);
            // The cup goes on after a race on a track from the cheats.
            if (l->part == BOINK || l->part == ROAD)
                put32(state + TRACK, track);
        }
        uint32_t result = get32(state + RESULT);
        switch (l->part) {
        case ROAD:
            l->part = result == 6 ? SORT : result & 255;
            break;
        case START:
            l->part = result & 255;
            if (l->part == SETUP)
                put32(state + RESULT, 0);
            else if (l->part == HISCORE) {
                l->demo = 2;
                put32(state + RESULT, 1);
            } else if (l->part == BIGI) { // Nobody touched the menu.
                l->part = demos[l->demo];
                if (l->part == ROLLING) {
                    put32(state + TRACK, ~tracks[l->track]);
                    put32(state + DEMO, DEMO_MAGIC);
                    l->track = (l->track + 1) % SDL_arraysize(tracks);
                }
                if (l->part == HISCORE)
                    put32(state + RESULT, 0);
                l->demo = (l->demo + 1) % SDL_arraysize(demos);
            }
            break;
        case SETUP:
            if (options->setup)
                options->setup(options->user);
            l->part = result == 1 ? FADE_TO_SPLIT : START;
            put32(state + RESULT, result != 1);
            break;
        case INTRO:
            l->part = result == 0 ? BOINK : result == 1 ? START : QUIT;
            break;
        case BOINK:
            l->part = ROAD;
            break;
        case BIGI:
            l->part = result < 2 ? START : QUIT;
            break;
        case OVER:
            l->part = result == 0 ? BOINK : result == 1 ? START : result == 2 ? CREDITS : QUIT;
            break;
        case SPLIT:
            put32(state + SCORE, 0xffffffff);
            l->part = BIGI;
            break;
        case FADE_TO_SPLIT:
            l->part = SPLIT;
            memset(g->mem + VIDEO, 0, 0x10000); // FADE returns to text mode.
            g->mode = 0x13;
            break;
        case SORT:
            l->part = OVER;
            break;
        case HISCORE:
        case ROLLING:
            l->part = START;
            put32(state + RESULT, 1);
            break;
        default:
            l->part = START;
        }
    }
    return 0;
}
