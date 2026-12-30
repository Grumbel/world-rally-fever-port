/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "display.h"
#include "glutil.h"
#include <stdio.h>

static GLuint program, overlay_program, overlay, textures[2], buffer, array;
static GLint scale_location;

static const char vertex[] = "INPUT vec2 corner;\n"
                             "OUTPUT vec2 at;\n"
                             "void main()\n"
                             "{\n"
                             "    at = vec2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5);\n"
                             "    gl_Position = vec4(corner, 0.0, 1.0);\n"
                             "}\n";

/* Square pixels with a smooth edge as wide as one pixel of the window. The
   palette is applied before filtering. */
static const char fragment[] =
    "uniform sampler2D pixels;\n"
    "uniform sampler2D palette;\n"
    "uniform vec2 scale;\n"
    "const vec2 size = vec2(320.0, 200.0);\n"
    "vec3 color(vec2 texel)\n"
    "{\n"
    "    vec2 p = (clamp(texel, vec2(0.0), size - 1.0) + 0.5) / size;\n"
    "    float index = TEXTURE(pixels, p).r;\n"
    "    return TEXTURE(palette, vec2((index * 255.0 + 0.5) / 256.0, 0.5)).rgb;\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    vec2 p = at * size - 0.5;\n"
    "    vec2 cell = floor(p);\n"
    "    vec2 f = clamp((p - cell - 0.5) * scale + 0.5, 0.0, 1.0);\n"
    "    vec3 top = mix(color(cell), color(cell + vec2(1.0, 0.0)), f.x);\n"
    "    vec3 bottom = mix(color(cell + vec2(0.0, 1.0)), color(cell + 1.0), f.x);\n"
    "    COLOR = vec4(mix(top, bottom, f.y), 1.0);\n"
    "}\n";

static const char overlay_fragment[] = "uniform sampler2D pixels;\n"
                                       "void main()\n"
                                       "{\n"
                                       "    COLOR = TEXTURE(pixels, at);\n"
                                       "}\n";

static GLuint make_program(bool es, const char *body)
{
    char source[2048];
    snprintf(source, sizeof source, "%s%s",
             es ? "#define TEXTURE texture2D\n#define COLOR gl_FragColor\n"
                  "precision highp float;\nvarying vec2 at;\n"
                : "#define TEXTURE texture\nout vec4 COLOR;\nin vec2 at;\n",
             body);
    const char *const attributes[] = {"corner", NULL};
    return gl_program(es, vertex, source, attributes);
}

bool display_init(bool es)
{
    if (!(program = make_program(es, fragment)) ||
        !(overlay_program = make_program(es, overlay_fragment)))
        return false;
    glUseProgram(overlay_program);
    glUniform1i(glGetUniformLocation(overlay_program, "pixels"), DISPLAY_PAGE_UNIT);
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "pixels"), DISPLAY_PAGE_UNIT);
    glUniform1i(glGetUniformLocation(program, "palette"), DISPLAY_PALETTE_UNIT);
    scale_location = glGetUniformLocation(program, "scale");

    GLenum format = es ? GL_LUMINANCE : GL_RED;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glGenTextures(2, textures);
    glGenTextures(1, &overlay);
    for (int i = 0; i < 3; i++) {
        glBindTexture(GL_TEXTURE_2D, i < 2 ? textures[i] : overlay);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, SCREEN_WIDTH, SCREEN_HEIGHT, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    glTexImage2D(GL_TEXTURE_2D, 0, es ? GL_LUMINANCE : GL_R8, SCREEN_WIDTH, SCREEN_HEIGHT, 0,
                 format, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, textures[1]);
    glTexImage2D(GL_TEXTURE_2D, 0, es ? GL_RGB : GL_RGB8, 256, 1, 0, GL_RGB, GL_UNSIGNED_BYTE,
                 NULL);

    static const float corners[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    if (!es) {
        glGenVertexArrays(1, &array);
        glBindVertexArray(array);
    }
    glGenBuffers(1, &buffer);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof corners, corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
    return glGetError() == GL_NO_ERROR;
}

void display_quit(void)
{
    glDeleteTextures(2, textures);
    glDeleteTextures(1, &overlay);
    glDeleteBuffers(1, &buffer);
    if (array)
        glDeleteVertexArrays(1, &array);
    glDeleteProgram(program);
    glDeleteProgram(overlay_program);
}

void display_upload(const Page *page)
{
    uint8_t palette[768];
    for (int i = 0; i < 768; i++)
        palette[i] = page->palette[i] << 2 | page->palette[i] >> 4;
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, textures[1]);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 1, GL_RGB, GL_UNSIGNED_BYTE, palette);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    GLenum format = epoxy_is_desktop_gl() ? GL_RED : GL_LUMINANCE;
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, format, GL_UNSIGNED_BYTE,
                    page->pixels);
}

SDL_Rect display_box(int width, int height)
{
    int w = SDL_min(width, height * 4 / 3), h = SDL_min(height, width * 3 / 4);
    return (SDL_Rect){(width - w) / 2, (height - h) / 2, w, h};
}

static void draw_quad(void)
{
    if (array)
        glBindVertexArray(array);
    else {
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
        glDisableVertexAttribArray(1);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void display_overlay(const void *pixels, int width, int height)
{
    SDL_Rect box = display_box(width, height);
    glActiveTexture(GL_TEXTURE0 + DISPLAY_PAGE_UNIT);
    glBindTexture(GL_TEXTURE_2D, overlay);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE,
                    pixels);
    glViewport(box.x, box.y, box.w, box.h);
    glUseProgram(overlay_program);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    draw_quad();
    glDisable(GL_BLEND);
}

void display_draw(int width, int height)
{
    SDL_Rect box = display_box(width, height);
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glViewport(box.x, box.y, box.w, box.h);
    glUseProgram(program);
    glUniform2f(scale_location, SDL_max(box.w / 320.0f, 1), SDL_max(box.h / 200.0f, 1));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    draw_quad();
}

bool display_save(const char *path, int width, int height)
{
    SDL_Surface *s = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    if (!s)
        return false;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, s->pixels);
    bool ok = SDL_FlipSurface(s, SDL_FLIP_VERTICAL) && SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}

bool page_save(const Page *page, const char *path)
{
    SDL_Surface *s = SDL_CreateSurface(SCREEN_WIDTH, SCREEN_HEIGHT, SDL_PIXELFORMAT_RGB24);
    if (!s)
        return false;
    for (int y = 0; y < SCREEN_HEIGHT; y++) {
        uint8_t *out = (uint8_t *)s->pixels + y * s->pitch;
        for (int x = 0; x < SCREEN_WIDTH * 3; x++) {
            uint8_t v = page->palette[page->pixels[y * SCREEN_WIDTH + x / 3] * 3 + x % 3];
            out[x] = v << 2 | v >> 4;
        }
    }
    bool ok = SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}
