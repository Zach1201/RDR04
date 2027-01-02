#include "update.h"
#include <float.h>

static int field(const UpdateBus *bus, uint32_t base, unsigned offset,
                 unsigned width, uint32_t *out) {
    if (!base || (base & (width - 1)) || base > UINT32_MAX - offset - (width - 1))
        return 0;
    return bus->load(bus->state, base + offset, width, out);
}

int update_children(const UpdateBus *bus, uint32_t owner, uint32_t *remaining) {
    uint32_t node;
    if (!bus || !bus->load || !bus->dispatch || !remaining ||
        !field(bus, owner, 0x10, 4, &node))
        return 0;
    while (node) {
        uint32_t next, enabled, table, target;
        if (!*remaining) return 0;
        --*remaining;
        /* The guest saves the sibling before calling a potentially mutating method. */
        if (!field(bus, node, 12, 1, &enabled) || !field(bus, node, 8, 4, &next))
            return 0;
        if (enabled && (!field(bus, node, 0, 4, &table) ||
                        !field(bus, table, 12, 4, &target) ||
                        !target || (target & 3) ||
                        !bus->dispatch(bus->state, target, node, 0)))
            return 0;
        node = next;
    }
    return 1;
}

static int invoke(const UpdateBus *bus, uint32_t object, unsigned table_offset,
                  unsigned slot, uint32_t argument) {
    uint32_t table, target;
    return field(bus, object, table_offset, 4, &table) &&
           field(bus, table, slot, 4, &target) && target && !(target & 3) &&
           bus->dispatch(bus->state, target, object, argument);
}

static int record_address(const UpdateBus *bus, uint32_t manager,
                          uint32_t index, uint32_t *result) {
    if (index == UINT16_MAX) {
        *result = 0;
        return 1;
    }
    uint32_t base;
    if (index > UINT16_MAX || !field(bus, manager, 0x34, 4, &base) ||
        !base || base > UINT32_MAX - index * 0x2c0) return 0;
    *result = base + index * 0x2c0;
    return 1;
}

int update_records(const UpdateBus *bus, uint32_t manager, uint32_t *remaining) {
    if (!bus || !bus->load || !bus->dispatch || !remaining) return 0;
    for (uint32_t group = 2; ; ++group) {
        uint32_t count, heads, index, record;
        if (!field(bus, manager, 0xdc, 2, &count) || count > UINT16_MAX) return 0;
        if (group >= count) break;
        if (!field(bus, manager, 0xe0, 4, &heads) ||
            !field(bus, heads, group * 10, 2, &index) ||
            !record_address(bus, manager, index, &record)) return 0;
        while (record) {
            uint32_t next, holder, object;
            if (!*remaining) return 0;
            --*remaining;
            if (!field(bus, record, 0, 2, &index) ||
                !record_address(bus, manager, index, &next) ||
                !field(bus, record, 0x14, 4, &holder)) return 0;
            if (holder) {
                if (!field(bus, holder, 0, 4, &object)) return 0;
                if (object && !invoke(bus, object, 0, 0x38, record)) return 0;
            }
            if (!bus->dispatch(bus->state, 0x2bc400, manager, record)) return 0;
            record = next;
        }
    }
    return 1; /* 002B9070 only calls the empty 002BC6C0. */
}

int queue_update(const UpdateBus *bus, uint32_t wrapper) {
    uint32_t group, value, groups, base, count;
    if (!bus || !bus->load || !bus->store_word ||
        !field(bus, wrapper, 0x14, 4, &group) ||
        !field(bus, wrapper, 0x18, 4, &value) ||
        !field(bus, 0x79eea4, 0, 4, &groups) || group >= groups ||
        !field(bus, 0x79eea8, 0, 4, &base) || !base) return 0;
    uint64_t address = base + (uint64_t)group * 0x654;
    if (address + 0x654 > (uint64_t)UINT32_MAX + 1) return 0;
    uint32_t bucket = (uint32_t)address;
    if (!field(bus, bucket, 4, 4, &count) || count > 200) return 0;
    if (count == 200) return 1;
    uint32_t entry = bucket + 8 + count * 8;
    return bus->store_word(bus->state, entry + 4, wrapper) &&
           bus->store_word(bus->state, entry, value) &&
           bus->store_word(bus->state, bucket + 4, count + 1);
}

int update_registered(const UpdateBus *bus, uint32_t wrapper) {
    uint32_t manager;
    return bus && bus->load && bus->dispatch && bus->store_word &&
           field(bus, wrapper, 0x1c, 4, &manager) &&
           invoke(bus, manager, 0x84, 0x0c, 0) && queue_update(bus, wrapper);
}

int consume_clock_override(ClockOverride *clock, float scaled) {
    if (!clock || clock->pending>255) return -1;
    if (!clock->pending) return 0;
    float sum=clock->accumulated+scaled,selected=clock->nominal;
    if (!(sum>=-FLT_MAX && sum<=FLT_MAX)) return -1;
    if (!clock->busy && selected==0) {
        if (!(clock->rate>0 && clock->rate<=FLT_MAX)) return -1;
        selected=1.0f/clock->rate;
    }
    if (!(selected>=-FLT_MAX && selected<=FLT_MAX)) return -1;
    clock->scaled=scaled;
    clock->accumulated=sum;
    clock->pending=0;
    clock->published=selected;
    return 1;
}

int finish_clock(UpdateClock *clock, float minimum, float maximum) {
    if (!clock || !(minimum > 0 && minimum <= maximum && maximum <= FLT_MAX))
        return 0;
    float dt = clock->seconds;
    if (!(dt >= -FLT_MAX && dt <= FLT_MAX)) return 0;
    if (dt < minimum) dt = minimum;
    if (dt > maximum) dt = maximum;
    clock->seconds = dt;
    clock->reciprocal = 1.0f / dt;
    ++clock->iterations;
    return 1;
}
