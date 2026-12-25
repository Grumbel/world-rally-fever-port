/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "stereo.h"
#include "display.h"
#include "glutil.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>

typedef struct {
    float x, y, u, v, shade, distance;
} Vertex;

typedef struct {
    GLuint texture, framebuffer;
    int width, height;
} Target;

/* Texture units behind those of display.c */
enum { MAX_VERTICES = 120000, ATLAS = 2, TILE_ATLAS, PICTURES, COLORS };

/* The player's car is at the depth of the screen. */
static const float screen_nearness = 0.8f;

static bool gles;
static GLuint program, picture_program, color_program, show_program, textures[4], buffer, array;
static GLuint color_framebuffer;
static GLint atlas_location, size_location, scale_location, show_view_location, matrix_location;
static unsigned tiles_serial, pictures_serial;
static uint8_t palette[768];
static bool colors_known;
static Target targets[2];
static Scene scene;
/* The rows of the scene and more below, which the tilt brings into view */
enum { MARGIN = 32, ROWS = SCREEN_HEIGHT + MARGIN };
static GroundRow rows[ROWS];
static Vertex vertices[MAX_VERTICES];
static int count;

static const char vertex[] =
    "INPUT vec2 position;\n"
    "INPUT vec4 texel;\n"
    "OUTPUT vec3 at;\n"
    "void main()\n"
    "{\n"
    "    at = texel.xyz;\n"
    "    gl_Position = vec4(position.x / 160.0 - 1.0,\n"
    "                       1.0 - position.y / 100.0, 0.0, 1.0) * texel.w;\n"
    "}\n";

/* Like the shader for pages, with transparent texels */
static const char fragment[] =
    "uniform sampler2D atlas;\n"
    "uniform sampler2D palette;\n"
    "uniform vec2 size;\n"
    "uniform vec2 scale;\n"
    "vec4 color(vec2 texel)\n"
    "{\n"
    "    float index = floor(TEXTURE(atlas, (texel + 0.5) / size).r * 255.0 + 0.5);\n"
    "    float opaque = index < 254.5 ? 1.0 : 0.0;\n"
    "    index = mod(index + at.z, 256.0);\n"
    "    return vec4(TEXTURE(palette, vec2((index + 0.5) / 256.0, 0.5)).rgb, 1.0) * opaque;\n"
    "}\n"
    "void main()\n"
    "{\n"
    "    vec2 p = at.xy - 0.5;\n"
    "    vec2 cell = floor(p);\n"
    "    vec2 f = clamp((p - cell - 0.5) * scale + 0.5, 0.0, 1.0);\n"
    "    vec4 top = mix(color(cell), color(cell + vec2(1.0, 0.0)), f.x);\n"
    "    vec4 bottom = mix(color(cell + vec2(0.0, 1.0)), color(cell + 1.0), f.x);\n"
    "    COLOR = mix(top, bottom, f.y);\n"
    "}\n";

/* Gives the pictures of objects their colors, for smooth scaling after that */
static const char color_fragment[] =
    "uniform sampler2D atlas;\n"
    "uniform sampler2D palette;\n"
    "void main()\n"
    "{\n"
    "    float index = floor(TEXTURE(atlas, at.xy).r * 255.0 + 0.5);\n"
    "    vec4 color = vec4(TEXTURE(palette, vec2((index + 0.5) / 256.0, 0.5)).rgb, 1.0);\n"
    "    COLOR = index < 254.5 ? color : vec4(0.0);\n"
    "}\n";

/* Close objects keep sharp texels. Smaller ones are averaged. */
static const char picture_fragment[] =
    "uniform sampler2D colors;\n"
    "uniform vec2 size;\n"
    "void main()\n"
    "{\n"
    "    vec2 p = at.xy - 0.5;\n"
    "    vec2 cell = floor(p);\n"
    "#ifdef WIDTH\n"
    "    vec2 width = clamp(WIDTH(p), 0.01, 1.0);\n"
    "    p = cell + clamp((p - cell - 0.5) / width + 0.5, 0.0, 1.0);\n"
    "#endif\n"
    "    COLOR = TEXTURE(colors, (p + 0.5) / size);\n"
    "}\n";

static const char show_vertex[] = "uniform mat4 matrix;\n"
                                  "INPUT vec2 position;\n"
                                  "INPUT vec4 texel;\n"
                                  "OUTPUT vec3 at;\n"
                                  "void main()\n"
                                  "{\n"
                                  "    at = texel.xyz;\n"
                                  "    gl_Position = matrix * vec4(position, 0.0, 1.0);\n"
                                  "}\n";

/* Red and cyan glasses, with the weights of Dubois against ghosts */
static const char show_fragment[] =
    "uniform sampler2D left;\n"
    "uniform sampler2D right;\n"
    "uniform float anaglyph;\n"
    "void main()\n"
    "{\n"
    "    vec3 l = TEXTURE(left, at.xy).rgb, r = TEXTURE(right, at.xy).rgb;\n"
    "    vec3 mixed = vec3(dot(l, vec3(0.437, 0.449, 0.164)) + dot(r, vec3(-0.011, -0.032, "
    "-0.007)),\n"
    "                      dot(l, vec3(-0.062, -0.062, -0.024)) + dot(r, vec3(0.377, 0.761, "
    "0.009)),\n"
    "                      dot(l, vec3(-0.048, -0.050, -0.017)) + dot(r, vec3(-0.026, -0.093, "
    "1.234)));\n"
    "    COLOR = vec4(mix(l, clamp(mixed, 0.0, 1.0), anaglyph), 1.0);\n"
    "}\n";

static GLuint build(const char *vs, const char *fs)
{
    char source[4096];
    snprintf(source, sizeof source, "%s%s",
             gles ? "#ifdef GL_OES_standard_derivatives\n#define WIDTH fwidth\n#endif\n"
                    "#define TEXTURE texture2D\n#define COLOR gl_FragColor\n"
                    "precision highp float;\nvarying vec3 at;\n"
                  : "#define TEXTURE texture\n#define WIDTH fwidth\nout vec4 COLOR;\nin vec3 at;\n",
             fs);
    const char *const attributes[] = {"position", "texel", NULL};
    return gl_program(gles, vs, source, attributes);
}

static void parameters(GLenum filter)
{
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static GLenum one_channel(void)
{
    return gles ? GL_LUMINANCE : GL_RED;
}

static void image(int unit, int width, int height)
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, textures[unit - ATLAS]);
    parameters(GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, gles ? GL_LUMINANCE : GL_R8, width, height, 0, one_channel(),
                 GL_UNSIGNED_BYTE, NULL);
}

bool stereo_init(bool es)
{
    gles = es;
    if (!(program = build(vertex, fragment)) ||
        !(picture_program = build(vertex, picture_fragment)) ||
        !(color_program = build(show_vertex, color_fragment)) ||
        !(show_program = build(show_vertex, show_fragment)))
        return false;
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program, "palette"), DISPLAY_PALETTE_UNIT);
    atlas_location = glGetUniformLocation(program, "atlas");
    size_location = glGetUniformLocation(program, "size");
    scale_location = glGetUniformLocation(program, "scale");
    glUseProgram(show_program);
    glUniform1i(glGetUniformLocation(show_program, "left"), ATLAS);
    glUniform1i(glGetUniformLocation(show_program, "right"), TILE_ATLAS);
    show_view_location = glGetUniformLocation(show_program, "anaglyph");
    matrix_location = glGetUniformLocation(show_program, "matrix");
    glUseProgram(picture_program);
    glUniform1i(glGetUniformLocation(picture_program, "colors"), COLORS);
    glUniform2f(glGetUniformLocation(picture_program, "size"), ATLAS_SIZE, ATLAS_SIZE);
    glUseProgram(color_program);
    static const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    glUniformMatrix4fv(glGetUniformLocation(color_program, "matrix"), 1, GL_FALSE, identity);
    glUniform1i(glGetUniformLocation(color_program, "atlas"), PICTURES);
    glUniform1i(glGetUniformLocation(color_program, "palette"), DISPLAY_PALETTE_UNIT);
    glGenTextures(4, textures);
    image(PICTURES, ATLAS_SIZE, ATLAS_SIZE);
    glActiveTexture(GL_TEXTURE0 + COLORS);
    glBindTexture(GL_TEXTURE_2D, textures[COLORS - ATLAS]);
    parameters(GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ATLAS_SIZE, ATLAS_SIZE, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 NULL);
    glGenFramebuffers(1, &color_framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, color_framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           textures[COLORS - ATLAS], 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    image(ATLAS, ATLAS_SIZE, ATLAS_SIZE);
    image(TILE_ATLAS, TILE_WIDTH, TILE_HEIGHT * TILES);
    glActiveTexture(GL_TEXTURE0);
    if (!es)
        glGenVertexArrays(1, &array);
    glGenBuffers(1, &buffer);
    return glGetError() == GL_NO_ERROR;
}

void stereo_quit(void)
{
    for (int i = 0; i < 2; i++) {
        glDeleteFramebuffers(1, &targets[i].framebuffer);
        glDeleteTextures(1, &targets[i].texture);
    }
    glDeleteFramebuffers(1, &color_framebuffer);
    glDeleteTextures(4, textures);
    glDeleteBuffers(1, &buffer);
    if (array)
        glDeleteVertexArrays(1, &array);
    glDeleteProgram(program);
    glDeleteProgram(picture_program);
    glDeleteProgram(color_program);
    glDeleteProgram(show_program);
}

/* Continue the road towards the player. */
static void extend_ground(void)
{
    memcpy(rows, scene.rows, sizeof scene.rows);
    int last = SCREEN_HEIGHT - 2;
    const GroundRow a = rows[last - 8], b = rows[last];
    for (int y = last + 1; y < ROWS; y++) {
        rows[y] = b;
        if (a.tile[0] < 0 || b.tile[0] < 0 || b.width <= a.width)
            continue;
        int n = y - last;
        rows[y].width = b.width + (b.width - a.width) * n / 8;
        rows[y].left = b.left + (b.left - a.left) * n / 8;
        int step = (rows[last - 1].v - b.v) & (TILE_HEIGHT - 1);
        rows[y].v = (b.v - step * n) & (TILE_HEIGHT - 1);
    }
}

void stereo_upload(const Scene *s)
{
    memcpy(&scene, s, offsetof(Scene, atlas));
    extend_ground();
    // The display takes the rows behind the layers.
    int rows = SDL_min(scene.atlas_rows, ATLAS_SIZE - SCREEN_HEIGHT - 2);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glActiveTexture(GL_TEXTURE0 + ATLAS);
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ATLAS_SIZE, rows, one_channel(), GL_UNSIGNED_BYTE,
                    s->atlas);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, ATLAS_SIZE - SCREEN_HEIGHT, SCREEN_WIDTH, SCREEN_HEIGHT,
                    one_channel(), GL_UNSIGNED_BYTE, scene.display);
    if (tiles_serial != scene.tiles_serial) {
        glActiveTexture(GL_TEXTURE0 + TILE_ATLAS);
        glBindTexture(GL_TEXTURE_2D, textures[1]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, TILE_WIDTH, TILE_HEIGHT * TILES, one_channel(),
                        GL_UNSIGNED_BYTE, s->tiles);
        tiles_serial = scene.tiles_serial;
    }
    if (pictures_serial != scene.pictures_serial) {
        glActiveTexture(GL_TEXTURE0 + PICTURES);
        glBindTexture(GL_TEXTURE_2D, textures[PICTURES - ATLAS]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ATLAS_SIZE, SDL_min(scene.picture_rows, ATLAS_SIZE),
                        one_channel(), GL_UNSIGNED_BYTE, s->pictures);
        pictures_serial = scene.pictures_serial;
        colors_known = false;
    }
    glActiveTexture(GL_TEXTURE0);
}

static float shift; // Of the horizon for the current eye

/* From the picture that the game draws to its screen. The eyes stay level,
   so they differ after the tilt. */
static Vertex place(float x, float y, float nearness, float u, float v, float shade)
{
    float c = scene.cosine, s = scene.sine, square = c * c + s * s;
    float px = x - 160, py = y - 102 - scene.border;
    // The game rounds down, which moves its picture by half a pixel.
    return (Vertex){160.5f + (c * px + s * py) / square +
                        shift * (1 - fminf(nearness, 3) / screen_nearness),
                    102 + (c * py - s * px) / square,
                    u,
                    v,
                    shade,
                    1};
}

static void quad(Vertex a, Vertex b, Vertex c, Vertex d) // Left and right above, then below
{
    if (count + 6 > MAX_VERTICES)
        return;
    const Vertex v[] = {a, b, c, c, b, d};
    memcpy(vertices + count, v, sizeof v);
    count += 6;
}

static void bind(void)
{
    if (array)
        glBindVertexArray(array);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBufferData(GL_ARRAY_BUFFER, count * sizeof *vertices, vertices, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), NULL);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)offsetof(Vertex, u));
}

static void flush(int unit)
{
    if (!count)
        return;
    bind();
    if (unit == PICTURES) {
        glUseProgram(picture_program);
        glDrawArrays(GL_TRIANGLES, 0, count);
        glUseProgram(program);
        count = 0;
        return;
    }
    glUniform1i(atlas_location, unit);
    if (unit == ATLAS)
        glUniform2f(size_location, ATLAS_SIZE, ATLAS_SIZE);
    else
        glUniform2f(size_location, TILE_WIDTH, TILE_HEIGHT * TILES);
    glDrawArrays(GL_TRIANGLES, 0, count);
    count = 0;
}

static bool used(int y)
{
    return y >= 0 && y < ROWS && rows[y].tile[0] >= 0;
}

/* Shadows lie on the ground. Rows are 800 units wide at a scale of 1. */
static float ground_nearness(float y)
{
    int row = SDL_clamp((int)y, 0, SCREEN_HEIGHT - 2);
    return used(row) ? rows[row].width / 800.0f : screen_nearness;
}

static Corner between(const Corner *a, const Corner *b, float t)
{
    return (Corner){a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t,
                    a->nearness + (b->nearness - a->nearness) * t, a->u + (b->u - a->u) * t,
                    a->v + (b->v - a->v) * t};
}

/* A part of a picture, above the crest. The corners go around it. Texels
   are even along each side, and across if the sides have weights in the ratio
   of their lengths. */
static void add_piece(const Layer *l, const Corner c[4], const float weight[4])
{
    Vertex v[5];
    int n = 0;
    float limit = l->limit;
    if (limit >= SCREEN_HEIGHT - 1) // Not behind a crest
        limit = SCREEN_HEIGHT + MARGIN;
    for (int i = 0; i < 4; i++) {
        const Corner *a = &c[i], *b = &c[(i + 1) & 3];
        float wa = weight[i], wb = weight[(i + 1) & 3];
        if (a->y <= limit) {
            v[n] = place(a->x, a->y, a->nearness, l->u + a->u, l->v + a->v, 0);
            v[n++].distance = 1 / wa;
        }
        if ((a->y > limit) != (b->y > limit) && n < 5) {
            float t = (limit - a->y) / (b->y - a->y), w = wa + (wb - wa) * t;
            Corner cut = between(a, b, t), texel = between(a, b, t * wb / w);
            v[n] = place(cut.x, cut.y, cut.nearness, l->u + texel.u, l->v + texel.v, 0);
            v[n++].distance = 1 / w;
        }
    }
    for (int i = 2; i < n && count + 3 <= MAX_VERTICES; i++) {
        vertices[count++] = v[0];
        vertices[count++] = v[i - 1];
        vertices[count++] = v[i];
    }
}

/* Walls have two parallel edges, upright or level. Between them the game
   goes through the texture in even steps, and in even steps along each
   column or row. This is no perspective, but the textures are drawn for it.
   Narrow strips come close to it. */
static void add_picture(const Layer *l)
{
    const Corner *c = l->corners;
    bool upright = c[0].x == c[2].x && c[1].x == c[3].x;
    bool level = c[0].y == c[1].y && c[2].y == c[3].y;
    float size = upright ? c[1].x - c[0].x : c[2].y - c[0].y;
    int strips = upright && level ? 1 : (int)SDL_clamp(fabsf(size) / 3, 1, 64);
    for (int i = 0; i < strips; i++) {
        Corner p[4]; // Two on each parallel edge
        float weight[4];
        for (int j = 0; j < 4; j++) {
            float t = (float)(i + j / 2) / strips;
            bool far = j == 1 || j == 2;
            p[j] = upright ? between(&c[far ? 2 : 0], &c[far ? 3 : 1], t)
                           : between(&c[far ? 1 : 0], &c[far ? 3 : 2], t);
        }
        for (int j = 0; j < 4; j++) {
            const Corner *other = &p[j ^ 1];
            weight[j] = fmaxf(fabsf(upright ? other->y - p[j].y : other->x - p[j].x), 0.01f);
        }
        add_piece(l, p, weight);
    }
}

static void add_layer(const Layer *l)
{
    float x0 = l->x, x1 = l->x + l->width, y0 = l->y, y1 = l->y + l->height;
    float u0 = l->u, u1 = l->u + l->width, v0 = l->v, v1 = l->v + l->height;
    if (l->kind == LAYER_PICTURE)
        add_picture(l);
    else if (l->kind == LAYER_SKY) {
        // Repeat the edge where the tilt or an eye shows more.
        const float x[] = {x0 - MARGIN, x0, x1, x1 + MARGIN}, y[] = {y0 - MARGIN, y0, y1};
        const float u[] = {u0 + 0.5f, u0 + 0.5f, u1 - 0.5f, u1 - 0.5f};
        const float v[] = {v0 + 0.5f, v0 + 0.5f, v1};
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 2; j++)
                quad(place(x[i], y[j], 0, u[i], v[j], 0),
                     place(x[i + 1], y[j], 0, u[i + 1], v[j], 0),
                     place(x[i], y[j + 1], 0, u[i], v[j + 1], 0),
                     place(x[i + 1], y[j + 1], 0, u[i + 1], v[j + 1], 0));
    } else if (l->kind == LAYER_SHADOW || l->kind == LAYER_GROUND) {
        for (int i = 0; i < l->height; i++) {
            float n = ground_nearness(y0 + i);
            quad(place(x0, y0 + i, n, u0, v0 + i, 0), place(x1, y0 + i, n, u1, v0 + i, 0),
                 place(x0, y0 + i + 1, n, u0, v0 + i + 1, 0),
                 place(x1, y0 + i + 1, n, u1, v0 + i + 1, 0));
        }
    } else {
        const float *n = l->nearness;
        float at[4];
        for (int i = 0; i < 4; i++)
            at[i] = l->kind == LAYER_OVERLAY
                        ? screen_nearness
                        : fmaxf(n[0] * (i & 1 ? x1 : x0) + n[1] * (i & 2 ? y1 : y0) + n[2], 0);
        quad(place(x0, y0, at[0], u0, v0, 0), place(x1, y0, at[1], u1, v0, 0),
             place(x0, y1, at[2], u0, v1, 0), place(x1, y1, at[3], u1, v1, 0));
    }
}

/* Two rows belong to the same slope if the road gets wider downwards. */
static bool joined(int above, int below)
{
    return used(above) && used(below) && rows[below].width >= rows[above].width &&
           rows[below].width < rows[above].width * 1.5f + 8;
}

/* The road at full resolution. Rows of the game become strips whose edges
   meet, and the texture runs on between them. */
static void add_ground(void)
{
    for (int y = 0; y < ROWS; y++) {
        const GroundRow *r = &rows[y], *a = r - 1, *b = r + 1;
        if (!used(y) || r->width <= 0)
            continue;
        bool up = joined(y - 1, y), down = joined(y, y + 1);
        float left[2] = {r->left, r->left}, width[2] = {r->width, r->width};
        if (up)
            left[0] = (r->left + a->left) / 2.0f, width[0] = (r->width + a->width) / 2.0f;
        if (down)
            left[1] = (r->left + b->left) / 2.0f, width[1] = (r->width + b->width) / 2.0f;
        // The texture runs towards the horizon. Far rows skip most of it.
        float v[2] = {r->v + 0.5f, r->v + 0.5f};
        int ahead = up ? (a->v - r->v) & (TILE_HEIGHT - 1) : 0;
        int behind = down ? (r->v - b->v) & (TILE_HEIGHT - 1) : 0;
        if (ahead <= 8)
            v[0] = fminf(v[0] + ahead / 2.0f, TILE_HEIGHT - 0.5f);
        if (behind <= 8)
            v[1] = fmaxf(v[1] - behind / 2.0f, 0.5f);
        float shade = r->shade & 0xff, near[2] = {width[0] / 800, width[1] / 800};
        int first = (int)floorf((-MARGIN - fmaxf(left[0], left[1])) / fmaxf(r->width, 1));
        int last =
            (int)ceilf((SCREEN_WIDTH + MARGIN - fminf(left[0], left[1])) / fmaxf(r->width, 1));
        for (int i = SDL_max(first, -64); i < SDL_min(last, 64); i++) {
            int tile = r->tile[i < 0 ? 0 : i ? 2 : 1];
            if (tile < 0 || tile >= TILES)
                continue;
            float top = tile * TILE_HEIGHT;
            quad(
                place(left[0] + i * width[0], y, near[0], 0, top + v[0], shade),
                place(left[0] + (i + 1) * width[0], y, near[0], TILE_WIDTH, top + v[0], shade),
                place(left[1] + i * width[1], y + 1, near[1], 0, top + v[1], shade),
                place(left[1] + (i + 1) * width[1], y + 1, near[1], TILE_WIDTH, top + v[1], shade));
        }
    }
}

static bool resize(Target *t, int width, int height)
{
    if (t->width == width && t->height == height)
        return true;
    if (!t->texture) {
        glGenTextures(1, &t->texture);
        glGenFramebuffers(1, &t->framebuffer);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t->texture);
    parameters(GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, t->framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->texture, 0);
    t->width = width;
    t->height = height;
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

void stereo_palette(const uint8_t new_palette[768])
{
    if (memcmp(palette, new_palette, sizeof palette))
        colors_known = false;
    memcpy(palette, new_palette, sizeof palette);
}

static void color_pictures(void)
{
    float part = (float)SDL_min(scene.picture_rows, ATLAS_SIZE) / ATLAS_SIZE;
    glBindFramebuffer(GL_FRAMEBUFFER, color_framebuffer);
    glViewport(0, 0, ATLAS_SIZE, ATLAS_SIZE);
    glUseProgram(color_program);
    quad((Vertex){-1, -1, 0, 0, 0, 1}, (Vertex){1, -1, 1, 0, 0, 1},
         (Vertex){-1, 2 * part - 1, 0, part, 0, 1}, (Vertex){1, 2 * part - 1, 1, part, 0, 1});
    bind();
    glDrawArrays(GL_TRIANGLES, 0, count);
    count = 0;
    glActiveTexture(GL_TEXTURE0 + COLORS);
    glBindTexture(GL_TEXTURE_2D, textures[COLORS - ATLAS]);
    glGenerateMipmap(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    colors_known = true;
}

void stereo_render(int eye, bool race, float parallax, int width, int height)
{
    Target *t = &targets[eye > 0];
    if (!resize(t, width, height))
        return;
    if (race && !colors_known)
        color_pictures();
    glBindFramebuffer(GL_FRAMEBUFFER, t->framebuffer);
    if (!race) {
        display_draw(width, height);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return;
    }
    shift = eye * parallax;
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(program);
    glUniform2f(scale_location, fmaxf(width / 320.0f, 1), fmaxf(height / 200.0f, 1));
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // The game leaves out the first row and the last ones.
    int above = height / SCREEN_HEIGHT, below = (3 + scene.border) * height / SCREEN_HEIGHT;
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, below, width, height - above - below);
    for (int i = 0; i < scene.count; i++) {
        const Layer *l = &scene.layers[i];
        if (i && (l->kind == LAYER_PICTURE) != (l[-1].kind == LAYER_PICTURE))
            flush(l->kind == LAYER_PICTURE ? ATLAS : PICTURES);
        add_layer(l);
        if (l->kind == LAYER_GROUND) {
            // The drawn rows stay below, for tiles that are missing.
            flush(ATLAS);
            add_ground();
            flush(TILE_ATLAS);
        }
    }
    flush(scene.count && scene.layers[scene.count - 1].kind == LAYER_PICTURE ? PICTURES : ATLAS);
    glDisable(GL_SCISSOR_TEST);
    const float top = ATLAS_SIZE - SCREEN_HEIGHT;
    quad((Vertex){0, 0, 0, top, 0, 1}, (Vertex){320, 0, 320, top, 0, 1},
         (Vertex){0, 200, 0, ATLAS_SIZE, 0, 1}, (Vertex){320, 200, 320, ATLAS_SIZE, 0, 1});
    flush(ATLAS);
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* A quad over the whole of clip space before the matrix, for one or two pictures */
static void begin_show(const float matrix[16], bool anaglyph)
{
    glUseProgram(show_program);
    glUniformMatrix4fv(matrix_location, 1, GL_FALSE, matrix);
    glUniform1f(show_view_location, anaglyph);
    quad((Vertex){-1, 1, 0, 1, 0, 1}, (Vertex){1, 1, 1, 1, 0, 1}, (Vertex){-1, -1, 0, 0, 0, 1},
         (Vertex){1, -1, 1, 0, 0, 1});
    bind();
}

static void show(int left, int right)
{
    glActiveTexture(GL_TEXTURE0 + ATLAS);
    glBindTexture(GL_TEXTURE_2D, targets[left].texture);
    glActiveTexture(GL_TEXTURE0 + TILE_ATLAS);
    glBindTexture(GL_TEXTURE_2D, targets[right].texture);
    glDrawArrays(GL_TRIANGLES, 0, count);
}

static void end_show(void)
{
    count = 0;
    glActiveTexture(GL_TEXTURE0 + ATLAS);
    glBindTexture(GL_TEXTURE_2D, textures[0]);
    glActiveTexture(GL_TEXTURE0 + TILE_ATLAS);
    glBindTexture(GL_TEXTURE_2D, textures[1]);
    glActiveTexture(GL_TEXTURE0);
}

void stereo_screen(int eye, const float clip_from_seat[16])
{
    // Half the size and the distance in meters. The parallax in main.c fits it.
    static const float place[] = {1.6f, 0, 0, 0, 0, -1.2f, 0, 0, 0, 0, 1, 0, 0, 0, 3, 1};
    float matrix[16];
    matrix_multiply(clip_from_seat, place, matrix);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    begin_show(matrix, false);
    // The screen covers fewer pixels in most headsets than the picture has.
    glActiveTexture(GL_TEXTURE0 + ATLAS);
    glBindTexture(GL_TEXTURE_2D, targets[eye > 0].texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    if (epoxy_has_gl_extension("GL_EXT_texture_filter_anisotropic"))
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 8);
    glGenerateMipmap(GL_TEXTURE_2D);
    show(eye > 0, eye > 0);
    end_show();
}

void stereo_show(View view, int width, int height)
{
    glViewport(0, 0, width, height);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    static const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    begin_show(identity, view == VIEW_ANAGLYPH);
    bool pair = view == VIEW_SIDE_BY_SIDE;
    for (int i = 0; i <= pair; i++) {
        // Displays stretch each half to the full width.
        SDL_Rect box = display_box(width, height);
        if (pair)
            box.x = box.x / 2 + i * width / 2, box.w /= 2;
        glViewport(box.x, box.y, box.w, box.h);
        show(i, view == VIEW_ANAGLYPH ? 1 : i);
    }
    end_show();
}
