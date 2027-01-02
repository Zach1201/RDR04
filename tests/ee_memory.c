#include "ee_memory.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define REQUIRE(condition) do { \
    if (!(condition)) { fprintf(stderr, "EE memory check failed: %d\n", __LINE__); \
                        return 1; } \
} while (0)

static uint8_t ee_ram[EE_RAM_BYTES];
static uint8_t ee_scratchpad[EE_SCRATCHPAD_BYTES];

int main(void) {
    uint8_t low[8] = {0};
    uint8_t high[8];
    uint8_t before[8];
    EEMemoryRegion regions[] = {
        {0x00100000, sizeof low, low},
        {0x70000000, sizeof high, high}
    };
    EEMemory memory;
    memset(high, 0xa5, sizeof high);
    REQUIRE(ee_memory_init(&memory, regions, 2));
    REQUIRE(ee_memory_contains(&memory, 0x00100000, sizeof low));
    REQUIRE(ee_memory_contains(&memory, 0x70000004, 4));
    REQUIRE(!ee_memory_contains(&memory, 0x00100007, 2));
    REQUIRE(!ee_memory_contains(&memory, UINT32_MAX, 2));

    REQUIRE(ee_memory_write_u32(&memory, 0x00100004, UINT32_C(0x78563412)));
    uint32_t value = 0;
    REQUIRE(ee_memory_read_u32(&memory, 0x00100004, &value));
    REQUIRE(value == UINT32_C(0x78563412));
    REQUIRE(!ee_memory_read_u32(&memory, 0x00100006, &value));

    memcpy(before, high, sizeof high);
    REQUIRE(!ee_memory_write(&memory, 0x70000007, &value, 2));
    REQUIRE(!memcmp(before, high, sizeof high));
    REQUIRE(!ee_memory_write(&memory, 0x70000000, NULL, 1));
    REQUIRE(ee_memory_write(&memory, 0x70000000, NULL, 0));

    EEMemoryRegion overlap[] = {
        {0, 4, low}, {3, 4, high}
    };
    REQUIRE(!ee_memory_init(&memory, overlap, 2));
    REQUIRE(ee_memory_init(&memory, NULL, 0));
    REQUIRE(!ee_memory_contains(&memory, 0, 0));
    memory.regions = NULL;
    memory.count = 1;
    REQUIRE(!ee_memory_contains(&memory, 0, 0));

    EEMemoryRegion ee_regions[2];
    REQUIRE(ee_memory_map_ee(&memory, ee_regions, ee_ram, sizeof ee_ram,
                             ee_scratchpad, sizeof ee_scratchpad));
    REQUIRE(ee_memory_contains(&memory, 0x01f60000, 0x20000));
    REQUIRE(ee_memory_contains(&memory, 0x70000000, 0x4000));
    REQUIRE(!ee_memory_contains(&memory, 0x10000000, 4));
    REQUIRE(!ee_memory_map_ee(&memory, ee_regions, ee_ram, sizeof ee_ram - 1,
                              ee_scratchpad, sizeof ee_scratchpad));
    puts("PASS caller-owned 32 MiB EE RAM, scratchpad, bounded regions, and little-endian transfers");
    return 0;
}
