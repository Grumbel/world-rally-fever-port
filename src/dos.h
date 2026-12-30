/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "cd.h"
#include "regs.h"
#include <stdio.h>

enum { DOS_FILES = 32, DOS_FIRST = 5 };

typedef enum { FILE_FREE, FILE_HOST, FILE_CD, FILE_DRIVER } FileKind;

typedef struct {
    FileKind kind;
    int fd;
    bool writable, copied; // A file from the installation is copied before a write
    char path[128];
    const CdFile *cd;
    uint32_t position;
} DosFile;

/* Drive C is the installation with changes kept in a separate directory.
   Drive D is the CD. */
typedef struct {
    char root[1024], saves[1024];
    const Cd *cd;
    DosFile files[DOS_FILES];
    char cwd[2][64];
    int drive;      // 2 for C and 3 for D
    char last[128]; // File opened most recently, with its drive
} Dos;

/* Replace a file on drive C. The original stays as it is. */
bool dos_save(const Dos *dos, const char *path, const uint8_t *data, size_t size);
bool dos_saved(const Dos *dos, const char *path);

struct Guest;
bool dos_int(struct Guest *g, Regs *r);
void dos_close_all(Dos *dos);
/* Read a whole file of drive C. The caller frees it. */
uint8_t *dos_load(Dos *dos, const char *path, size_t *size);
/* Open a file again that was open when a state was saved. */
bool dos_reopen(const Dos *dos, DosFile *f, const char *path, uint32_t position);
uint32_t dos_position(const DosFile *f);
/* Create or replace a file in the directory for changes. */
bool dos_store(Dos *dos, const char *path, const void *data, size_t size);
