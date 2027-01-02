#ifndef RDR_EE_MEMORY_H
#define RDR_EE_MEMORY_H

#include <stdint.h>

/*
 * A deliberately sparse, caller-owned view of the 32-bit PS2 EE address
 * space.  This is an address checker and byte transfer primitive, not a
 * virtual-memory allocator and not a CPU implementation.  A transfer must
 * fit wholly inside one registered region; invalid or unmapped transfers
 * fail without changing the destination region.
 */
typedef struct {
    uint32_t address;
    uint32_t size;
    uint8_t *data;
} EEMemoryRegion;

typedef struct {
    EEMemoryRegion *regions;
    uint32_t count;
} EEMemory;

enum {
    EE_RAM_BASE = 0x00000000u,
    EE_RAM_BYTES = 0x02000000u,
    EE_SCRATCHPAD_BASE = 0x70000000u,
    EE_SCRATCHPAD_BYTES = 0x00004000u
};

int ee_memory_init(EEMemory *memory, EEMemoryRegion *regions, uint32_t count);
/* Register caller-owned 32 MiB RDRAM and 16 KiB EE scratchpad. KSEG aliases,
   hardware registers, and other MMIO are intentionally not mapped. */
int ee_memory_map_ee(EEMemory *memory, EEMemoryRegion regions[2],
                     uint8_t *ram, uint32_t ram_bytes,
                     uint8_t *scratchpad, uint32_t scratchpad_bytes);
int ee_memory_contains(const EEMemory *memory, uint32_t address, uint32_t size);
int ee_memory_read(const EEMemory *memory, uint32_t address, void *out,
                   uint32_t size);
int ee_memory_write(EEMemory *memory, uint32_t address, const void *value,
                    uint32_t size);
int ee_memory_read_u32(const EEMemory *memory, uint32_t address, uint32_t *out);
int ee_memory_write_u32(EEMemory *memory, uint32_t address, uint32_t value);

#endif
