/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "cd.h"
#include "bytes.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { MODE2_HEADER = 24, MAX_FILES = 4096, MAX_DEPTH = 8 };

static bool read_sector(const Cd *cd, uint32_t sector, uint8_t *out)
{
    off_t at = (off_t)sector * CD_RAW + MODE2_HEADER;
    return pread(cd->fd, out, CD_SECTOR, at) == CD_SECTOR;
}

static bool read_directory(Cd *cd, const char *path, uint32_t sector, uint32_t size, int depth)
{
    uint8_t data[CD_SECTOR];
    if (depth > MAX_DEPTH)
        return false;
    for (uint32_t at = 0; at < size; at += CD_SECTOR) {
        if (!read_sector(cd, sector + at / CD_SECTOR, data))
            return false;
        for (unsigned p = 0; p + 34 <= CD_SECTOR && data[p]; p += data[p]) {
            const uint8_t *r = data + p;
            unsigned length = r[32];
            if (p + r[0] > CD_SECTOR || 33 + length > r[0])
                return false;
            if (length == 1 && r[33] < 2) // This directory and its parent
                continue;
            if (cd->count == MAX_FILES)
                return false;
            CdFile *f = &cd->files[cd->count];
            *f = (CdFile){.sector = get32(r + 2), .size = get32(r + 10), .directory = r[25] & 2};
            int n = snprintf(f->path, sizeof f->path, "%s%s%.*s", path, *path ? "/" : "",
                             (int)length, (const char *)r + 33);
            if (n >= (int)sizeof f->path)
                return false;
            f->path[strcspn(f->path, ";")] = 0;
            cd->count++;
            if (f->directory && !read_directory(cd, f->path, f->sector, f->size, depth + 1))
                return false;
        }
    }
    return true;
}

/* The names in the sheet have the case of the original installation. */
static int open_image(const char *cue, const char *name)
{
    const char *slash = strrchr(cue, '/');
    char path[4096];
    int n = snprintf(path, sizeof path, "%.*s%s", slash ? (int)(slash - cue + 1) : 0, cue, name);
    return n < (int)sizeof path ? open(path, O_RDONLY | O_CLOEXEC) : -1;
}

bool cd_open(Cd *cd, const char *cue)
{
    *cd = (Cd){.fd = -1};
    FILE *f = fopen(cue, "r");
    if (!f) {
        perror(cue);
        return false;
    }
    char line[512], name[256], type[32];
    unsigned number, index, minute, second, frame;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " FILE \"%255[^\"]\"", name) == 1) {
            if (cd->fd < 0)
                cd->fd = open_image(cue, name);
        } else if (sscanf(line, " TRACK %u %31s", &number, type) == 2) {
            if (number != (unsigned)cd->tracks + 1 || number > 99)
                break;
            cd->audio[cd->tracks++] = !strcmp(type, "AUDIO");
        } else if (sscanf(line, " INDEX %u %u:%u:%u", &index, &minute, &second, &frame) == 4 &&
                   index == 1 && cd->tracks)
            cd->start[cd->tracks - 1] = (minute * 60 + second) * CD_FPS + frame;
    }
    fclose(f);
    struct stat info;
    uint8_t volume[CD_SECTOR];
    if (cd->fd < 0 || !cd->tracks || fstat(cd->fd, &info)) {
        fprintf(stderr, "%s: no usable image\n", cue);
        cd_close(cd);
        return false;
    }
    cd->start[cd->tracks] = info.st_size / CD_RAW;
    cd->files = calloc(MAX_FILES, sizeof *cd->files);
    if (!cd->files || !read_sector(cd, 16, volume) || memcmp(volume + 1, "CD001", 5) ||
        !read_directory(cd, "", get32(volume + 158), get32(volume + 166), 0)) {
        fprintf(stderr, "%s: no ISO 9660 file system\n", cue);
        cd_close(cd);
        return false;
    }
    return true;
}

void cd_close(Cd *cd)
{
    if (cd->fd >= 0)
        close(cd->fd);
    free(cd->files);
    *cd = (Cd){.fd = -1};
}

const CdFile *cd_find(const Cd *cd, const char *path)
{
    for (size_t i = 0; i < cd->count; i++)
        if (!strcasecmp(cd->files[i].path, path))
            return &cd->files[i];
    return NULL;
}

size_t cd_read(const Cd *cd, const CdFile *file, uint32_t offset, void *out, size_t size)
{
    if (offset >= file->size)
        return 0;
    if (size > file->size - offset)
        size = file->size - offset;
    uint8_t data[CD_SECTOR];
    size_t done = 0;
    while (done < size) {
        uint32_t at = offset + done, skip = at % CD_SECTOR;
        size_t n = CD_SECTOR - skip < size - done ? CD_SECTOR - skip : size - done;
        if (!read_sector(cd, file->sector + at / CD_SECTOR, data))
            break;
        memcpy((uint8_t *)out + done, data + skip, n);
        done += n;
    }
    return done;
}

bool cd_read_audio(const Cd *cd, uint32_t sector, uint8_t out[CD_RAW])
{
    return pread(cd->fd, out, CD_RAW, (off_t)sector * CD_RAW) == CD_RAW;
}

uint32_t cd_msf(uint32_t sector)
{
    sector += CD_PREGAP;
    return sector % CD_FPS | sector / CD_FPS % 60 << 8 | sector / CD_FPS / 60 << 16;
}

uint32_t cd_sector(uint32_t msf)
{
    uint32_t at = ((msf >> 16 & 255) * 60 + (msf >> 8 & 255)) * CD_FPS + (msf & 255);
    return at < CD_PREGAP ? 0 : at - CD_PREGAP;
}
