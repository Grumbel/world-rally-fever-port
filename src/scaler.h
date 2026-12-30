/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct Guest Guest;

/* The races draw cars, dust and effects with a program that they write anew
   for each picture. Translating it takes longer than the rest of the game,
   so the host draws these pictures itself, with the same result. */

/* The address to watch in the current program, or zero */
uint32_t scaler_find(const Guest *g);
/* Draw the picture and set the address to continue. Returns false without
   a change to the guest if its own code has to do it. */
bool scaler_run(Guest *g, uint32_t at);
