/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "glutil.h"

#include <stdio.h>

static GLuint shader(GLenum stage, bool es, const char *body)
{
    const char *src[] = {es ? "#version 100\n" : "#version 330 core\n",
                         es && stage == GL_FRAGMENT_SHADER
                             ? "#extension GL_OES_standard_derivatives : enable\n"
                               "precision mediump float;\n"
                             : "",
                         es ? "#define INPUT attribute\n#define OUTPUT varying\n"
                            : "#define INPUT in\n#define OUTPUT out\n",
                         body};
    GLuint id = glCreateShader(stage);
    glShaderSource(id, sizeof src / sizeof *src, src, NULL);
    glCompileShader(id);
    GLint ok;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(id, sizeof(log), NULL, log);
        fprintf(stderr, "Shader error: %s\n", log);
        glDeleteShader(id);
        return 0;
    }
    return id;
}

GLuint gl_program(bool es, const char *vertex, const char *fragment, const char *const *attributes)
{
    GLuint vs = shader(GL_VERTEX_SHADER, es, vertex);
    GLuint fs = shader(GL_FRAGMENT_SHADER, es, fragment);
    if (!vs || !fs)
        return 0;
    GLuint program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    for (GLuint i = 0; attributes[i]; ++i)
        glBindAttribLocation(program, i, attributes[i]);
    glLinkProgram(program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(program, sizeof(log), NULL, log);
        fprintf(stderr, "Link error: %s\n", log);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

void matrix_multiply(const float a[16], const float b[16], float out[16])
{
    for (int i = 0; i < 16; i++) {
        out[i] = 0;
        for (int j = 0; j < 4; j++)
            out[i] += a[j * 4 + i % 4] * b[i / 4 * 4 + j];
    }
}
