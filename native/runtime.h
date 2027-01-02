#ifndef RDR_RUNTIME_H
#define RDR_RUNTIME_H
#include "scene.h"
#include "impact.h"
#include "schedule.h"

enum { GUEST_IMAGE=0x100000, IMAGE_BYTES=4497384, ARENA=0x800000,
       GUEST_BYTES=0x840000, MAX_BODIES=64 };

typedef struct {
    UpdateBus bus;
    MotionHooks hooks;
    uint8_t *memory;
    uint32_t used, root, manager, records, bucket, count, budget;
    UpdateClock clock;
    ClockOverride override_clock;
    uint32_t body_calls, record_calls, moves;
    uint32_t motion, queries;
    uint32_t controller_current, controller_previous;
    float center[3];
    /* Optional external read-only scene. The host keeps this and the bus
       alive across queries/ticks, and clears it before releasing either.
       Direct queries use the supplied filters. Scheduled motion supplies
       its own filters. NULL selects the synthetic record-head diagnostic. */
    const SceneSource *scene;
    const ImpactServices *impacts;
    SceneCandidate broadphase_candidates[MAX_BODIES];
    uint32_t broadphase_count, broadphase_position;
    uint32_t broadphase_group, broadphase_chain;
    int broadphase_ready;
    int failed;
} Runtime;

/* The caller owns GUEST_BYTES bytes and supplies the recovered image at
   GUEST_IMAGE. A failure during a frame invalidates this instance. */
int runtime_init(Runtime *rt, uint8_t *memory, uint32_t bytes, unsigned count);
int runtime_tick(Runtime *rt, float dt, const uint8_t *packet, unsigned size,
                 const float impulse[3]);
/* A non-null schedule replaces the diagnostic holder pass for one tick.
   The events must address this arena's bound records. Frame and delta
   refer to the clock after override and clamping. */
int runtime_tick_scheduled(Runtime *rt, float dt, const uint8_t *packet, unsigned size,
                           const float impulse[3], const PhysicsSchedule *schedule);
/* Opt in for scheduled scene hits only. Keep services and scene stable
   until unbound (pass NULL). Discard provisional effects on frame failure. */
int runtime_bind_impacts(Runtime *rt, const ImpactServices *services);
/* Invoke the same query as scheduled motion. A bound scene accepts 1..4096
   units across visits, probes, descents and face tests. The synthetic path
   keeps its original 1..1000000 limit. Only a hit commits the point. */
int runtime_scene_query(Runtime *rt, const float start[3], const float end[3],
                        uint32_t budget, float hit[3]);
#endif
