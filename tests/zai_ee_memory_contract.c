/*
 * tests/zai_ee_memory_contract.c
 *
 * Z.ai EE sparse-memory contract regression suite (RDR04 Phase 0).
 *
 * Exercises the caller-owned EEMemory implementation in native/ee_memory.c
 * with synthetic regions only.  Every backing array is wrapped in canary
 * bytes so an out-of-region write is detected even if the memory layer were
 * ever changed to accept it.  Rejected writes are verified against the whole
 * destination buffer; rejected reads are verified to leave the destination
 * untouched, which is the documented contract ("invalid or unmapped
 * transfers fail without changing the destination region", ee_memory.h).
 *
 * No external libraries, no private images, no assertions that vanish under
 * NDEBUG, no undefined behavior in this test code.  A failing check prints
 * the case, field, expected and actual values and the run continues.
 *
 * Exit status: 0 when every check passes, 1 otherwise.
 */
#include "ee_memory.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static unsigned g_checks, g_failures, g_scenarios;

static void record(const char *name, const char *field, const char *expected,
                   const char *actual, int ok) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s] %s: expected %s, actual %s\n", name, field,
                expected, actual);
    }
}

static void check_int(const char *name, const char *field, int expected,
                      int actual) {
    char e[16], a[16];
    snprintf(e, sizeof e, "%d", expected);
    snprintf(a, sizeof a, "%d", actual);
    record(name, field, e, a, expected == actual);
}

static void check_u32(const char *name, const char *field, uint32_t expected,
                      uint32_t actual) {
    char e[24], a[24];
    snprintf(e, sizeof e, "0x%08x", (unsigned)expected);
    snprintf(a, sizeof a, "0x%08x", (unsigned)actual);
    record(name, field, e, a, expected == actual);
}

static void check_bytes(const char *name, const char *field, const void *expected,
                        const void *actual, size_t size) {
    int ok = memcmp(expected, actual, size) == 0;
    ++g_checks;
    if (!ok) {
        const uint8_t *e = expected, *a = actual;
        ++g_failures;
        for (size_t i = 0; i < size; ++i)
            if (e[i] != a[i]) {
                fprintf(stderr, "FAIL [%s] %s: first difference at byte %zu: "
                                "expected 0x%02x, actual 0x%02x\n", name, field, i,
                        (unsigned)e[i], (unsigned)a[i]);
                break;
            }
    }
}

#define CANARY 0xa5u
#define GUARD 0x5cu
#define LOW_ADDRESS 0x00100000u
#define HIGH_ADDRESS 0x70000000u
#define TOP_ADDRESS 0xfffffffcu

/* Three small backing arrays, each surrounded by canary bytes. */
typedef struct {
    uint8_t pre[16];
    uint8_t low[8];
    uint8_t gap_a[16];
    uint8_t high[8];
    uint8_t gap_b[16];
    uint8_t top[4];
    uint8_t post[16];
} Block;

static void block_reset(Block *b, uint8_t fill) {
    memset(b, CANARY, sizeof *b);
    memset(b->low, fill, sizeof b->low);
    memset(b->high, fill, sizeof b->high);
    memset(b->top, fill, sizeof b->top);
}

static void block_check_canaries(const Block *b, const char *name) {
    const uint8_t *bytes = (const uint8_t *)b;
    size_t size = sizeof *b;
    /* Everything outside the three arrays must still be a canary. */
    ptrdiff_t low = (uint8_t *)b->low - bytes, high = (uint8_t *)b->high - bytes,
              top = (uint8_t *)b->top - bytes;
    int ok = 1;
    for (size_t i = 0; i < size; ++i) {
        int inside = (i >= (size_t)low && i < (size_t)low + sizeof b->low) ||
                     (i >= (size_t)high && i < (size_t)high + sizeof b->high) ||
                     (i >= (size_t)top && i < (size_t)top + sizeof b->top);
        if (!inside && bytes[i] != CANARY)
            ok = 0;
    }
    record(name, "canaries", "intact", ok ? "intact" : "modified", ok);
}

/* Two standard regions: [LOW_ADDRESS, +8) and [HIGH_ADDRESS, +8). */
static void standard_memory(EEMemory *memory, EEMemoryRegion regions[2], Block *b) {
    block_reset(b, 0);
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, sizeof b->low, b->low};
    regions[1] = (EEMemoryRegion){HIGH_ADDRESS, sizeof b->high, b->high};
    if (!ee_memory_init(memory, regions, 2)) {
        fprintf(stderr, "FAIL fixture: standard ee_memory_init rejected valid regions\n");
        ++g_failures;
    }
}

static uint8_t expected_low[8], expected_high[8], expected_top[4];

static void expect_standard_state(const Block *b, const char *name) {
    check_bytes(name, "low region", expected_low, b->low, sizeof b->low);
    check_bytes(name, "high region", expected_high, b->high, sizeof b->high);
    check_bytes(name, "top region", expected_top, b->top, sizeof b->top);
    block_check_canaries(b, name);
}

/* ------------------------------------------------------------------ cases */

static void section_init(void) {
    EEMemory memory;
    EEMemoryRegion regions[4];
    Block b;
    uint8_t raw[sizeof(EEMemory)];
    const EEMemoryRegion none[1] = {{0, 0, NULL}};

    ++g_scenarios; /* init_rejects_null_memory */
    check_int("init_rejects_null_memory", "result", 0, ee_memory_init(NULL, NULL, 0));

    ++g_scenarios; /* init_accepts_empty_configuration */
    memset(raw, GUARD, sizeof raw);
    memcpy(&memory, raw, sizeof memory);
    check_int("init_accepts_empty_configuration", "result", 1, ee_memory_init(&memory, NULL, 0));
    check_u32("init_accepts_empty_configuration", "count", 0, memory.count);
    record("init_accepts_empty_configuration", "regions", "NULL",
           memory.regions == NULL ? "NULL" : "non-NULL", memory.regions == NULL);

    ++g_scenarios; /* init_rejects_null_region_array */
    check_int("init_rejects_null_region_array", "result", 0, ee_memory_init(&memory, NULL, 1));

    ++g_scenarios; /* init_rejects_null_data */
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, NULL};
    check_int("init_rejects_null_data", "result", 0, ee_memory_init(&memory, regions, 1));

    ++g_scenarios; /* init_rejects_zero_size */
    block_reset(&b, 0);
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 0, b.low};
    check_int("init_rejects_zero_size", "result", 0, ee_memory_init(&memory, regions, 1));

    ++g_scenarios; /* init_rejects_address_overflow */
    regions[0] = (EEMemoryRegion){0xffffffffu, 2, b.low};
    check_int("init_rejects_address_overflow", "result", 0, ee_memory_init(&memory, regions, 1));

    ++g_scenarios; /* init_accepts_region_ending_at_2_pow_32 */
    regions[0] = (EEMemoryRegion){TOP_ADDRESS, 4, b.top};
    check_int("init_accepts_region_ending_at_2_pow_32", "result", 1, ee_memory_init(&memory, regions, 1));
    check_int("init_accepts_region_ending_at_2_pow_32", "contains", 1,
              ee_memory_contains(&memory, TOP_ADDRESS, 4));
    check_int("init_accepts_region_ending_at_2_pow_32", "contains past end", 0,
              ee_memory_contains(&memory, TOP_ADDRESS, 5));

    ++g_scenarios; /* init_rejects_partial_overlap */
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, b.low};
    regions[1] = (EEMemoryRegion){LOW_ADDRESS + 4, 8, b.high};
    check_int("init_rejects_partial_overlap", "result", 0, ee_memory_init(&memory, regions, 2));

    ++g_scenarios; /* init_rejects_identical_regions */
    regions[1] = (EEMemoryRegion){LOW_ADDRESS, 8, b.high};
    check_int("init_rejects_identical_regions", "result", 0, ee_memory_init(&memory, regions, 2));

    ++g_scenarios; /* init_rejects_contained_region */
    regions[1] = (EEMemoryRegion){LOW_ADDRESS + 1, 2, b.high};
    check_int("init_rejects_contained_region", "result", 0, ee_memory_init(&memory, regions, 2));

    ++g_scenarios; /* init_rejects_one_invalid_among_many */
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, b.low};
    regions[1] = (EEMemoryRegion){HIGH_ADDRESS, 8, b.high};
    regions[2] = (EEMemoryRegion){0x10000000u, 0, b.top};
    check_int("init_rejects_one_invalid_among_many", "result", 0, ee_memory_init(&memory, regions, 3));

    ++g_scenarios; /* init_accepts_adjacent_regions */
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, b.low};
    regions[1] = (EEMemoryRegion){LOW_ADDRESS + 8, 4, b.top};
    check_int("init_accepts_adjacent_regions", "result", 1, ee_memory_init(&memory, regions, 2));

    ++g_scenarios; /* init_accepts_unsorted_regions */
    regions[0] = (EEMemoryRegion){HIGH_ADDRESS, 8, b.high};
    regions[1] = (EEMemoryRegion){LOW_ADDRESS, 8, b.low};
    check_int("init_accepts_unsorted_regions", "result", 1, ee_memory_init(&memory, regions, 2));
    check_int("init_accepts_unsorted_regions", "contains low", 1,
              ee_memory_contains(&memory, LOW_ADDRESS, 8));
    check_int("init_accepts_unsorted_regions", "contains high", 1,
              ee_memory_contains(&memory, HIGH_ADDRESS, 8));

    ++g_scenarios; /* init_failure_leaves_memory_untouched */
    memset(raw, GUARD, sizeof raw);
    memcpy(&memory, raw, sizeof memory);
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, NULL};
    check_int("init_failure_leaves_memory_untouched", "result", 0, ee_memory_init(&memory, regions, 1));
    check_bytes("init_failure_leaves_memory_untouched", "EEMemory bytes", raw, &memory, sizeof memory);

    ++g_scenarios; /* init_accepts_single_byte_region */
    regions[0] = (EEMemoryRegion){0x12345678u, 1, b.top};
    check_int("init_accepts_single_byte_region", "result", 1, ee_memory_init(&memory, regions, 1));
    check_int("init_accepts_single_byte_region", "contains", 1, ee_memory_contains(&memory, 0x12345678u, 1));
    check_int("init_accepts_single_byte_region", "contains 2 bytes", 0, ee_memory_contains(&memory, 0x12345678u, 2));
    (void)none;
}

static void section_contains(void) {
    EEMemory memory;
    EEMemoryRegion regions[2];
    Block b;

    standard_memory(&memory, regions, &b);
    memcpy(expected_low, b.low, 8);
    memcpy(expected_high, b.high, 8);
    memcpy(expected_top, b.top, 4);

    ++g_scenarios; /* empty_configuration_contains_nothing */
    check_int("empty_configuration_contains_nothing", "result", 1, ee_memory_init(&memory, NULL, 0));
    check_int("empty_configuration_contains_nothing", "address 0", 0, ee_memory_contains(&memory, 0, 0));
    check_int("empty_configuration_contains_nothing", "address 0 size 4", 0, ee_memory_contains(&memory, 0, 4));
    check_int("empty_configuration_contains_nothing", "low address", 0, ee_memory_contains(&memory, LOW_ADDRESS, 1));

    ++g_scenarios; /* contains_first_address */
    standard_memory(&memory, regions, &b);
    check_int("contains_first_address", "result", 1, ee_memory_contains(&memory, LOW_ADDRESS, 1));

    ++g_scenarios; /* contains_last_address */
    check_int("contains_last_address", "result", 1, ee_memory_contains(&memory, LOW_ADDRESS + 7, 1));

    ++g_scenarios; /* contains_exact_end */
    check_int("contains_exact_end", "full region", 1, ee_memory_contains(&memory, LOW_ADDRESS, 8));
    check_int("contains_exact_end", "one past end", 0, ee_memory_contains(&memory, LOW_ADDRESS + 8, 1));
    check_int("contains_exact_end", "half from middle", 1, ee_memory_contains(&memory, LOW_ADDRESS + 4, 4));
    check_int("contains_exact_end", "one past from middle", 0, ee_memory_contains(&memory, LOW_ADDRESS + 4, 5));
    check_int("contains_exact_end", "whole region plus one", 0, ee_memory_contains(&memory, LOW_ADDRESS, 9));
    check_int("contains_exact_end", "before start", 0, ee_memory_contains(&memory, LOW_ADDRESS - 1, 1));

    ++g_scenarios; /* contains_zero_size */
    check_int("contains_zero_size", "inside", 1, ee_memory_contains(&memory, LOW_ADDRESS + 3, 0));
    check_int("contains_zero_size", "at first address", 1, ee_memory_contains(&memory, LOW_ADDRESS, 0));
    /* A zero-length span at the exclusive end lies within [start, end]. */
    check_int("contains_zero_size", "at exclusive end", 1, ee_memory_contains(&memory, LOW_ADDRESS + 8, 0));
    check_int("contains_zero_size", "outside", 0, ee_memory_contains(&memory, LOW_ADDRESS + 9, 0));
    check_int("contains_zero_size", "in another region", 1, ee_memory_contains(&memory, HIGH_ADDRESS, 0));

    ++g_scenarios; /* contains_huge_size */
    check_int("contains_huge_size", "UINT32_MAX from region", 0, ee_memory_contains(&memory, LOW_ADDRESS, 0xffffffffu));
    check_int("contains_huge_size", "UINT32_MAX from zero", 0, ee_memory_contains(&memory, 0, 0xffffffffu));
    check_int("contains_huge_size", "wrapping size from low", 0, ee_memory_contains(&memory, LOW_ADDRESS, 0xff100000u));

    ++g_scenarios; /* contains_second_region */
    check_int("contains_second_region", "full", 1, ee_memory_contains(&memory, HIGH_ADDRESS, 8));
    check_int("contains_second_region", "last", 1, ee_memory_contains(&memory, HIGH_ADDRESS + 7, 1));
    check_int("contains_second_region", "past", 0, ee_memory_contains(&memory, HIGH_ADDRESS + 8, 1));

    ++g_scenarios; /* contains_cannot_span_regions */
    check_int("contains_cannot_span_regions", "gap between", 0,
              ee_memory_contains(&memory, LOW_ADDRESS + 4, 8));
    check_int("contains_cannot_span_regions", "from low into high", 0,
              ee_memory_contains(&memory, LOW_ADDRESS, HIGH_ADDRESS - LOW_ADDRESS + 8));

    ++g_scenarios; /* contains_adjacent_regions_still_single_region */
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, b.low};
    regions[1] = (EEMemoryRegion){LOW_ADDRESS + 8, 4, b.top};
    check_int("contains_adjacent_regions_still_single_region", "init", 1, ee_memory_init(&memory, regions, 2));
    check_int("contains_adjacent_regions_still_single_region", "bytes 6..9", 0,
              ee_memory_contains(&memory, LOW_ADDRESS + 6, 4));
    check_int("contains_adjacent_regions_still_single_region", "bytes 8..11", 1,
              ee_memory_contains(&memory, LOW_ADDRESS + 8, 4));

    ++g_scenarios; /* contains_top_of_address_space */
    regions[0] = (EEMemoryRegion){TOP_ADDRESS, 4, b.top};
    check_int("contains_top_of_address_space", "init", 1, ee_memory_init(&memory, regions, 1));
    check_int("contains_top_of_address_space", "full", 1, ee_memory_contains(&memory, TOP_ADDRESS, 4));
    check_int("contains_top_of_address_space", "last byte", 1, ee_memory_contains(&memory, 0xffffffffu, 1));
    check_int("contains_top_of_address_space", "two from last", 0, ee_memory_contains(&memory, 0xffffffffu, 2));
    check_int("contains_top_of_address_space", "start plus five", 0, ee_memory_contains(&memory, TOP_ADDRESS, 5));
    check_int("contains_top_of_address_space", "zero size at address zero", 0, ee_memory_contains(&memory, 0, 0));

    ++g_scenarios; /* contains_null_memory */
    check_int("contains_null_memory", "result", 0, ee_memory_contains(NULL, LOW_ADDRESS, 1));

    ++g_scenarios; /* contains_count_without_regions */
    standard_memory(&memory, regions, &b);
    memory.regions = NULL;
    memory.count = 1;
    check_int("contains_count_without_regions", "result", 0, ee_memory_contains(&memory, LOW_ADDRESS, 1));
}

static void section_transfers(void) {
    EEMemory memory;
    EEMemoryRegion regions[2];
    Block b;
    uint8_t out[16], before[16];
    const uint8_t payload[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint32_t value = 0;

    standard_memory(&memory, regions, &b);
    memcpy(expected_low, b.low, 8);
    memcpy(expected_high, b.high, 8);
    memcpy(expected_top, b.top, 4);

    ++g_scenarios; /* write_then_read_bytes */
    check_int("write_then_read_bytes", "write", 1, ee_memory_write(&memory, LOW_ADDRESS, payload, 8));
    memcpy(expected_low, payload, 8);
    check_int("write_then_read_bytes", "read", 1, ee_memory_read(&memory, LOW_ADDRESS, out, 8));
    check_bytes("write_then_read_bytes", "read back", payload, out, 8);
    expect_standard_state(&b, "write_then_read_bytes");

    ++g_scenarios; /* write_u32_is_little_endian */
    check_int("write_u32_is_little_endian", "write", 1,
              ee_memory_write_u32(&memory, LOW_ADDRESS + 4, UINT32_C(0x78563412)));
    expected_low[4] = 0x12; expected_low[5] = 0x34; expected_low[6] = 0x56; expected_low[7] = 0x78;
    check_int("write_u32_is_little_endian", "read", 1, ee_memory_read_u32(&memory, LOW_ADDRESS + 4, &value));
    check_u32("write_u32_is_little_endian", "value", UINT32_C(0x78563412), value);
    expect_standard_state(&b, "write_u32_is_little_endian");

    ++g_scenarios; /* read_u32_null_out */
    check_int("read_u32_null_out", "result", 0, ee_memory_read_u32(&memory, LOW_ADDRESS, NULL));
    expect_standard_state(&b, "read_u32_null_out");

    ++g_scenarios; /* write_null_value */
    check_int("write_null_value", "size 1", 0, ee_memory_write(&memory, LOW_ADDRESS, NULL, 1));
    expect_standard_state(&b, "write_null_value");
    check_int("write_null_value", "size 0", 1, ee_memory_write(&memory, LOW_ADDRESS, NULL, 0));
    expect_standard_state(&b, "write_null_value");

    ++g_scenarios; /* read_null_out */
    check_int("read_null_out", "size 1", 0, ee_memory_read(&memory, LOW_ADDRESS, NULL, 1));
    check_int("read_null_out", "size 0", 1, ee_memory_read(&memory, LOW_ADDRESS, NULL, 0));
    expect_standard_state(&b, "read_null_out");

    ++g_scenarios; /* zero_length_transfer */
    check_int("zero_length_transfer", "write", 1, ee_memory_write(&memory, LOW_ADDRESS, payload, 0));
    check_int("zero_length_transfer", "read", 1, ee_memory_read(&memory, LOW_ADDRESS, out, 0));
    check_int("zero_length_transfer", "write unmapped", 0, ee_memory_write(&memory, 0x10000000u, payload, 0));
    check_int("zero_length_transfer", "read unmapped", 0, ee_memory_read(&memory, 0x10000000u, out, 0));
    expect_standard_state(&b, "zero_length_transfer");

    ++g_scenarios; /* rejected_write_leaves_destination_unchanged */
    check_int("rejected_write_leaves_destination_unchanged", "past end", 0,
              ee_memory_write(&memory, LOW_ADDRESS + 4, payload, 8));
    expect_standard_state(&b, "rejected_write_leaves_destination_unchanged");
    check_int("rejected_write_leaves_destination_unchanged", "before start", 0,
              ee_memory_write(&memory, LOW_ADDRESS - 4, payload, 8));
    expect_standard_state(&b, "rejected_write_leaves_destination_unchanged");
    check_int("rejected_write_leaves_destination_unchanged", "unmapped", 0,
              ee_memory_write(&memory, 0x10000000u, payload, 4));
    expect_standard_state(&b, "rejected_write_leaves_destination_unchanged");
    check_int("rejected_write_leaves_destination_unchanged", "overflow", 0,
              ee_memory_write(&memory, 0xfffffffeu, payload, 4));
    expect_standard_state(&b, "rejected_write_leaves_destination_unchanged");
    check_int("rejected_write_leaves_destination_unchanged", "one byte past end", 0,
              ee_memory_write_u32(&memory, LOW_ADDRESS + 5, 1));
    expect_standard_state(&b, "rejected_write_leaves_destination_unchanged");

    ++g_scenarios; /* rejected_read_leaves_destination_untouched */
    memset(out, GUARD, sizeof out);
    check_int("rejected_read_leaves_destination_untouched", "past end", 0,
              ee_memory_read(&memory, LOW_ADDRESS + 4, out, 8));
    check_int("rejected_read_leaves_destination_untouched", "unmapped", 0,
              ee_memory_read(&memory, 0x10000000u, out, 4));
    check_int("rejected_read_leaves_destination_untouched", "overflow", 0,
              ee_memory_read(&memory, 0xfffffffeu, out, 4));
    memset(before, GUARD, sizeof before);
    check_bytes("rejected_read_leaves_destination_untouched", "destination", before, out, sizeof out);
    check_int("rejected_read_leaves_destination_untouched", "u32 past end", 0,
              ee_memory_read_u32(&memory, LOW_ADDRESS + 6, &value));
    expect_standard_state(&b, "rejected_read_leaves_destination_untouched");

    ++g_scenarios; /* read_does_not_modify_region */
    memcpy(before, b.low, 8);
    check_int("read_does_not_modify_region", "read", 1, ee_memory_read(&memory, LOW_ADDRESS, out, 8));
    check_bytes("read_does_not_modify_region", "region", before, b.low, 8);
    check_int("read_does_not_modify_region", "read_u32", 1, ee_memory_read_u32(&memory, LOW_ADDRESS, &value));
    check_bytes("read_does_not_modify_region", "region after u32", before, b.low, 8);
    expect_standard_state(&b, "read_does_not_modify_region");

    ++g_scenarios; /* odd_sized_transfers */
    check_int("odd_sized_transfers", "write 3", 1, ee_memory_write(&memory, HIGH_ADDRESS, payload, 3));
    memcpy(expected_high, payload, 3);
    check_int("odd_sized_transfers", "write 5", 1, ee_memory_write(&memory, HIGH_ADDRESS + 3, payload + 3, 5));
    memcpy(expected_high + 3, payload + 3, 5);
    expect_standard_state(&b, "odd_sized_transfers");
    check_int("odd_sized_transfers", "read 7", 1, ee_memory_read(&memory, HIGH_ADDRESS, out, 7));
    check_bytes("odd_sized_transfers", "read back", payload, out, 7);

    ++g_scenarios; /* transfer_exactly_fills_region */
    check_int("transfer_exactly_fills_region", "write 8", 1, ee_memory_write(&memory, HIGH_ADDRESS, payload, 8));
    check_int("transfer_exactly_fills_region", "write 9", 0, ee_memory_write(&memory, HIGH_ADDRESS, payload, 9));
    check_int("transfer_exactly_fills_region", "read 8", 1, ee_memory_read(&memory, HIGH_ADDRESS, out, 8));
    check_int("transfer_exactly_fills_region", "read 9", 0, ee_memory_read(&memory, HIGH_ADDRESS, out, 9));

    ++g_scenarios; /* transfer_spanning_adjacent_regions_rejected */
    regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, b.low};
    regions[1] = (EEMemoryRegion){LOW_ADDRESS + 8, 8, b.high};
    check_int("transfer_spanning_adjacent_regions_rejected", "init", 1, ee_memory_init(&memory, regions, 2));
    check_int("transfer_spanning_adjacent_regions_rejected", "write", 0,
              ee_memory_write(&memory, LOW_ADDRESS + 6, payload, 4));
    check_int("transfer_spanning_adjacent_regions_rejected", "read", 0,
              ee_memory_read(&memory, LOW_ADDRESS + 6, out, 4));
    check_bytes("transfer_spanning_adjacent_regions_rejected", "first region", expected_low, b.low, 8);
    check_bytes("transfer_spanning_adjacent_regions_rejected", "second region", expected_high, b.high, 8);
    block_check_canaries(&b, "transfer_spanning_adjacent_regions_rejected");

    ++g_scenarios; /* transfer_extending_beyond_one_region */
    {
        /* Back to two isolated 8-byte regions.  A 16-byte source is used for
           the oversized request so the test never reads past a buffer even if
           the implementation were to accept it. */
        uint8_t big[16];
        memset(big, GUARD, sizeof big);
        memcpy(big, payload, 8);
        standard_memory(&memory, regions, &b);
        memcpy(expected_low, b.low, 8);
        memcpy(expected_high, b.high, 8);
        check_int("transfer_extending_beyond_one_region", "write 4 from +6", 0,
                  ee_memory_write(&memory, LOW_ADDRESS + 6, payload, 4));
        check_int("transfer_extending_beyond_one_region", "write 9 into 8", 0, ee_memory_write(&memory, LOW_ADDRESS, big, 9));
        check_int("transfer_extending_beyond_one_region", "write at end", 0, ee_memory_write(&memory, LOW_ADDRESS + 8, payload, 1));
        check_int("transfer_extending_beyond_one_region", "write before start", 0, ee_memory_write(&memory, LOW_ADDRESS - 1, payload, 2));
        check_int("transfer_extending_beyond_one_region", "read 9 into 8", 0, ee_memory_read(&memory, LOW_ADDRESS, big, 9));
        check_bytes("transfer_extending_beyond_one_region", "first region", expected_low, b.low, 8);
        check_bytes("transfer_extending_beyond_one_region", "second region", expected_high, b.high, 8);
        block_check_canaries(&b, "transfer_extending_beyond_one_region");
    }

    ++g_scenarios; /* address_arithmetic_wraps_to_reject */
    /* size 0xffffffff from address 1: the span exceeds 2^32 and is rejected. */
    check_int("address_arithmetic_wraps_to_reject", "contains", 0, ee_memory_contains(&memory, 1, 0xffffffffu));
    check_int("address_arithmetic_wraps_to_reject", "read", 0, ee_memory_read(&memory, 1, out, 0xffffffffu));
    check_int("address_arithmetic_wraps_to_reject", "write", 0, ee_memory_write(&memory, 1, payload, 0xffffffffu));
    check_int("address_arithmetic_wraps_to_reject", "read at 0xffffffff size 2", 0,
              ee_memory_read(&memory, 0xffffffffu, out, 2));
    block_check_canaries(&b, "address_arithmetic_wraps_to_reject");

    ++g_scenarios; /* top_region_full_access */
    regions[0] = (EEMemoryRegion){TOP_ADDRESS, 4, b.top};
    check_int("top_region_full_access", "init", 1, ee_memory_init(&memory, regions, 1));
    check_int("top_region_full_access", "write u32", 1, ee_memory_write_u32(&memory, TOP_ADDRESS, UINT32_C(0xdeadbeef)));
    check_int("top_region_full_access", "read u32", 1, ee_memory_read_u32(&memory, TOP_ADDRESS, &value));
    check_u32("top_region_full_access", "value", UINT32_C(0xdeadbeef), value);
    expected_top[0] = 0xef; expected_top[1] = 0xbe; expected_top[2] = 0xad; expected_top[3] = 0xde;
    check_int("top_region_full_access", "write 2 at last", 0, ee_memory_write(&memory, 0xffffffffu, payload, 2));
    check_int("top_region_full_access", "write 4 at +1", 0, ee_memory_write(&memory, TOP_ADDRESS + 1, payload, 4));
    check_bytes("top_region_full_access", "top region", expected_top, b.top, 4);
    block_check_canaries(&b, "top_region_full_access");

    standard_memory(&memory, regions, &b);
    memcpy(expected_low, b.low, 8);
    memcpy(expected_high, b.high, 8);
    memcpy(expected_top, b.top, 4);

    ++g_scenarios; /* memory_layer_does_not_require_alignment */
    /* Alignment is enforced by the CPU, not by the byte-transfer layer. */
    check_int("memory_layer_does_not_require_alignment", "write u32 at +1", 1,
              ee_memory_write_u32(&memory, LOW_ADDRESS + 1, UINT32_C(0x01020304)));
    check_int("memory_layer_does_not_require_alignment", "read u32 at +1", 1,
              ee_memory_read_u32(&memory, LOW_ADDRESS + 1, &value));
    check_u32("memory_layer_does_not_require_alignment", "value", UINT32_C(0x01020304), value);
    expected_low[1] = 0x04; expected_low[2] = 0x03; expected_low[3] = 0x02; expected_low[4] = 0x01;
    expect_standard_state(&b, "memory_layer_does_not_require_alignment");

    ++g_scenarios; /* write_from_guarded_source_reads_only_requested_bytes */
    {
        uint8_t source[12];
        memset(source, GUARD, sizeof source);
        memcpy(source + 4, payload, 8);
        check_int("write_from_guarded_source", "write 4", 1, ee_memory_write(&memory, HIGH_ADDRESS, source + 4, 4));
        memcpy(expected_high, payload, 4);
        expect_standard_state(&b, "write_from_guarded_source");
        check_bytes("write_from_guarded_source", "source untouched", (const uint8_t[]){GUARD, GUARD, GUARD, GUARD}, source, 4);
    }

    ++g_scenarios; /* independent_instances_do_not_share_state */
    {
        EEMemory first, second;
        EEMemoryRegion first_regions[1], second_regions[1];
        Block other;
        block_reset(&other, 0x11);
        first_regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, b.low};
        second_regions[0] = (EEMemoryRegion){LOW_ADDRESS, 8, other.low};
        check_int("independent_instances_do_not_share_state", "init first", 1, ee_memory_init(&first, first_regions, 1));
        check_int("independent_instances_do_not_share_state", "init second", 1, ee_memory_init(&second, second_regions, 1));
        check_int("independent_instances_do_not_share_state", "write first", 1, ee_memory_write(&first, LOW_ADDRESS, payload, 8));
        memcpy(expected_low, payload, 8);
        check_int("independent_instances_do_not_share_state", "read second", 1, ee_memory_read(&second, LOW_ADDRESS, out, 8));
        check_bytes("independent_instances_do_not_share_state", "second unchanged", (const uint8_t[]){0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11}, out, 8);
        expect_standard_state(&b, "independent_instances_do_not_share_state");
        block_check_canaries(&other, "independent_instances_do_not_share_state");
    }

    ++g_scenarios; /* instances_sharing_backing_see_each_other */
    {
        /* The caller owns the backing arrays: two descriptors over the same
           array are two views of one memory, by construction. */
        EEMemory first, second;
        EEMemoryRegion first_regions[1] = {{LOW_ADDRESS, 8, b.low}};
        EEMemoryRegion second_regions[1] = {{LOW_ADDRESS, 8, b.low}};
        check_int("instances_sharing_backing_see_each_other", "init", 1,
                  ee_memory_init(&first, first_regions, 1) && ee_memory_init(&second, second_regions, 1));
        check_int("instances_sharing_backing_see_each_other", "write first", 1, ee_memory_write_u32(&first, LOW_ADDRESS, UINT32_C(0x0a0b0c0d)));
        check_int("instances_sharing_backing_see_each_other", "read second", 1, ee_memory_read_u32(&second, LOW_ADDRESS, &value));
        check_u32("instances_sharing_backing_see_each_other", "value", UINT32_C(0x0a0b0c0d), value);
        expected_low[0] = 0x0d; expected_low[1] = 0x0c; expected_low[2] = 0x0b; expected_low[3] = 0x0a;
        expect_standard_state(&b, "instances_sharing_backing_see_each_other");
    }
}

/* 32 MiB of guest RDRAM and 16 KiB of scratchpad, as the diagnostic bridge
   allocates them.  Static storage keeps the fixture out of the stack. */
static uint8_t ee_ram[EE_RAM_BYTES];
static uint8_t ee_scratchpad[EE_SCRATCHPAD_BYTES];

static void section_map_ee(void) {
    EEMemory memory;
    EEMemoryRegion regions[2];
    uint8_t out[4], value4[4] = {0x11, 0x22, 0x33, 0x44};
    uint32_t value = 0;
    const uint32_t ram_end = EE_RAM_BASE + EE_RAM_BYTES;
    const uint32_t scratch_end = EE_SCRATCHPAD_BASE + EE_SCRATCHPAD_BYTES;

    memset(ee_ram, 0, sizeof ee_ram);
    memset(ee_scratchpad, 0, sizeof ee_scratchpad);

    ++g_scenarios; /* map_ee_accepts_exact_sizes */
    check_int("map_ee_accepts_exact_sizes", "result", 1,
              ee_memory_map_ee(&memory, regions, ee_ram, EE_RAM_BYTES, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_u32("map_ee_accepts_exact_sizes", "region 0 address", EE_RAM_BASE, regions[0].address);
    check_u32("map_ee_accepts_exact_sizes", "region 0 size", EE_RAM_BYTES, regions[0].size);
    check_u32("map_ee_accepts_exact_sizes", "region 1 address", EE_SCRATCHPAD_BASE, regions[1].address);
    check_u32("map_ee_accepts_exact_sizes", "region 1 size", EE_SCRATCHPAD_BYTES, regions[1].size);
    check_u32("map_ee_accepts_exact_sizes", "count", 2, memory.count);

    ++g_scenarios; /* map_ee_ram_boundaries */
    check_int("map_ee_ram_boundaries", "first byte", 1, ee_memory_contains(&memory, 0, 1));
    check_int("map_ee_ram_boundaries", "whole", 1, ee_memory_contains(&memory, 0, EE_RAM_BYTES));
    check_int("map_ee_ram_boundaries", "last byte", 1, ee_memory_contains(&memory, ram_end - 1, 1));
    check_int("map_ee_ram_boundaries", "one past", 0, ee_memory_contains(&memory, ram_end, 1));
    check_int("map_ee_ram_boundaries", "last word", 1, ee_memory_contains(&memory, ram_end - 4, 4));
    check_int("map_ee_ram_boundaries", "word over end", 0, ee_memory_contains(&memory, ram_end - 3, 4));
    check_int("map_ee_ram_boundaries", "whole plus one", 0, ee_memory_contains(&memory, 0, EE_RAM_BYTES + 1));

    ++g_scenarios; /* map_ee_ram_last_word_roundtrip */
    check_int("map_ee_ram_last_word_roundtrip", "write", 1, ee_memory_write_u32(&memory, ram_end - 4, UINT32_C(0x12345678)));
    check_int("map_ee_ram_last_word_roundtrip", "read", 1, ee_memory_read_u32(&memory, ram_end - 4, &value));
    check_u32("map_ee_ram_last_word_roundtrip", "value", UINT32_C(0x12345678), value);
    check_int("map_ee_ram_last_word_roundtrip", "write past", 0, ee_memory_write(&memory, ram_end, value4, 4));
    check_int("map_ee_ram_last_word_roundtrip", "write straddling", 0, ee_memory_write(&memory, ram_end - 2, value4, 4));
    check_bytes("map_ee_ram_last_word_roundtrip", "tail bytes", (const uint8_t[]){0x78, 0x56, 0x34, 0x12}, ee_ram + EE_RAM_BYTES - 4, 4);

    ++g_scenarios; /* map_ee_scratchpad_boundaries */
    check_int("map_ee_scratchpad_boundaries", "first", 1, ee_memory_contains(&memory, EE_SCRATCHPAD_BASE, 1));
    check_int("map_ee_scratchpad_boundaries", "whole", 1, ee_memory_contains(&memory, EE_SCRATCHPAD_BASE, EE_SCRATCHPAD_BYTES));
    check_int("map_ee_scratchpad_boundaries", "last", 1, ee_memory_contains(&memory, scratch_end - 1, 1));
    check_int("map_ee_scratchpad_boundaries", "one past", 0, ee_memory_contains(&memory, scratch_end, 1));
    check_int("map_ee_scratchpad_boundaries", "last word", 1, ee_memory_contains(&memory, scratch_end - 4, 4));
    check_int("map_ee_scratchpad_boundaries", "word over end", 0, ee_memory_contains(&memory, scratch_end - 3, 4));
    check_int("map_ee_scratchpad_boundaries", "write last byte", 1, ee_memory_write(&memory, scratch_end - 1, value4, 1));
    check_u32("map_ee_scratchpad_boundaries", "stored", 0x11, ee_scratchpad[EE_SCRATCHPAD_BYTES - 1]);
    check_int("map_ee_scratchpad_boundaries", "write first", 1, ee_memory_write_u32(&memory, EE_SCRATCHPAD_BASE, UINT32_C(0x89abcdef)));
    check_bytes("map_ee_scratchpad_boundaries", "stored",
                (const uint8_t[]){0xef, 0xcd, 0xab, 0x89}, ee_scratchpad, 4);

    ++g_scenarios; /* map_ee_unmapped_peripherals */
    check_int("map_ee_unmapped_peripherals", "0x10000000", 0, ee_memory_contains(&memory, 0x10000000u, 4));
    check_int("map_ee_unmapped_peripherals", "GS registers 0x12000000", 0, ee_memory_contains(&memory, 0x12000000u, 4));
    check_int("map_ee_unmapped_peripherals", "DMAC 0x10008000", 0, ee_memory_contains(&memory, 0x10008000u, 4));
    check_int("map_ee_unmapped_peripherals", "VU memory 0x11000000", 0, ee_memory_contains(&memory, 0x11000000u, 4));
    check_int("map_ee_unmapped_peripherals", "scratchpad second half 0x70004000", 0, ee_memory_contains(&memory, 0x70004000u, 4));
    check_int("map_ee_unmapped_peripherals", "gap after RAM", 0, ee_memory_contains(&memory, 0x02000000u, 4));
    check_int("map_ee_unmapped_peripherals", "ksegment 0x80000000", 0, ee_memory_contains(&memory, 0x80000000u, 4));
    check_int("map_ee_unmapped_peripherals", "ksegment 0xbfc00000", 0, ee_memory_contains(&memory, 0xbfc00000u, 4));
    check_int("map_ee_unmapped_peripherals", "read from gap", 0, ee_memory_read(&memory, 0x02000000u, out, 4));
    check_int("map_ee_unmapped_peripherals", "write to MMIO", 0, ee_memory_write(&memory, 0x10000000u, value4, 4));
    check_int("map_ee_unmapped_peripherals", "write to scratchpad alias 0x70004000", 0, ee_memory_write(&memory, 0x70004000u, value4, 4));

    ++g_scenarios; /* map_ee_rejects_wrong_sizes */
    check_int("map_ee_rejects_wrong_sizes", "ram short by one", 0,
              ee_memory_map_ee(&memory, regions, ee_ram, EE_RAM_BYTES - 1, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_int("map_ee_rejects_wrong_sizes", "ram long by one", 0,
              ee_memory_map_ee(&memory, regions, ee_ram, EE_RAM_BYTES + 1, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_int("map_ee_rejects_wrong_sizes", "scratchpad short", 0,
              ee_memory_map_ee(&memory, regions, ee_ram, EE_RAM_BYTES, ee_scratchpad, EE_SCRATCHPAD_BYTES - 1));
    check_int("map_ee_rejects_wrong_sizes", "scratchpad long", 0,
              ee_memory_map_ee(&memory, regions, ee_ram, EE_RAM_BYTES, ee_scratchpad, EE_SCRATCHPAD_BYTES + 1));
    check_int("map_ee_rejects_wrong_sizes", "ram zero", 0,
              ee_memory_map_ee(&memory, regions, ee_ram, 0, ee_scratchpad, EE_SCRATCHPAD_BYTES));

    ++g_scenarios; /* map_ee_rejects_null_pointers */
    check_int("map_ee_rejects_null_pointers", "memory", 0,
              ee_memory_map_ee(NULL, regions, ee_ram, EE_RAM_BYTES, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_int("map_ee_rejects_null_pointers", "regions", 0,
              ee_memory_map_ee(&memory, NULL, ee_ram, EE_RAM_BYTES, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_int("map_ee_rejects_null_pointers", "ram", 0,
              ee_memory_map_ee(&memory, regions, NULL, EE_RAM_BYTES, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_int("map_ee_rejects_null_pointers", "scratchpad", 0,
              ee_memory_map_ee(&memory, regions, ee_ram, EE_RAM_BYTES, NULL, EE_SCRATCHPAD_BYTES));

    ++g_scenarios; /* map_ee_rejection_leaves_descriptors_untouched */
    regions[0] = (EEMemoryRegion){0x11111111u, 0x22222222u, ee_ram};
    regions[1] = (EEMemoryRegion){0x33333333u, 0x44444444u, ee_scratchpad};
    check_int("map_ee_rejection_leaves_descriptors_untouched", "result", 0,
              ee_memory_map_ee(&memory, regions, ee_ram, 1, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_u32("map_ee_rejection_leaves_descriptors_untouched", "region 0 address", 0x11111111u, regions[0].address);
    check_u32("map_ee_rejection_leaves_descriptors_untouched", "region 0 size", 0x22222222u, regions[0].size);
    check_u32("map_ee_rejection_leaves_descriptors_untouched", "region 1 address", 0x33333333u, regions[1].address);
    check_u32("map_ee_rejection_leaves_descriptors_untouched", "region 1 size", 0x44444444u, regions[1].size);
}

static void section_additional(void) {
    EEMemory memory;
    EEMemoryRegion regions[2];
    Block b;
    uint8_t out[8];
    const uint8_t payload[8] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80};
    uint32_t value = 0;

    ++g_scenarios; /* single_byte_region_at_address_zero */
    block_reset(&b, 0);
    regions[0] = (EEMemoryRegion){0, 1, b.top};
    check_int("single_byte_region_at_address_zero", "init", 1, ee_memory_init(&memory, regions, 1));
    check_int("single_byte_region_at_address_zero", "contains 0 size 1", 1, ee_memory_contains(&memory, 0, 1));
    check_int("single_byte_region_at_address_zero", "contains 0 size 2", 0, ee_memory_contains(&memory, 0, 2));
    check_int("single_byte_region_at_address_zero", "contains 1", 0, ee_memory_contains(&memory, 1, 1));
    check_int("single_byte_region_at_address_zero", "write byte", 1, ee_memory_write(&memory, 0, payload, 1));
    check_u32("single_byte_region_at_address_zero", "stored", 0x10, b.top[0]);
    check_int("single_byte_region_at_address_zero", "write two", 0, ee_memory_write(&memory, 0, payload, 2));
    check_u32("single_byte_region_at_address_zero", "still one byte", 0x10, b.top[0]);
    block_check_canaries(&b, "single_byte_region_at_address_zero");

    ++g_scenarios; /* zero_size_span_at_top_of_address_space */
    block_reset(&b, 0);
    regions[0] = (EEMemoryRegion){TOP_ADDRESS, 4, b.top};
    check_int("zero_size_span_at_top_of_address_space", "init", 1, ee_memory_init(&memory, regions, 1));
    check_int("zero_size_span_at_top_of_address_space", "last address", 1, ee_memory_contains(&memory, 0xffffffffu, 0));
    check_int("zero_size_span_at_top_of_address_space", "first address", 1, ee_memory_contains(&memory, TOP_ADDRESS, 0));
    check_int("zero_size_span_at_top_of_address_space", "read", 1, ee_memory_read(&memory, 0xffffffffu, out, 0));
    check_int("zero_size_span_at_top_of_address_space", "write", 1, ee_memory_write(&memory, 0xffffffffu, payload, 0));

    ++g_scenarios; /* in_place_read_into_region */
    standard_memory(&memory, regions, &b);
    memcpy(expected_low, b.low, 8);
    memcpy(expected_high, b.high, 8);
    memcpy(expected_top, b.top, 4);
    check_int("in_place_read_into_region", "write", 1, ee_memory_write(&memory, LOW_ADDRESS, payload, 8));
    memcpy(expected_low, payload, 8);
    /* Reading a region into a destination inside the same region is a
       same-address copy and must leave the bytes unchanged. */
    check_int("in_place_read_into_region", "read into itself", 1, ee_memory_read(&memory, LOW_ADDRESS, b.low, 8));
    check_bytes("in_place_read_into_region", "region", expected_low, b.low, 8);
    block_check_canaries(&b, "in_place_read_into_region");

    ++g_scenarios; /* u32_at_region_edges */
    check_int("u32_at_region_edges", "write first word", 1, ee_memory_write_u32(&memory, HIGH_ADDRESS, UINT32_C(0x00000001)));
    check_int("u32_at_region_edges", "write last word", 1, ee_memory_write_u32(&memory, HIGH_ADDRESS + 4, UINT32_C(0xa0000000)));
    check_int("u32_at_region_edges", "read first", 1, ee_memory_read_u32(&memory, HIGH_ADDRESS, &value));
    check_u32("u32_at_region_edges", "first value", UINT32_C(0x00000001), value);
    check_int("u32_at_region_edges", "read last", 1, ee_memory_read_u32(&memory, HIGH_ADDRESS + 4, &value));
    check_u32("u32_at_region_edges", "last value", UINT32_C(0xa0000000), value);
    check_bytes("u32_at_region_edges", "bytes", (const uint8_t[]){1, 0, 0, 0, 0, 0, 0, 0xa0}, b.high, 8);
    memset(expected_high, 0, 8);
    expected_high[0] = 1; expected_high[7] = 0xa0;
    expect_standard_state(&b, "u32_at_region_edges");

    ++g_scenarios; /* descriptor_mutated_after_init */
    /* EEMemory keeps the caller's descriptor array.  If the caller invalidates
       a descriptor afterwards, the lookup skips it instead of dereferencing
       a null data pointer. */
    regions[1].data = NULL;
    check_int("descriptor_mutated_after_init", "other region still mapped", 1, ee_memory_contains(&memory, LOW_ADDRESS, 8));
    check_int("descriptor_mutated_after_init", "invalid descriptor skipped", 0, ee_memory_contains(&memory, HIGH_ADDRESS, 1));
    check_int("descriptor_mutated_after_init", "read skipped", 0, ee_memory_read(&memory, HIGH_ADDRESS, out, 1));
    check_int("descriptor_mutated_after_init", "write skipped", 0, ee_memory_write(&memory, HIGH_ADDRESS, payload, 1));
    check_bytes("descriptor_mutated_after_init", "backing array untouched", expected_high, b.high, 8);
    regions[1].data = b.high;
    check_int("descriptor_mutated_after_init", "restored", 1, ee_memory_contains(&memory, HIGH_ADDRESS, 1));

    ++g_scenarios; /* map_ee_descriptors_are_caller_owned */
    check_int("map_ee_descriptors_are_caller_owned", "map", 1,
              ee_memory_map_ee(&memory, regions, ee_ram, EE_RAM_BYTES, ee_scratchpad, EE_SCRATCHPAD_BYTES));
    check_int("map_ee_descriptors_are_caller_owned", "scratchpad mapped", 1, ee_memory_contains(&memory, EE_SCRATCHPAD_BASE, 4));
    regions[1].size = 0;
    check_int("map_ee_descriptors_are_caller_owned", "after caller clears size", 0, ee_memory_contains(&memory, EE_SCRATCHPAD_BASE, 4));
    check_int("map_ee_descriptors_are_caller_owned", "RAM unaffected", 1, ee_memory_contains(&memory, 0, 4));
}

int main(void) {
    section_init();
    section_contains();
    section_transfers();
    section_map_ee();
    section_additional();

    printf("%s rdr_zai_ee_memory_contract: %u scenarios, %u checks, %u failures\n",
           g_failures ? "FAIL" : "PASS", g_scenarios, g_checks, g_failures);
    return g_failures ? 1 : 0;
}
