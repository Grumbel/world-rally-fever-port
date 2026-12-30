/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <epoxy/gl.h>
#include <stdbool.h>
#include <stdint.h>

/* Compiles for GLSL 3.30 or GLSL ES 1.00. INPUT and OUTPUT name the
   vertex shader qualifiers. Attributes get consecutive locations, the
   list ends with a null pointer. Returns zero after printing errors. */
GLuint gl_program(bool es, const char *vertex, const char *fragment, const char *const *attributes);
/* Column-major, applies b first */
void matrix_multiply(const float a[16], const float b[16], float out[16]);
