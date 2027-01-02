#ifndef RDR_SCHEDULE_H
#define RDR_SCHEDULE_H

#include "update.h"

/* Internal replay limit, independent of record pool size or guest cadence. */
enum { PHYSICS_MAX_EVENTS = 256 };

typedef struct {
    uint32_t ordinal; /* zero-based within this frame; repeats need new ordinals */
    uint32_t holder, body; /* observed guest identities; zero body is explicit */
} PhysicsEvent;

typedef struct {
    uint32_t frame, delta_bits; /* published 004F7E0C and 004F7DF0 */
    const PhysicsEvent *events;
    uint32_t count;
} PhysicsSchedule;

static inline int physics_word(const UpdateBus *bus, uint32_t address, uint32_t expected) {
    uint32_t value;
    return bus->load(bus->state,address,4,&value) && value==expected;
}

static inline int physics_binding(const UpdateBus *bus, const PhysicsEvent *event) {
    uint32_t h=event->holder, p=event->body, table, ready;
    if (!h || (h&3) || h>UINT32_MAX-0x8f ||
        !bus->load(bus->state,h+0x8c,4,&table) ||
        (table!=0x507508 && table!=0x507198) ||
        !physics_word(bus,table+12,0x2b7030) || !physics_word(bus,h+12,p))
        return 0;
    return !p || (!(p&3) && p<=UINT32_MAX-0x1af &&
                  physics_word(bus,p+0x1ac,0x50c868) &&
                  physics_word(bus,0x50c888,0x3edd08) &&
                  physics_word(bus,0x50c88c,0x3ede40) &&
                  bus->load(bus->state,h+0x8a,1,&ready) &&
                  (ready || physics_word(bus,0x50c890,0x3eea88)));
}

/* Replay one explicit schedule against an already published clock. A count
   of zero means no holder calls; a missing trace cannot establish that. The
   host owns frame selection, stable disjoint event storage and checked guest
   mappings. As in runtime.c, dispatch must route 002B7030 to step_holder and
   003EDE40 to integrate_body. No inference from grid or child membership.
   Preflight all bindings, then recheck after potentially mutating callbacks.
   Charge one unit per attempted holder. On failure discard guest state:
   recovered methods and callbacks can have made partial writes. */
static inline int replay_physics(const UpdateBus *bus, const PhysicsSchedule *schedule,
                                 uint32_t *remaining) {
    if (!bus || !bus->load || !bus->dispatch || !bus->store_word || !bus->store_small ||
        !schedule || !remaining || (schedule->count && !schedule->events) ||
        schedule->count>PHYSICS_MAX_EVENTS || schedule->count>*remaining ||
        !schedule->delta_bits || schedule->delta_bits>=0x7f800000u)
        return 0;
    const PhysicsSchedule s=*schedule;
    if (!physics_word(bus,0x4f7e0c,s.frame) || !physics_word(bus,0x4f7df0,s.delta_bits))
        return 0;
    for (uint32_t i=0; i<s.count; ++i)
        if (s.events[i].ordinal!=i || !physics_binding(bus,&s.events[i])) return 0;
    for (uint32_t i=0; i<s.count; ++i) {
        const PhysicsEvent *event=&s.events[i];
        if (!*remaining || (i && !physics_binding(bus,event))) return 0;
        --*remaining;
        if (!bus->dispatch(bus->state,0x2b7030,event->holder,0) ||
            !physics_word(bus,0x4f7e0c,s.frame) || !physics_word(bus,0x4f7df0,s.delta_bits))
            return 0;
    }
    return 1;
}

#endif
