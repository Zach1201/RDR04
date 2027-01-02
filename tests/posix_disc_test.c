#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "posix_disc.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define REQUIRE(test) do { if (!(test)) { \
    fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #test); return 1; \
} } while (0)

int main(int argc, char **argv) {
    REQUIRE(argc == 1 || (argc == 2 && chdir(argv[1]) == 0));
    char name[] = "rdr-disc-XXXXXX";
    int writer = mkstemp(name);
    REQUIRE(writer >= 0);
    int reader = open(name, O_RDONLY);
    REQUIRE(unlink(name) == 0);
    REQUIRE(reader >= 0);
    REQUIRE(write(writer, "00testingX", 10) == 10);
    REQUIRE(lseek(reader, 5, SEEK_SET) == 5);

    PosixDisc file;
    REQUIRE(posix_disc_init(&file, reader, 2, 7));
    REQUIRE(!posix_disc_init(&file, writer, 2, 7));
    REQUIRE(!posix_disc_init(&file, reader, 9, 2));
    REQUIRE(!posix_disc_init(&file, reader, UINT64_MAX, 1));
    REQUIRE(!posix_disc_init(&file, reader, 0, UINT64_MAX));
    REQUIRE(!posix_disc_init(&file, -1, 0, 5));
    int ends[2];
    REQUIRE(pipe(ends) == 0);
    REQUIRE(!posix_disc_init(&file, ends[0], 0, 5));
    REQUIRE(close(ends[0]) == 0 && close(ends[1]) == 0);
    REQUIRE(file.fd == reader && file.base == 2 && file.disc.size == 7);
    Disc *disc = &file.disc;
    uint8_t bytes[8] = {0};
    REQUIRE(disc->read(disc->state, 0, bytes, 7));
    REQUIRE(memcmp(bytes, "testing", 8) == 0);
    REQUIRE(!disc->read(disc->state, 1, bytes, 7));
    REQUIRE(!disc->read(disc->state, UINT64_MAX, bytes, 1));
    REQUIRE(!disc->read(disc->state, 0, NULL, 1));
    REQUIRE(disc->read(disc->state, 7, bytes, 0));
    REQUIRE(lseek(reader, 0, SEEK_CUR) == 5);

    /* Simulate a file shrinking after validation. The first pread succeeds
       partially, then reaches EOF. No partial data may become visible. */
    memset(bytes, 0x5a, sizeof bytes);
    REQUIRE(ftruncate(writer, 4) == 0);
    REQUIRE(!disc->read(disc->state, 0, bytes, 7));
    REQUIRE(memcmp(bytes, "ZZZZZZZZ", 8) == 0);
    REQUIRE(disc->read(disc->state, 0, bytes, 2));
    REQUIRE(memcmp(bytes, "teZZZZZZ", 8) == 0);

    /* Exercise the per-read staging limit on both sides of its boundary. */
    enum { MAX_TEST_READ = 16 * 1024 * 1024 };
    REQUIRE(ftruncate(writer, MAX_TEST_READ + 1) == 0);
    REQUIRE(posix_disc_init(&file, reader, 0, MAX_TEST_READ + 1));
    uint8_t *large = malloc((size_t)MAX_TEST_READ + 1);
    REQUIRE(large != NULL);
    memset(large, 0x5a, (size_t)MAX_TEST_READ + 1);
    REQUIRE(disc->read(disc->state, 0, large, MAX_TEST_READ));
    /* Growing the truncated file preserves the first four bytes. */
    REQUIRE(memcmp(large, "00te", 4) == 0);
    for (size_t i = 4; i < (size_t)MAX_TEST_READ; ++i) REQUIRE(large[i] == 0);
    REQUIRE(large[MAX_TEST_READ] == 0x5a);
    memset(large, 0x5a, (size_t)MAX_TEST_READ + 1);
    REQUIRE(!disc->read(disc->state, 0, large, MAX_TEST_READ + 1));
    for (size_t i = 0; i < (size_t)MAX_TEST_READ + 1; ++i)
        REQUIRE(large[i] == 0x5a);
    free(large);

#ifndef __ANDROID__
    /* Only the Linux host creates a sparse multi-GiB file. */
    off_t high = (off_t)UINT32_MAX + 3;
    REQUIRE(pwrite(writer, "HIGH", 4, high) == 4);
    REQUIRE(posix_disc_init(&file, reader, 0, high + 4));
    REQUIRE(disc->read(disc->state, high, bytes, 4));
    REQUIRE(memcmp(bytes, "HIGHZZZZ", 8) == 0);
    REQUIRE(posix_disc_init(&file, reader, high, 4));
    REQUIRE(disc->read(disc->state, 1, bytes, 3));
    REQUIRE(memcmp(bytes, "IGHHZZZZ", 8) == 0);
#endif
    REQUIRE(lseek(reader, 0, SEEK_CUR) == 5);
    REQUIRE(close(reader) == 0 && close(writer) == 0);
    puts("PASS POSIX disc: read-only slice, borrowed cursor, 16 MiB limit, short-read isolation");
    return 0;
}
