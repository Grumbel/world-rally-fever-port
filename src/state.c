/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "state.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { VERSION = 1, PAGE = 4096, VALUES = 15, FPU_VALUES = 11 };
enum { MACHINE = offsetof(Guest, machine_end) - offsetof(Guest, now) };

static const int registers[VALUES] = {
    UC_X86_REG_EAX, UC_X86_REG_EBX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_ESI,
    UC_X86_REG_EDI, UC_X86_REG_EBP, UC_X86_REG_ESP, UC_X86_REG_CS,  UC_X86_REG_SS,
    UC_X86_REG_DS,  UC_X86_REG_ES,  UC_X86_REG_FS,  UC_X86_REG_GS,  UC_X86_REG_EFLAGS};
static const int fpu_registers[FPU_VALUES] = {UC_X86_REG_FPCW, UC_X86_REG_FPSW, UC_X86_REG_FPTAG,
                                              UC_X86_REG_FP0,  UC_X86_REG_FP1,  UC_X86_REG_FP2,
                                              UC_X86_REG_FP3,  UC_X86_REG_FP4,  UC_X86_REG_FP5,
                                              UC_X86_REG_FP6,  UC_X86_REG_FP7};

typedef struct {
    uint32_t kind, writable, position;
    char path[128];
} SavedFile;

/* Pages of memory follow that are not empty, each after its number. */
typedef struct {
    char magic[8];
    uint32_t version, size, machine_size, sound_size;
    Page page;
    char program[128];
    Launcher launcher;
    uint32_t registers[VALUES];
    uint8_t fpu[FPU_VALUES][16];
    uint8_t machine[MACHINE], sound[SOUND_STATE];
    uint8_t keys[64], down[128];
    uint32_t key_read, key_write;
    int32_t drive;
    char cwd[2][64];
    SavedFile files[DOS_FILES];
} Header;

static const uint32_t last_page = UINT32_MAX;
static const char magic[8] = "WRFsave";

static bool valid(const Header *h)
{
    return !memcmp(h->magic, magic, sizeof magic) && h->version == VERSION &&
           h->size == sizeof *h && h->machine_size == MACHINE && h->sound_size == SOUND_STATE;
}

static bool access_registers(Guest *g, Header *h, bool write)
{
    uc_err e = UC_ERR_OK;
    for (int i = 0; i < VALUES && !e; i++)
        e = write ? uc_reg_write(g->cpu, registers[i], &h->registers[i])
                  : uc_reg_read(g->cpu, registers[i], &h->registers[i]);
    for (int i = 0; i < FPU_VALUES && !e; i++)
        e = write ? uc_reg_write(g->cpu, fpu_registers[i], h->fpu[i])
                  : uc_reg_read(g->cpu, fpu_registers[i], h->fpu[i]);
    return !e;
}

static void fill(Guest *g, Header *h)
{
    memcpy(h->magic, magic, sizeof magic);
    h->version = VERSION;
    h->size = sizeof *h;
    h->machine_size = MACHINE;
    h->sound_size = SOUND_STATE;
    SDL_LockMutex(g->screen->lock);
    h->page = g->screen->page;
    SDL_UnlockMutex(g->screen->lock);
    memcpy(h->program, g->program, sizeof h->program);
    h->launcher = g->launcher;
    memcpy(h->machine, &g->now, MACHINE);
    sound_save(&g->sound, h->sound);
    SDL_LockMutex(g->lock);
    memcpy(h->keys, g->keys, sizeof h->keys);
    for (int i = 0; i < 128; i++)
        h->down[i] = g->down[i];
    h->key_read = g->key_read;
    h->key_write = g->key_write;
    SDL_UnlockMutex(g->lock);
    h->drive = g->dos.drive;
    memcpy(h->cwd, g->dos.cwd, sizeof h->cwd);
    for (int i = 0; i < DOS_FILES; i++) {
        const DosFile *f = &g->dos.files[i];
        if (!f->kind)
            continue;
        SavedFile *s = &h->files[i];
        s->kind = f->kind;
        s->writable = f->writable;
        s->position = dos_position(f);
        snprintf(s->path, sizeof s->path, "%s", f->kind == FILE_CD ? f->cd->path : f->path);
    }
}

bool state_save(Guest *g, const char *path)
{
    static const uint8_t empty[PAGE];
    char temporary[1300];
    snprintf(temporary, sizeof temporary, "%s.new", path);
    Header *h = calloc(1, sizeof *h);
    if (!h || !access_registers(g, h, false)) {
        free(h);
        return SDL_SetError("Cannot read the CPU");
    }
    fill(g, h);
    FILE *file = fopen(temporary, "wb");
    bool ok = file && fwrite(h, sizeof *h, 1, file) == 1;
    free(h);
    for (uint32_t i = 0; ok && i < RAM_SIZE / PAGE; i++) {
        const uint8_t *page = g->mem + i * PAGE;
        if (memcmp(page, empty, PAGE))
            ok = fwrite(&i, sizeof i, 1, file) == 1 && fwrite(page, PAGE, 1, file) == 1;
    }
    ok = ok && fwrite(&last_page, sizeof last_page, 1, file) == 1;
    int error = errno;
    if (file && fclose(file) && ok) {
        error = errno;
        ok = false;
    }
    // An old state stays until the new one is complete.
    if (ok && rename(temporary, path)) {
        error = errno;
        ok = false;
    }
    if (!ok && file)
        unlink(temporary);
    return ok || SDL_SetError("%s", strerror(error));
}

/* Finds files that are incomplete or from another build. */
static bool read_state(FILE *file, Header *h, uint8_t *mem)
{
    if (fread(h, sizeof *h, 1, file) != 1 || !valid(h))
        return SDL_SetError("Not a state of this version");
    for (;;) {
        uint32_t i;
        if (fread(&i, sizeof i, 1, file) != 1)
            return SDL_SetError("The file is incomplete");
        if (i == last_page)
            break;
        if (i >= RAM_SIZE / PAGE || fread(mem + i * PAGE, PAGE, 1, file) != 1)
            return SDL_SetError("The file is damaged");
    }
    h->program[sizeof h->program - 1] = 0;
    h->cwd[0][63] = h->cwd[1][63] = 0;
    for (int i = 0; i < DOS_FILES; i++)
        h->files[i].path[127] = 0;
    return (h->drive == 2 || h->drive == 3) || SDL_SetError("The file is damaged");
}

static bool open_files(const Guest *g, const Header *h, DosFile files[DOS_FILES])
{
    for (int i = 0; i < DOS_FILES; i++) {
        const SavedFile *s = &h->files[i];
        if (s->kind > FILE_DRIVER)
            return SDL_SetError("The file is damaged");
        files[i].kind = s->kind;
        files[i].fd = -1;
        files[i].writable = s->writable;
        if (!dos_reopen(&g->dos, &files[i], s->path, s->position))
            return SDL_SetError("Cannot open %s", s->path);
    }
    return true;
}

/* The player holds other keys than back then. */
static void load_keys(Guest *g, const Header *h)
{
    SDL_LockMutex(g->lock);
    memcpy(g->keys, h->keys, sizeof g->keys);
    g->key_read = h->key_read;
    g->key_write = h->key_write;
    for (int i = 1; i < 128; i++)
        if (g->down[i] != (bool)h->down[i] && g->key_write - g->key_read < sizeof g->keys)
            g->keys[g->key_write++ % sizeof g->keys] = i | (g->down[i] ? 0 : 128);
    SDL_UnlockMutex(g->lock);
}

bool state_load(Guest *g, const char *path, uc_err *error)
{
    FILE *file = fopen(path, "rb");
    if (!file)
        return SDL_SetError("%s", strerror(errno));
    Header *h = malloc(sizeof *h);
    uint8_t *mem = SDL_aligned_alloc(PAGE, RAM_SIZE);
    Dos dos = {.files = {{0}}};
    bool ok = h && mem;
    if (ok) {
        memset(mem, 0, RAM_SIZE);
        ok = read_state(file, h, mem) && open_files(g, h, dos.files);
    }
    fclose(file);
    if (!ok) {
        dos_close_all(&dos);
        SDL_aligned_free(mem);
        free(h);
        return false;
    }

    dos_close_all(&g->dos);
    memcpy(g->dos.files, dos.files, sizeof dos.files);
    g->dos.drive = h->drive;
    memcpy(g->dos.cwd, h->cwd, sizeof h->cwd);
    memcpy(g->program, h->program, sizeof g->program);
    g->launcher = h->launcher;
    g->launcher.demo %= 3;
    g->launcher.track %= 3;
    memcpy(&g->now, h->machine, MACHINE);
    g->dac_index %= sizeof g->dac;
    g->dac_read %= sizeof g->dac;
    load_keys(g, h);
    // The CPU has the memory mapped and translated.
    uc_close(g->cpu);
    g->cpu = NULL;
    SDL_aligned_free(g->mem);
    g->mem = mem;
    g->sound.mem = mem;
    sound_load(&g->sound, h->sound, g->cd, g->now);
    *error = guest_open_cpu(g, g->flat);
    if (!*error && !access_registers(g, h, true))
        *error = UC_ERR_EXCEPTION;
    free(h);
    return true;
}

bool state_page(const char *path, Page *page)
{
    FILE *file = fopen(path, "rb");
    Header *h = malloc(sizeof *h);
    bool ok = file && h && fread(h, sizeof *h, 1, file) == 1 && valid(h);
    if (ok)
        *page = h->page;
    if (file)
        fclose(file);
    free(h);
    return ok;
}
