/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* A setting with a row in a submenu */
typedef struct {
    const char *name;  // In the file of settings
    const char *label; // In the menu
    int first, last, step, normal;
    const char *const *values; // By number, or null for percent
} ChoiceInfo;
