#include "android_api.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__); \
        return 1; \
    } \
} while (0)

#define CHECK_STATS_UNCHANGED(message) \
    CHECK(memcmp(&guard.stats, stats_before, sizeof(guard.stats)) == 0, message)

typedef struct {
    RdrFrameStats stats;
    uint8_t canary[8];
} StatsGuard;

static int stats_equal(const RdrFrameStats *left, const RdrFrameStats *right) {
    return left->struct_size == right->struct_size &&
           left->frame_count == right->frame_count &&
           left->controller_current == right->controller_current &&
           left->controller_previous == right->controller_previous &&
           left->body_calls == right->body_calls &&
           left->record_calls == right->record_calls &&
           left->record_moves == right->record_moves &&
           left->scene_queries == right->scene_queries;
}

static void initialize_guard(StatsGuard *guard, unsigned char value) {
    memset(guard, value, sizeof(*guard));
}

int main(void) {
    RdrRuntime *runtime = NULL;
    RdrRuntime *control = NULL;
    RdrRuntime *other = NULL;
    RdrRuntime *recovery = NULL;
    RdrRuntime *maximum = NULL;
    RdrRuntime *query_runtime = NULL;
    RdrRuntime *query_control = NULL;
    StatsGuard guard;
    StatsGuard control_guard;
    unsigned char stats_before[sizeof(RdrFrameStats)];
    const uint32_t ordinary_impulse[4] = {0, 0, 0, 0};
    const uint32_t bit_pattern_impulse[3] = {
        0x80000000u, /* negative zero */
        0x00000001u, /* smallest positive subnormal */
        0x3f800000u  /* one */
    };
    const uint32_t nonfinite_impulse[3] = {0, 0x7f800000u, 0};
    uint8_t packet4[4] = {0, 0x41, 0xfe, 0xbf};
    uint8_t packet4_changed[4] = {0, 0x41, 0xfd, 0xbf};
    uint8_t packet20[20] = {0};
    uint8_t packet21[21] = {0};
    uint32_t start[4] = {0x3f800000u, 0, 0x40400000u, 0};
    uint32_t end[4] = {0x40400000u, 0, 0x40400000u, 0};
    uint32_t far_start[3] = {0x42c80000u, 0x42c80000u, 0x42c80000u};
    uint32_t far_end[3] = {0x42ca0000u, 0x42c80000u, 0x42c80000u};
    uint32_t hit[4];
    uint32_t control_hit[4];
    uint32_t bad_vector[3] = {0x7f800000u, 0, 0};
    struct {
        RdrRuntime *value;
        uint8_t canary[8];
    } handle_guard;
    struct {
        RdrRuntime *value;
        uint8_t canary[8];
    } shutdown_guard;
    union {
        uint32_t alignment;
        uint8_t bytes[sizeof(uint32_t) * 4 + 1];
    } misaligned_words;
    union {
        RdrFrameStats alignment;
        uint8_t bytes[sizeof(RdrFrameStats) + 1];
    } misaligned_stats;
    const uint32_t *misaligned_vector =
        (const uint32_t *)(void *)(misaligned_words.bytes + 1);
    uint32_t *misaligned_vector_output =
        (uint32_t *)(void *)(misaligned_words.bytes + 1);
    RdrFrameStats *misaligned_stats_output =
        (RdrFrameStats *)(void *)(misaligned_stats.bytes + 1);

    packet20[1] = 0x79;
    packet20[2] = 0xfe;
    packet20[3] = 0xbf;

    /* Create rejects malformed slots and body-count bounds using real storage. */
    CHECK(rdr_runtime_create(1, NULL, sizeof(runtime)) == -1,
          "null create output rejected");
    CHECK(rdr_runtime_create(0, &runtime, sizeof(runtime)) == -1,
          "zero body count rejected");
    CHECK(rdr_runtime_create(65, &runtime, sizeof(runtime)) == -1,
          "body count above maximum rejected");
    CHECK(rdr_runtime_create(1, &runtime, sizeof(runtime) - 1) == -1,
          "undersized create output rejected");

    memset(&handle_guard, 0xa5, sizeof(handle_guard));
    handle_guard.value = NULL;
    CHECK(rdr_runtime_create(1, &handle_guard.value, sizeof(handle_guard)) == 1 &&
          handle_guard.value != NULL,
          "minimum body count creates with an oversized backed output slot");
    CHECK(handle_guard.canary[0] == 0xa5 &&
          handle_guard.canary[sizeof(handle_guard.canary) - 1] == 0xa5,
          "create preserves bytes beyond the handle slot");
    runtime = handle_guard.value;
    CHECK(rdr_runtime_shutdown(&runtime, sizeof(runtime)) == 1 && !runtime,
          "minimum-body boundary runtime shuts down cleanly");
    CHECK(rdr_runtime_create(4, &runtime, sizeof(runtime)) == 1 && runtime,
          "primary test runtime created");
    CHECK(rdr_runtime_create(4, &control, sizeof(control)) == 1 && control,
          "clean deterministic control created");
    CHECK(rdr_runtime_create(64, &maximum, sizeof(maximum)) == 1 && maximum,
          "maximum body count creates");
    CHECK(rdr_runtime_create(4, &other, sizeof(other)) == 1 && other,
          "interleaved runtime created");
    CHECK(rdr_runtime_create(4, &query_runtime, sizeof(query_runtime)) == 1 &&
          query_runtime, "pristine query runtime created");
    CHECK(rdr_runtime_create(4, &query_control, sizeof(query_control)) == 1 &&
          query_control, "pristine query control created");

    /* All pre-frame validation failures leave stats output and runtime usable. */
    initialize_guard(&guard, 0xa5);
    memcpy(stats_before, &guard.stats, sizeof(guard.stats));
    CHECK(rdr_runtime_step(NULL, 0x3c888889u, packet4, 4, 4,
           ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
           "null runtime rejected");
    CHECK_STATS_UNCHANGED("null runtime leaves stats output unchanged");
    CHECK(rdr_runtime_step((RdrRuntime *)(void *)&guard, 0x3c888889u,
          packet4, 4, 4, ordinary_impulse, 3, 3, &guard.stats,
          sizeof(guard)) == -1,
          "foreign non-live handle rejected");
    CHECK_STATS_UNCHANGED("foreign handle leaves stats output unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          misaligned_vector, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "misaligned impulse input rejected");
    CHECK_STATS_UNCHANGED("misaligned impulse leaves stats output unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, misaligned_stats_output,
          sizeof(RdrFrameStats)) == -1,
          "misaligned stats output rejected");
    CHECK_STATS_UNCHANGED("misaligned stats leaves prior output unchanged");

    CHECK(rdr_runtime_step(runtime, 0x7fc00000u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "NaN delta rejected");
    CHECK_STATS_UNCHANGED("NaN delta leaves stats output unchanged");
    CHECK(rdr_runtime_step(runtime, 0xff800000u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "negative infinity delta rejected");
    CHECK_STATS_UNCHANGED("infinite delta leaves stats output unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 5, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "packet size beyond declared capacity rejected");
    CHECK_STATS_UNCHANGED("bad packet capacity leaves stats output unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet21, 0, 21,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "controller capacity above maximum rejected");
    CHECK_STATS_UNCHANGED("oversized packet capacity leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, NULL, 0, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "null empty-packet pointer with nonzero capacity rejected");
    CHECK_STATS_UNCHANGED("null packet rejection leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, NULL, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "null nonempty-packet pointer rejected");
    CHECK_STATS_UNCHANGED("null nonempty packet leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 2, 3, &guard.stats, sizeof(guard)) == -1,
          "short impulse count rejected");
    CHECK_STATS_UNCHANGED("short impulse count leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 4, 4, &guard.stats, sizeof(guard)) == -1,
          "impulse count above three rejected even with matching capacity");
    CHECK_STATS_UNCHANGED("oversized impulse count leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 2, &guard.stats, sizeof(guard)) == -1,
          "undersized impulse capacity rejected");
    CHECK_STATS_UNCHANGED("undersized impulse capacity leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          NULL, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "null impulse pointer rejected");
    CHECK_STATS_UNCHANGED("null impulse pointer leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          nonfinite_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "infinite impulse rejected");
    CHECK_STATS_UNCHANGED("non-finite impulse leaves stats unchanged");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, NULL, sizeof(RdrFrameStats)) == -1,
          "null stats output rejected");
    CHECK(memcmp(&guard.stats, stats_before, sizeof(guard.stats)) == 0,
          "null stats call cannot change prior stats output");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(RdrFrameStats) - 1) == -1,
          "undersized stats output rejected");
    CHECK_STATS_UNCHANGED("undersized stats output remains unchanged");
    CHECK(guard.canary[0] == 0xa5 &&
          guard.canary[sizeof(guard.canary) - 1] == 0xa5,
          "rejected steps preserve stats trailing canaries");

    /* Finite IEEE-754 encodings, empty packets, and the largest packet are valid. */
    initialize_guard(&guard, 0xa5);
    initialize_guard(&control_guard, 0xa5);
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, NULL, 0, 0,
          bit_pattern_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1,
          "empty packet and finite signed-zero/subnormal impulse bits accepted");
    CHECK(rdr_runtime_step(control, 0x3c888889u, NULL, 0, 0,
          bit_pattern_impulse, 3, 3, &control_guard.stats, sizeof(control_guard)) == 1,
          "control accepts matching first frame");
    CHECK(stats_equal(&guard.stats, &control_guard.stats) &&
          guard.stats.frame_count == 1 && guard.stats.controller_current == 0 &&
          guard.stats.controller_previous == 0,
          "rejected calls did not advance state and matching control is deterministic");
    CHECK(guard.canary[0] == 0xa5 && guard.canary[7] == 0xa5,
          "successful step preserves stats trailing canary");

    CHECK(rdr_runtime_step(runtime, 0x00000001u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1,
          "smallest positive finite delta encoding is accepted and clamped");
    CHECK(rdr_runtime_step(control, 0x00000001u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &control_guard.stats, sizeof(control_guard)) == 1 &&
          stats_equal(&guard.stats, &control_guard.stats),
          "small finite delta produces matching deterministic state");
    CHECK(rdr_runtime_step(runtime, 0x7f7fffffu, packet20, 20, 20,
          bit_pattern_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1,
          "maximum finite delta and 20-byte packet accepted");
    CHECK(rdr_runtime_step(control, 0x7f7fffffu, packet20, 20, 20,
          bit_pattern_impulse, 3, 3, &control_guard.stats, sizeof(control_guard)) == 1 &&
          stats_equal(&guard.stats, &control_guard.stats),
          "maximum finite delta and maximum packet match clean control");
    CHECK(guard.stats.frame_count == 3 && guard.stats.controller_current == 0x0140 &&
          guard.stats.struct_size == sizeof(RdrFrameStats),
          "valid boundary frames publish complete expected stats");

    /* Query output commits only on a hit, including oversized output capacity. */
    hit[0] = hit[1] = hit[2] = hit[3] = 0xdeadbeefu;
    control_hit[0] = control_hit[1] = control_hit[2] = control_hit[3] = 0xdeadbeefu;
    CHECK(rdr_runtime_scene_query(NULL, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "null query runtime rejected");
    CHECK(rdr_runtime_scene_query((RdrRuntime *)(void *)&guard, start, 3,
          end, 3, RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "foreign non-live query handle rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 4, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "oversized query start count rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 4,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "oversized query end count rejected");
    CHECK(memcmp(hit, control_hit, sizeof(hit)) == 0,
          "invalid handles and vector counts leave hit output unchanged");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 4) == 1,
          "maximum traversal budget accepts a bounded hit query");
    CHECK(rdr_runtime_scene_query(query_control, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, control_hit, 4) == 1,
          "control bounded hit query succeeds");
    CHECK(hit[0] == 0x40000000u && hit[1] == 0 && hit[2] == 0x40400000u &&
          hit[3] == 0xdeadbeefu && memcmp(hit, control_hit, sizeof(hit)) == 0,
          "hit bits are deterministic and output canary is preserved");

    hit[0] = hit[1] = hit[2] = 0xdeadbeefu;
    control_hit[0] = control_hit[1] = control_hit[2] = 0xdeadbeefu;
    CHECK(rdr_runtime_scene_query(query_runtime, far_start, 3, far_end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == 0,
          "bounded query reports a miss");
    CHECK(rdr_runtime_scene_query(query_control, far_start, 3, far_end, 3,
          RDR_QUERY_MAX_BUDGET, control_hit, 3) == 0 &&
          hit[0] == 0xdeadbeefu && hit[1] == 0xdeadbeefu &&
          hit[2] == 0xdeadbeefu && memcmp(hit, control_hit, 3 * sizeof(hit[0])) == 0,
          "miss leaves output unchanged in both deterministic instances");

    hit[0] = hit[1] = hit[2] = 0xdeadbeefu;
    control_hit[0] = control_hit[1] = control_hit[2] = 0xdeadbeefu;
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3, 1, hit, 3) == -1,
          "exhausted traversal budget reports error");
    CHECK(rdr_runtime_scene_query(query_control, start, 3, end, 3, 1,
          control_hit, 3) == -1 && hit[0] == 0xdeadbeefu &&
          hit[1] == 0xdeadbeefu && hit[2] == 0xdeadbeefu &&
          memcmp(hit, control_hit, 3 * sizeof(hit[0])) == 0,
          "query error discards scratch and leaves output unchanged");

    CHECK(rdr_runtime_scene_query(query_runtime, NULL, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "null query vector rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 2, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "short query vector count rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 2) == -1,
          "undersized hit capacity rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, NULL, 3) == -1,
          "null hit output rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, NULL, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "null end vector rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 2,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "short end vector count rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3, 0, hit, 3) == -1,
          "zero traversal budget rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET + 1u, hit, 3) == -1,
          "traversal budget above maximum rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, bad_vector, 3, end, 3,
           RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
           "infinite query coordinate rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, misaligned_vector, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "misaligned query start rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, misaligned_vector, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == -1,
          "misaligned query end rejected");
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, misaligned_vector_output, 3) == -1,
          "misaligned query output rejected");
    CHECK(hit[0] == 0xdeadbeefu && hit[1] == 0xdeadbeefu &&
          hit[2] == 0xdeadbeefu,
          "rejected query calls leave caller hit output unchanged");

    /* Query errors are recoverable; repeat the same hit on runtime and control. */
    hit[0] = hit[1] = hit[2] = 0xdeadbeefu;
    control_hit[0] = control_hit[1] = control_hit[2] = 0xdeadbeefu;
    CHECK(rdr_runtime_scene_query(query_runtime, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, hit, 3) == 1 &&
          rdr_runtime_scene_query(query_control, start, 3, end, 3,
          RDR_QUERY_MAX_BUDGET, control_hit, 3) == 1 &&
          memcmp(hit, control_hit, 3 * sizeof(hit[0])) == 0,
          "bounded hit succeeds after misses and query errors");

    initialize_guard(&guard, 0xa5);
    initialize_guard(&control_guard, 0xa5);
    CHECK(rdr_runtime_step(query_runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1 &&
          rdr_runtime_step(query_control, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &control_guard.stats, sizeof(control_guard)) == 1 &&
          stats_equal(&guard.stats, &control_guard.stats),
          "query runtime recovers and steps deterministically after misses/errors");

    /* Interleave two independent handles, then compare the original stream. */
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4_changed, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1,
          "first handle advances between other-handle frames");
    CHECK(rdr_runtime_step(control, 0x3c888889u, packet4_changed, 4, 4,
          ordinary_impulse, 3, 3, &control_guard.stats, sizeof(control_guard)) == 1 &&
          stats_equal(&guard.stats, &control_guard.stats),
          "first handle matches its clean control for the valid input stream");
    CHECK(rdr_runtime_step(other, 0x3c888889u, packet4_changed, 4, 4,
          ordinary_impulse, 3, 3, &control_guard.stats, sizeof(control_guard)) == 1 &&
          control_guard.stats.frame_count == 1 &&
          control_guard.stats.controller_previous == 0,
          "interleaved handle starts with independent controller history");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1,
          "first handle advances after second handle");
    CHECK(rdr_runtime_step(control, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &control_guard.stats, sizeof(control_guard)) == 1 &&
          stats_equal(&guard.stats, &control_guard.stats) && guard.stats.frame_count == 5,
          "interleaving does not alter deterministic first-handle stream");

    /* A malformed packet is rejected before stepping; caller can recover. */
    const uint8_t short_pressure_packet[4] = {0, 0x79, 0xfe, 0xbf};
    CHECK(rdr_runtime_create(1, &recovery, sizeof(recovery)) == 1 && recovery,
          "caller-error recovery handle created");
    initialize_guard(&guard, 0x5a);
    memcpy(stats_before, &guard.stats, sizeof(guard.stats));
    CHECK(rdr_runtime_step(recovery, 0x3c888889u, short_pressure_packet, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == -1,
          "short pressure packet is rejected before stepping");
    CHECK_STATS_UNCHANGED("rejected packet does not publish partial stats");
    CHECK(rdr_runtime_step(recovery, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1 &&
          guard.stats.frame_count == 1,
          "runtime recovers from rejected packet without consuming a frame");
    CHECK(rdr_runtime_step(runtime, 0x3c888889u, packet4, 4, 4,
          ordinary_impulse, 3, 3, &guard.stats, sizeof(guard)) == 1,
          "unrelated valid handle remains usable after rejection");

    /* Idempotent null shutdown, capacity rejection, and repeated clean cycles. */
    CHECK(rdr_runtime_shutdown(NULL, sizeof(runtime)) == -1,
          "null shutdown slot pointer rejected");
    CHECK(rdr_runtime_shutdown(&recovery, sizeof(recovery) - 1) == -1 && recovery,
          "undersized shutdown slot rejected without clearing handle");
    CHECK(rdr_runtime_shutdown(&recovery, sizeof(recovery)) == 1 && !recovery,
          "recovered runtime shuts down cleanly");
    CHECK(rdr_runtime_shutdown(&recovery, sizeof(recovery)) == 1,
          "null runtime slot shutdown is idempotent");
    memset(&shutdown_guard, 0xa5, sizeof(shutdown_guard));
    shutdown_guard.value = other;
    CHECK(rdr_runtime_shutdown(&shutdown_guard.value, sizeof(shutdown_guard)) == 1 &&
          shutdown_guard.value == NULL,
          "oversized backed shutdown slot clears its handle");
    CHECK(shutdown_guard.canary[0] == 0xa5 && shutdown_guard.canary[7] == 0xa5,
          "shutdown preserves bytes beyond handle slot");
    other = NULL;
    CHECK(rdr_runtime_shutdown(&maximum, sizeof(maximum)) == 1 && !maximum,
          "maximum-body runtime shuts down");
    CHECK(rdr_runtime_shutdown(&query_control, sizeof(query_control)) == 1 &&
          !query_control, "query control shuts down");
    CHECK(rdr_runtime_shutdown(&query_runtime, sizeof(query_runtime)) == 1 &&
          !query_runtime, "query runtime shuts down");
    CHECK(rdr_runtime_shutdown(&control, sizeof(control)) == 1 && !control,
          "clean control shuts down");
    CHECK(rdr_runtime_shutdown(&runtime, sizeof(runtime)) == 1 && !runtime,
          "primary runtime shuts down");

    for (unsigned cycle = 0; cycle < 8; ++cycle) {
        RdrRuntime *repeated = NULL;
        RdrRuntime *fresh_control = NULL;
        StatsGuard repeated_stats;
        StatsGuard fresh_stats;
        initialize_guard(&repeated_stats, 0xa5);
        initialize_guard(&fresh_stats, 0xa5);
        CHECK(rdr_runtime_create(1, &repeated, sizeof(repeated)) == 1 && repeated,
              "repeated lifecycle runtime creates");
        CHECK(rdr_runtime_create(1, &fresh_control, sizeof(fresh_control)) == 1 &&
              fresh_control, "repeated lifecycle control creates");
        CHECK(rdr_runtime_step(repeated, 0x3c888889u, packet20, 20, 20,
              bit_pattern_impulse, 3, 3, &repeated_stats.stats,
              sizeof(repeated_stats)) == 1,
              "repeated lifecycle runtime steps");
        CHECK(rdr_runtime_step(fresh_control, 0x3c888889u, packet20, 20, 20,
              bit_pattern_impulse, 3, 3, &fresh_stats.stats, sizeof(fresh_stats)) == 1 &&
              stats_equal(&repeated_stats.stats, &fresh_stats.stats),
              "recreated runtime matches a clean control deterministically");
        CHECK(rdr_runtime_shutdown(&repeated, sizeof(repeated)) == 1 && !repeated,
              "repeated lifecycle runtime shuts down");
        CHECK(rdr_runtime_shutdown(&fresh_control, sizeof(fresh_control)) == 1 &&
              !fresh_control, "repeated lifecycle control shuts down");
    }

    puts("PASS public C ABI contract: caller errors/recovery, boundary sizes and float bits, canaries, query output semantics, interleaved handles, deterministic lifecycle");
    return 0;
}
