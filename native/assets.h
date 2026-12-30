#ifndef RDR_ASSETS_H
#define RDR_ASSETS_H
#include <stdint.h>

/* All reads must fill the requested span. No direct file or OS dependency. */
typedef struct {
    void *state;
    uint64_t size;
    int (*read)(void *state, uint64_t offset, uint8_t *dest, uint32_t bytes);
} Disc;
typedef struct { uint64_t start; uint32_t size; } Extent;
typedef struct {
    Extent file;
    uint32_t count, directory_bytes, names_bytes;
} Archive;
typedef struct { uint32_t name_offset, offset, size, stored; } Asset;

/* ASCII, slash-separated, relative ISO paths. No multi-extent files. */
int iso_find(const Disc *disc, const char *path, Extent *file);
int archive_open(const Disc *disc, const char *path, Archive *archive);
int archive_entry(const Disc *disc, const Archive *archive, uint32_t index, Asset *entry);
/* Separate scratch and output buffers. Discard output on any failure. */
int archive_load(const Disc *disc, const Archive *archive, uint32_t index,
                 uint8_t *scratch, uint32_t capacity, uint8_t *out, uint32_t size);
int inflate_raw(const uint8_t *data, uint32_t length, uint8_t *out, uint32_t size);
#endif
