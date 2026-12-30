/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { CARRY = 1, ZERO = 64, INTERRUPTS = 512 };

/* Registers of a software interrupt. In real mode the segments are
   paragraphs, otherwise selectors. */
typedef struct {
    uint32_t eax, ebx, ecx, edx, esi, edi, flags;
    uint16_t ds, es, ss, sp; // The stack only in calls to real mode
    bool real;
} Regs;

static inline void set_low(uint32_t *r, uint16_t v) { *r = (*r & 0xffff0000u) | v; }
static inline void set_carry(Regs *r, bool on) { r->flags = (r->flags & ~CARRY) | on; }
