#include "ee_memory.h"

#include <stddef.h>

static int span_end(uint32_t address, uint32_t size, uint64_t *end) {
    if (!end || (uint64_t)address + size > UINT32_MAX + UINT64_C(1))
        return 0;
    *end = (uint64_t)address + size;
    return 1;
}

static int region_for(const EEMemory *memory, uint32_t address, uint32_t size,
                      uint32_t *index) {
    uint64_t end;
    if (!memory || (memory->count && !memory->regions) ||
        !span_end(address, size, &end))
        return 0;
    for (uint32_t i = 0; i < memory->count; ++i) {
        const EEMemoryRegion *region = &memory->regions[i];
        uint64_t region_end;
        if (!region->data || !region->size ||
            !span_end(region->address, region->size, &region_end))
            continue;
        if (address >= region->address &&
            end <= region_end) {
            if (index)
                *index = i;
            return 1;
        }
    }
    return 0;
}

int ee_memory_init(EEMemory *memory, EEMemoryRegion *regions, uint32_t count) {
    if (!memory || (count && !regions))
        return 0;
    for (uint32_t i = 0; i < count; ++i) {
        const EEMemoryRegion *a = &regions[i];
        uint64_t a_end;
        if (!a->data || !a->size || !span_end(a->address, a->size, &a_end))
            return 0;
        for (uint32_t j = 0; j < i; ++j) {
            const EEMemoryRegion *b = &regions[j];
            uint64_t b_end = (uint64_t)b->address + b->size;
            if ((uint64_t)a->address < b_end &&
                (uint64_t)b->address < a_end)
                return 0;
        }
    }
    memory->regions = regions;
    memory->count = count;
    return 1;
}

int ee_memory_map_ee(EEMemory *memory, EEMemoryRegion regions[2],
                     uint8_t *ram, uint32_t ram_bytes,
                     uint8_t *scratchpad, uint32_t scratchpad_bytes) {
    if (!memory || !regions || !ram || !scratchpad ||
        ram_bytes != EE_RAM_BYTES || scratchpad_bytes != EE_SCRATCHPAD_BYTES)
        return 0;
    regions[0] = (EEMemoryRegion){EE_RAM_BASE, EE_RAM_BYTES, ram};
    regions[1] = (EEMemoryRegion){EE_SCRATCHPAD_BASE, EE_SCRATCHPAD_BYTES,
                                  scratchpad};
    return ee_memory_init(memory, regions, 2);
}

int ee_memory_contains(const EEMemory *memory, uint32_t address, uint32_t size) {
    return region_for(memory, address, size, NULL);
}

int ee_memory_read(const EEMemory *memory, uint32_t address, void *out,
                   uint32_t size) {
    uint32_t index;
    if (size && !out)
        return 0;
    if (!region_for(memory, address, size, &index))
        return 0;
    if (size)
        for (uint32_t i = 0; i < size; ++i)
            ((uint8_t *)out)[i] = memory->regions[index].data
                [address - memory->regions[index].address + i];
    return 1;
}

int ee_memory_write(EEMemory *memory, uint32_t address, const void *value,
                    uint32_t size) {
    uint32_t index;
    if (size && !value)
        return 0;
    if (!region_for(memory, address, size, &index))
        return 0;
    if (size)
        for (uint32_t i = 0; i < size; ++i)
            memory->regions[index].data
                [address - memory->regions[index].address + i] =
                ((const uint8_t *)value)[i];
    return 1;
}

int ee_memory_read_u32(const EEMemory *memory, uint32_t address, uint32_t *out) {
    uint8_t bytes[4];
    if (!out || !ee_memory_read(memory, address, bytes, sizeof bytes))
        return 0;
    *out = (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
    return 1;
}

int ee_memory_write_u32(EEMemory *memory, uint32_t address, uint32_t value) {
    const uint8_t bytes[4] = {
        (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16),
        (uint8_t)(value >> 24)
    };
    return ee_memory_write(memory, address, bytes, sizeof bytes);
}
