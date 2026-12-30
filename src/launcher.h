/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "guest.h"

/* Offsets in the record that the programs share, see launcher.c. The numbers
   are inverted. */
enum { RECORD_CREDITS = 3, RECORD_TRACK = 7 /* Cup and stage */ };

typedef struct {
    bool menu;                 // Start in the main menu
    int demo;                  // Start this demonstration race, or -1
    const char *program;       // Run only this, or NULL
    void (*setup)(void *user); // Called after the player changed the setup
    void *user;
} LauncherOptions;

/* Does the job of RALLY.EXE, which runs the parts of the game in turn.
   Returns the exit code of the host. */
int launcher_run(Guest *guest, const LauncherOptions *options);
