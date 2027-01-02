#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "posix_disc.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

_Static_assert(sizeof(off_t) >= 8, "Disc offsets require large-file support");

/* This is a platform allocation limit per read, not an archive size limit. */
enum { MAX_READ = 16 * 1024 * 1024, MAX_INTERRUPTS = 8 };

static int read_slice(void *state, uint64_t offset, uint8_t *dest, uint32_t bytes) {
    const PosixDisc *file = state;
    if (!file || !dest || bytes > MAX_READ || offset > file->disc.size ||
        bytes > file->disc.size - offset) return 0;
    if (!bytes) return 1;
    uint8_t *pending = malloc(bytes);
    if (!pending) return 0;
    uint32_t done = 0;
    unsigned interrupts = 0;
    while (done < bytes) {
        ssize_t got = pread(file->fd, pending + done, bytes - done,
                            (off_t)(file->base + offset + done));
        if (got < 0 && errno == EINTR && interrupts++ < MAX_INTERRUPTS) continue;
        if (got <= 0) break;
        done += (uint32_t)got;
    }
    if (done == bytes) memcpy(dest, pending, bytes);
    free(pending);
    return done == bytes;
}

int posix_disc_init(PosixDisc *out, int fd, uint64_t base, uint64_t length) {
    struct stat info;
    if (!out || fd < 0 || !length) return 0;
    int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || (flags & O_ACCMODE) != O_RDONLY ||
        fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        base > (uint64_t)info.st_size || length > (uint64_t)info.st_size - base)
        return 0;
    *out = (PosixDisc){{out, length, read_slice}, fd, base};
    return 1;
}
