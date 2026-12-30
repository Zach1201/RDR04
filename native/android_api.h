#ifndef RDR_ANDROID_API_H
#define RDR_ANDROID_API_H

#include <stdint.h>

#if defined(_WIN32) && defined(RDR_ANDROID_API_BUILD)
#  define RDR_API __declspec(dllexport)
#elif defined(_WIN32) && defined(RDR_ANDROID_API_USE_DLL)
#  define RDR_API __declspec(dllimport)
#elif defined(__GNUC__) || defined(__clang__)
#  define RDR_API __attribute__((visibility("default")))
#else
#  define RDR_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RdrRuntime RdrRuntime;

enum {
    RDR_API_VERSION = 1,
    RDR_CONTROLLER_MAX_BYTES = 20,
    RDR_VECTOR_COMPONENTS = 3,
    RDR_QUERY_MAX_BUDGET = 1000000
};

typedef struct {
    uint32_t struct_size;
    uint32_t frame_count;
    uint32_t controller_current;
    uint32_t controller_previous;
    uint32_t body_calls;
    uint32_t record_calls;
    uint32_t record_moves;
    uint32_t scene_queries;
} RdrFrameStats;

/* All functions return 1 on success and -1 on malformed input/runtime error,
   except scene_query, which preserves the native -1/error, 0/miss, 1/hit
   convention. Buffers must refer to readable/writable storage of the stated
   capacity; C cannot probe arbitrary caller addresses safely. All API calls
   are serialized by the caller. No function executes guest addresses. */
RDR_API int32_t rdr_runtime_create(uint32_t body_count,
                                   RdrRuntime **out_runtime,
                                   uint32_t out_runtime_capacity);
RDR_API int32_t rdr_runtime_step(RdrRuntime *runtime,
                                 uint32_t delta_seconds_bits,
                                 const uint8_t *controller_packet,
                                 uint32_t packet_size,
                                 uint32_t packet_capacity,
                                 const uint32_t *impulse_bits,
                                 uint32_t impulse_count,
                                 uint32_t impulse_capacity,
                                 RdrFrameStats *out_stats,
                                 uint32_t out_stats_capacity);
RDR_API int32_t rdr_runtime_scene_query(RdrRuntime *runtime,
                                        const uint32_t start_bits[3],
                                        uint32_t start_count,
                                        const uint32_t end_bits[3],
                                        uint32_t end_count,
                                        uint32_t traversal_budget,
                                        uint32_t hit_bits[3],
                                        uint32_t hit_capacity);
/* Idempotent when *runtime is NULL. On success the slot is set to NULL. */
RDR_API int32_t rdr_runtime_shutdown(RdrRuntime **runtime,
                                     uint32_t runtime_slot_capacity);

#ifdef __cplusplus
}
#endif
#endif
