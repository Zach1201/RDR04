#ifndef RDR_IMPACT_H
#define RDR_IMPACT_H
#include "update.h"

/* Optional host binding for the array-motion caller only. The effect bus
   maps the global, object and table; it can be separate from the scene and
   scheduler buses. Both services use bus.state and return exactly 1 on
   success. The allocator must validate the manager and supply a disjoint
   writable object. The host pins the one supported +20 target; guest words
   are identifiers only. No fallback to generic UpdateBus.dispatch. */
typedef struct {
    UpdateBus bus;
    uint32_t target;
    int (*allocate)(void *state, uint32_t manager, uint32_t selector, uint32_t *object);
    int (*dispatch)(void *state, uint32_t target, uint32_t object);
} ImpactServices;

static inline int impact_services_valid(const ImpactServices *s) {
    return s && s->bus.load && s->bus.store_word && s->allocate && s->dispatch &&
           s->target && !(s->target&3);
}

/* 00468E28..00468E58. schedule_motion has already reloaded the entry
   and cleared +280 on a final native query hit. Calls and stores are
   incremental: discard the frame and provisional host effects on failure. */
static inline int impact_response(const ImpactServices *s, const float hit[3]) {
    if (!impact_services_valid(s) || !hit) return 0;
    const UpdateBus *b=&s->bus;
    uint32_t manager, object=0, table, target;
    if (!b->load(b->state,0x4f9f98,4,&manager) || !manager || (manager&3) ||
        s->allocate(b->state,manager,7,&object)!=1 ||
        !object || (object&3) || object>UINT32_MAX-0x63) return 0;

    /* Copy the result point verbatim, including signed zero. */
    for (unsigned i=0;i<3;i++) {
        union { float f; uint32_t u; } word={hit[i]};
        if (!b->store_word(b->state,object+4+4*i,word.u)) return 0;
    }
    if (!b->load(b->state,object+0x60,4,&table) ||
        !table || (table&3) || table>UINT32_MAX-0x23 ||
        !b->load(b->state,table+0x20,4,&target) || target!=s->target) return 0;
    return s->dispatch(b->state,target,object)==1;
}
#endif
