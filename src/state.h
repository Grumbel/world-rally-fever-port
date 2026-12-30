/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "guest.h"

/* Saved states: the whole machine between two blocks of code. They depend on
   the build of the host. Errors are in SDL_GetError(). */
bool state_save(Guest *g, const char *path);
/* Leaves the guest as it is on failure, unless error is set. */
bool state_load(Guest *g, const char *path, uc_err *error);
/* The picture of a saved state. Returns false without a usable state. */
bool state_page(const char *path, Page *page);
