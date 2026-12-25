/* SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com> */
#include "bytes.h"
#include "guest.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { NOT_FOUND = 2, NO_PATH = 3, TOO_MANY = 4, DENIED = 5, BAD_HANDLE = 6 };

/* Resolve a DOS path to uppercase components separated by slashes. Parent
   directories never lead out of the drive. */
static int resolve(const Dos *dos, const char *path, char out[128])
{
    int drive = dos->drive;
    if (path[0] && path[1] == ':') {
        drive = toupper((unsigned char)path[0]) - 'A';
        path += 2;
    }
    if (drive != 2 && drive != 3)
        return -1;
    size_t n = 0;
    if (*path != '\\' && *path != '/') {
        n = strlen(dos->cwd[drive - 2]);
        memcpy(out, dos->cwd[drive - 2], n);
    }
    out[n] = 0;
    while (*path) {
        size_t length = strcspn(path, "\\/");
        // The game pads some names with spaces.
        size_t used = length;
        while (used && path[used - 1] == ' ')
            used--;
        if (used == 2 && !memcmp(path, "..", 2)) {
            char *slash = strrchr(out, '/');
            n = slash ? slash - out : 0;
        } else if (used && !(used == 1 && *path == '.')) {
            if (n + used + 2 > 128)
                return -1;
            if (n)
                out[n++] = '/';
            for (size_t i = 0; i < used; i++)
                out[n++] = toupper((unsigned char)path[i]);
        }
        out[n] = 0;
        path += length;
        path += *path != 0;
    }
    return drive;
}

/* Find a path below a directory of the host, whatever its case. */
static bool find_host(const char *root, const char *path, char *out, size_t size)
{
    if ((size_t)snprintf(out, size, "%s", root) >= size)
        return false;
    while (*path) {
        size_t length = strcspn(path, "/"), n = strlen(out);
        DIR *dir = opendir(out);
        if (!dir)
            return false;
        bool found = false;
        for (struct dirent *e; !found && (e = readdir(dir));)
            if (strlen(e->d_name) == length && !strncasecmp(e->d_name, path, length)) {
                if (n + length + 2 > size)
                    break;
                snprintf(out + n, size - n, "/%s", e->d_name);
                found = true;
            }
        closedir(dir);
        if (!found)
            return false;
        path += length;
        path += *path != 0;
    }
    return true;
}

static int create(const Dos *dos, const char *path)
{
    char host[2048];
    if (snprintf(host, sizeof host, "%s/%s", dos->saves, path) >= (int)sizeof host)
        return -1;
    for (char *p = host + strlen(dos->saves); (p = strchr(p, '/')); p++) {
        *p = 0;
        if (mkdir(host, 0777) && errno != EEXIST)
            return -1;
        *p = '/';
    }
    return open(host, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
}

static int open_host(const Dos *dos, const char *path, bool *saved)
{
    char host[2048];
    *saved = find_host(dos->saves, path, host, sizeof host);
    if (!*saved && !find_host(dos->root, path, host, sizeof host))
        return -1;
    struct stat info;
    int fd = open(host, (*saved ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    if (fd >= 0 && (fstat(fd, &info) || !S_ISREG(info.st_mode))) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool write_all(int fd, const uint8_t *data, size_t size)
{
    for (size_t done = 0; done < size;) {
        ssize_t n = write(fd, data + done, size - done);
        if (n <= 0)
            return false;
        done += n;
    }
    return true;
}

bool dos_save(const Dos *dos, const char *path, const uint8_t *data, size_t size)
{
    int fd = create(dos, path);
    if (fd < 0)
        return false;
    bool ok = write_all(fd, data, size);
    return !close(fd) && ok;
}

bool dos_saved(const Dos *dos, const char *path)
{
    char host[2048];
    return find_host(dos->saves, path, host, sizeof host);
}

static bool is_directory(const Dos *dos, int drive, const char *path)
{
    if (!*path)
        return true;
    if (drive == 3) {
        const CdFile *f = cd_find(dos->cd, path);
        return f && f->directory;
    }
    char host[2048];
    struct stat info;
    return (find_host(dos->root, path, host, sizeof host) ||
            find_host(dos->saves, path, host, sizeof host)) &&
           !stat(host, &info) && S_ISDIR(info.st_mode);
}

/* Changes go to a copy in the save directory. */
static bool make_writable(const Dos *dos, DosFile *f)
{
    if (f->copied)
        return true;
    off_t position = lseek(f->fd, 0, SEEK_CUR), at = 0;
    int fd = create(dos, f->path);
    if (fd < 0)
        return false;
    uint8_t data[4096];
    for (ssize_t n; (n = pread(f->fd, data, sizeof data, at)) > 0; at += n)
        if (!write_all(fd, data, n)) {
            close(fd);
            return false;
        }
    close(f->fd);
    f->fd = fd;
    f->copied = true;
    return lseek(fd, position, SEEK_SET) == position;
}

static void close_file(DosFile *f)
{
    if (f->kind == FILE_HOST)
        close(f->fd);
    f->kind = FILE_FREE;
}

void dos_close_all(Dos *dos)
{
    for (int i = 0; i < DOS_FILES; i++)
        close_file(&dos->files[i]);
}

uint32_t dos_position(const DosFile *f)
{
    return f->kind == FILE_HOST ? lseek(f->fd, 0, SEEK_CUR) : f->position;
}

bool dos_reopen(const Dos *dos, DosFile *f, const char *path, uint32_t position)
{
    if (f->kind == FILE_CD) {
        f->position = position;
        return (f->cd = cd_find(dos->cd, path)) && !f->cd->directory;
    }
    if (f->kind != FILE_HOST)
        return true;
    strcpy(f->path, path);
    f->fd = open_host(dos, path, &f->copied);
    return f->fd >= 0 && lseek(f->fd, position, SEEK_SET) == position;
}

uint8_t *dos_load(Dos *dos, const char *path, size_t *size)
{
    bool saved;
    char resolved[128];
    int fd = resolve(dos, path, resolved) == 2 ? open_host(dos, resolved, &saved) : -1;
    struct stat info;
    if (fd < 0)
        return NULL;
    uint8_t *data = NULL;
    if (!fstat(fd, &info) && info.st_size < 1 << 26 && (data = malloc(info.st_size + 1))) {
        *size = info.st_size;
        if (pread(fd, data, *size, 0) != (ssize_t)*size) {
            free(data);
            data = NULL;
        }
    }
    close(fd);
    return data;
}

bool dos_store(Dos *dos, const char *path, const void *data, size_t size)
{
    int fd = create(dos, path);
    if (fd < 0)
        return false;
    bool ok = write_all(fd, data, size);
    return !close(fd) && ok;
}

static int fail(Regs *r, int error)
{
    set_low(&r->eax, error);
    set_carry(r, true);
    return error;
}

static const char *string(Guest *g, const Regs *r, uint16_t segment, uint32_t offset)
{
    for (uint32_t n = 0; n < 256; n++) {
        const uint8_t *p = guest_pointer(g, r, segment, offset + n, 1);
        if (!p)
            return NULL;
        if (!*p)
            return (const char *)p - n;
    }
    return NULL;
}

static void open_file(Guest *g, Regs *r, bool new)
{
    Dos *dos = &g->dos;
    const char *name = string(g, r, r->ds, r->edx);
    char path[128];
    int drive, handle = 0;
    while (handle < DOS_FILES && dos->files[handle].kind)
        handle++;
    if (!name) {
        fail(r, NOT_FOUND);
        return;
    }
    if (handle == DOS_FILES) {
        fail(r, TOO_MANY);
        return;
    }
    DosFile *f = &dos->files[handle];
    *f = (DosFile){0};
    if (!strcasecmp(name, "MSCD001"))
        f->kind = FILE_DRIVER;
    else if ((drive = resolve(dos, name, path)) < 0) {
        fail(r, NO_PATH);
        return;
    } else if (drive == 3) {
        if (new || !(f->cd = cd_find(dos->cd, path)) || f->cd->directory) {
            fail(r, new ? DENIED : NOT_FOUND);
            return;
        }
        f->kind = FILE_CD;
    } else {
        f->fd = new ? create(dos, path) : open_host(dos, path, &f->copied);
        if (f->fd < 0) {
            if (g->trace)
                fprintf(stderr, "missing C:%s\n", path);
            fail(r, NOT_FOUND);
            return;
        }
        f->copied |= new;
        f->writable = new || (r->eax & 3);
        f->kind = FILE_HOST;
        strcpy(f->path, path);
    }
    if (f->kind != FILE_DRIVER)
        snprintf(dos->last, sizeof dos->last, "%c:%.120s", 'A' + drive, path);
    if (g->trace)
        fprintf(stderr, "%s %s\n", new ? "create" : "open", dos->last);
    r->eax = r->real ? (r->eax & 0xffff0000) | (handle + DOS_FIRST) : (uint32_t)handle + DOS_FIRST;
    set_carry(r, false);
}

static DosFile *file(Dos *dos, const Regs *r)
{
    unsigned handle = (r->ebx & 0xffff) - DOS_FIRST;
    return handle < DOS_FILES && dos->files[handle].kind ? &dos->files[handle] : NULL;
}

static void transfer(Guest *g, Regs *r, bool out)
{
    uint32_t size = r->real ? r->ecx & 0xffff : r->ecx;
    unsigned handle = r->ebx & 0xffff;
    DosFile *f = file(&g->dos, r);
    uint8_t *data = guest_pointer(g, r, r->ds, r->edx, size);
    ssize_t done = -1;
    if (!data || (!f && handle >= DOS_FIRST)) {
        fail(r, data ? BAD_HANDLE : DENIED);
        return;
    }
    if (!f) // Standard streams
        done = out ? (ssize_t)fwrite(data, 1, size, stdout) : 0;
    else if (f->kind == FILE_CD && !out) {
        done = cd_read(g->cd, f->cd, f->position, data, size);
        f->position += done;
    } else if (f->kind == FILE_HOST && !out)
        done = read(f->fd, data, size);
    else if (f->kind == FILE_HOST && f->writable && make_writable(&g->dos, f)) {
        if (size)
            done = write_all(f->fd, data, size) ? (ssize_t)size : -1;
        else
            done = ftruncate(f->fd, lseek(f->fd, 0, SEEK_CUR));
    }
    if (done < 0) {
        fail(r, DENIED);
        return;
    }
    if (!out) // The CPU caches translated code, and overlays may replace it.
        uc_ctl_remove_cache(g->cpu, data - g->mem, data - g->mem + size);
    if (r->real)
        set_low(&r->eax, done);
    else
        r->eax = done;
    set_carry(r, false);
}

static void seek(Dos *dos, Regs *r)
{
    DosFile *f = file(dos, r);
    int64_t offset = (int32_t)((r->ecx & 0xffff) << 16 | (r->edx & 0xffff));
    int whence = r->eax & 255;
    if (!f || f->kind == FILE_DRIVER || whence > 2) {
        fail(r, BAD_HANDLE);
        return;
    }
    if (f->kind == FILE_CD) {
        offset += whence == 1 ? f->position : whence == 2 ? f->cd->size : 0;
        if (offset < 0) {
            fail(r, DENIED);
            return;
        }
        f->position = offset;
    } else if ((offset = lseek(f->fd, offset, whence)) < 0) {
        fail(r, DENIED);
        return;
    }
    set_low(&r->eax, offset);
    set_low(&r->edx, offset >> 16);
    set_carry(r, false);
}

bool dos_int(Guest *g, Regs *r)
{
    Dos *dos = &g->dos;
    unsigned ah = r->eax >> 8 & 255, al = r->eax & 255;
    char path[128];
    const char *name;
    uint8_t *p;
    switch (ah) {
    case 0x02:
        putchar(r->edx & 255);
        break;
    case 0x09:
        for (uint32_t at = r->edx; (p = guest_pointer(g, r, r->ds, at, 1)) && *p != '$'; at++)
            if (*p != '\r')
                putchar(*p);
        fflush(stdout);
        break;
    case 0x0b:
        r->eax &= ~255u;
        break;
    case 0x0c: // Flush the keyboard. AL = FFh asks for no further input.
        break;
    case 0x0e:
        if ((r->edx & 255) == 2 || (r->edx & 255) == 3)
            dos->drive = r->edx & 255;
        r->eax = (r->eax & ~255u) | 4;
        break;
    case 0x19:
        r->eax = (r->eax & ~255u) | dos->drive;
        break;
    case 0x25:
        if (!r->real)
            return false;
        put16(g->mem + al * 4, r->edx);
        put16(g->mem + al * 4 + 2, r->ds);
        break;
    case 0x35:
        if (!r->real)
            return false;
        set_low(&r->ebx, get16(g->mem + al * 4));
        r->es = get16(g->mem + al * 4 + 2);
        break;
    case 0x2a:
        set_low(&r->ecx, 1996);
        set_low(&r->edx, 0x0601);
        r->eax = (r->eax & ~255u) | 6;
        break;
    case 0x2c: {
        uint64_t cs = g->now / 10000000;
        set_low(&r->ecx, (cs / 360000 % 24) << 8 | cs / 6000 % 60);
        set_low(&r->edx, (cs / 100 % 60) << 8 | cs % 100);
        break;
    }
    case 0x30:
        set_low(&r->eax, 6);
        set_low(&r->ebx, 0);
        break;
    case 0x3b: {
        int drive = -1;
        if ((name = string(g, r, r->ds, r->edx)))
            drive = resolve(dos, name, path);
        if (drive < 0 || strlen(path) >= sizeof dos->cwd[0] || !is_directory(dos, drive, path)) {
            fail(r, NO_PATH);
            break;
        }
        strcpy(dos->cwd[drive - 2], path);
        set_carry(r, false);
        break;
    }
    case 0x3c:
    case 0x3d:
        open_file(g, r, ah == 0x3c);
        break;
    case 0x3e: {
        DosFile *f = file(dos, r);
        if (!f) {
            fail(r, BAD_HANDLE);
            break;
        }
        close_file(f);
        set_carry(r, false);
        break;
    }
    case 0x3f:
    case 0x40:
        transfer(g, r, ah == 0x40);
        break;
    case 0x42:
        seek(dos, r);
        break;
    case 0x44: {
        DosFile *f = file(dos, r);
        uint32_t size = r->ecx & 0xffff;
        if (al == 0) { // Device or file on drive C
            set_low(&r->edx, !f || f->kind == FILE_DRIVER ? 0x80d3 : 2);
            set_carry(r, false);
        } else if (al == 2 && f && f->kind == FILE_DRIVER &&
                   (p = guest_pointer(g, r, r->ds, r->edx, size)) && mscdex_ioctl(g, p, size)) {
            r->eax = r->real ? (r->eax & 0xffff0000) | size : size;
            set_carry(r, false);
        } else
            fail(r, 1);
        break;
    }
    case 0x48: {
        uint16_t largest, segment = dos_allocate(g, r->ebx, &largest);
        if (segment)
            set_low(&r->eax, segment);
        else {
            fail(r, 8);
            set_low(&r->ebx, largest);
            break;
        }
        set_carry(r, false);
        break;
    }
    case 0x49:
        set_carry(r, !dos_release(g, r->es));
        break;
    case 0x4a: {
        uint16_t largest = dos_resize(g, r->es, r->ebx);
        set_carry(r, false);
        if (largest < (r->ebx & 0xffff)) {
            fail(r, 8);
            set_low(&r->ebx, largest);
        }
        break;
    }
    case 0x4c:
    case 0x00:
        guest_stop(g, ah ? al : 0);
        break;
    default:
        return false;
    }
    return true;
}
