#ifndef RDR_LOADER_H
#define RDR_LOADER_H
#include "assets.h"

enum { LOADER_SEGMENT=1823667, LOADER_IMAGE=4497384 };
typedef struct {
    uint8_t segment[LOADER_SEGMENT], image[LOADER_IMAGE];
} LoaderScratch;
typedef struct {
    const uint8_t *image;
    uint32_t size, address, entry, steps;
} BootImage;

/* Read the reviewed US boot ELF through Disc and interpret only the loader
   stub. Scratch is disposable on error. The result borrows scratch storage;
   never execute these bytes on the host. The host verifies the revision. */
int load_boot_image(const Disc *disc, LoaderScratch *scratch, BootImage *out);

typedef struct {
    uint32_t pc, number, gp, args[5];
} BootRequest;
/* Validate the only recovered first-service request; never emulate its reply. */
int boot_setupthread_request_valid(const BootRequest *request);
/* After the revision check, map into disjoint guest memory and apply the
   entry's initial stores. Stop at SetupThread without simulating its reply. */
int prepare_boot_memory(const BootImage *image, uint8_t *guest, uint32_t bytes,
                        BootRequest *request);
#endif
