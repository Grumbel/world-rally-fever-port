/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#pragma once
#include "guest.h"

typedef struct {
    bool menu;       // Start in the main menu
    int demo;        // Start this demonstration race, or -1
} LauncherOptions;

/* Does the job of RALLY.EXE, which runs the parts of the game in turn.
   Returns the exit code of the host. */
int launcher_run(Guest *guest, const LauncherOptions *options);
