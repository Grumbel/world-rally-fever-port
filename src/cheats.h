/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct Guest;

typedef enum {
    CHEAT_CREDITS,   // Do not run out
    CHEAT_FIRST,     // Whoever finishes a race wins it.
    CHEAT_SPEED,     // Of the player, in percent
    CHEAT_RIVALS,    // The same for the other cars
    CHEAT_CARS,      // Drive through them
    CHEAT_OBSTACLES, // The same with everything beside and on the road
    CHEAT_RECOVERY,  // Go on soon after a crash
    CHEAT_SHIELD,    // The one of the game, all the time
    CHEAT_WEAPON,    // Always have this one, or 0
    CHEAT_TRACK,     // Race here instead of the next track of the cup, or 0
    CHEATS
} Cheat;

typedef struct {
    const char *name;  // In the file of settings
    const char *label; // In the menu
    int first, last, step, normal;
    const char *const *values; // Null for numbers in percent
} CheatInfo;
extern const CheatInfo cheat_info[CHEATS];

/* Thread-safe */
void cheats_set(struct Guest *g, const int values[CHEATS]);
/* The address of the cars in the program that was loaded, or zero if it is
   not a race that can be changed. */
uint32_t cheats_find(const struct Guest *g);

/* Code where the cheats act */
enum { CHEATS_BEGIN = 0x105c3ea, CHEATS_END = 0x1062584 };
/* Called before a block of code there. Returns true if execution continues
   at resume instead. */
bool cheats_block(struct Guest *g, uint32_t at);

/* Change what the next program finds behind the video memory. The record
   follows the drivers, see launcher.c. */
void cheats_record(const struct Guest *g, uint8_t *record, bool race);
