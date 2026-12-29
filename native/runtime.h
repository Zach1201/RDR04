#ifndef RDR_RUNTIME_H
#define RDR_RUNTIME_H
#include "update.h"

enum { GUEST_IMAGE=0x100000, IMAGE_BYTES=4497384, ARENA=0x800000,
       GUEST_BYTES=0x840000, MAX_BODIES=64 };

typedef struct {
    UpdateBus bus;
    MotionHooks hooks;
    uint8_t *memory;
    uint32_t used, root, manager, records, bucket, count, budget;
    UpdateClock clock;
    uint32_t body_calls, record_calls, moves;
    uint32_t motion, queries;
    float center[3];
    int failed;
} Runtime;

/* The caller owns GUEST_BYTES bytes and supplies the recovered image at
   GUEST_IMAGE. A failure during a frame invalidates this instance. */
int runtime_init(Runtime *rt, uint8_t *memory, uint32_t bytes, unsigned count);
int runtime_tick(Runtime *rt, float dt, const uint8_t *packet, unsigned size,
                 const float impulse[3]);
#endif
