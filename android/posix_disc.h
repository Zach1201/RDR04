#ifndef RDR_POSIX_DISC_H
#define RDR_POSIX_DISC_H

#include "assets.h"

/* Borrow a read-only regular file for synchronous Disc calls. Keep the file
   open and unchanged, and the initialized object at a stable address. The
   caller owns the descriptor. Offsets in disc are relative to the slice. */
typedef struct {
    Disc disc;
    int fd;
    uint64_t base;
} PosixDisc;

/* No output changes on failure. Each read stages at most 16 MiB. */
int posix_disc_init(PosixDisc *out, int fd, uint64_t base, uint64_t length);

#endif
