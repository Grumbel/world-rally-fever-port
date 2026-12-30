/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool flat; // 32-bit code for a DOS extender, otherwise real mode
    uint32_t eip, esp;
    uint16_t cs, ss;
    uint32_t end; // First free byte behind the program
} Program;

/* Load the LE part of a program bound to PMODE/W at its preferred address
   plus delta, or an MZ program at a segment. Returns a message on failure. */
const char *exe_load(const uint8_t *file, size_t size, uint8_t *mem, size_t mem_size,
                     uint32_t delta, uint16_t segment, Program *program);
