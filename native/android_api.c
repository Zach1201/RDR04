#define RDR_ANDROID_API_BUILD
#include "android_api.h"
#include "runtime.h"
#include "synthetic_services.h"

#include <float.h>
#include <stddef.h>
#if __STDC_HOSTED__
#include <stdlib.h>
#else
/* Freestanding cross-compilation check; the Android NDK supplies libc at link. */
void *calloc(size_t count, size_t size);
void free(void *pointer);
#endif

#define RDR_HANDLE_MAGIC 0x52445231u
#define RDR_MEMORY_BYTES GUEST_BYTES

struct RdrRuntime { uint32_t opaque; };

typedef struct RdrRuntimeNode {
    RdrRuntime public_handle;
    uint32_t magic;
    Runtime core;
    uint8_t *memory;
    struct RdrRuntimeNode *next;
} RdrRuntimeNode;

/* The registry lets the boundary reject unknown/stale handles without first
   dereferencing their caller-provided value. API calls are serialized. */
static RdrRuntimeNode *handles;

static int aligned_pointer(const void *pointer, size_t alignment) {
    return pointer && ((uintptr_t)pointer % alignment)==0;
}

static int finite_bits(uint32_t bits) {
    return (bits & 0x7f800000u) != 0x7f800000u;
}

static float bits_float(uint32_t bits) {
    union { uint32_t bits; float value; } word;
    word.bits=bits;
    return word.value;
}

static RdrRuntimeNode *find_handle(const RdrRuntime *handle) {
    for (RdrRuntimeNode *node=handles; node; node=node->next)
        if (&node->public_handle==handle && node->magic==RDR_HANDLE_MAGIC)
            return node;
    return NULL;
}

int32_t rdr_runtime_create(uint32_t body_count, RdrRuntime **out_runtime,
                           uint32_t out_runtime_capacity) {
    RdrRuntimeNode *node;
    if (!aligned_pointer(out_runtime,_Alignof(RdrRuntime *)) ||
        out_runtime_capacity<sizeof(*out_runtime)) return -1;
    *out_runtime=NULL;
    if (!body_count || body_count>MAX_BODIES) return -1;
    node=calloc(1,sizeof(*node));
    if (!node) return -1;
    node->memory=calloc(1,RDR_MEMORY_BYTES);
    if (!node->memory || !seed_synthetic_services(node->memory) ||
        !runtime_init(&node->core,node->memory,RDR_MEMORY_BYTES,body_count)) {
        free(node->memory);
        free(node);
        return -1;
    }
    node->magic=RDR_HANDLE_MAGIC;
    node->next=handles;
    handles=node;
    *out_runtime=&node->public_handle;
    return 1;
}

int32_t rdr_runtime_step(RdrRuntime *runtime, uint32_t delta_seconds_bits,
                         const uint8_t *controller_packet, uint32_t packet_size,
                         uint32_t packet_capacity, const uint32_t *impulse_bits,
                         uint32_t impulse_count, uint32_t impulse_capacity,
                         RdrFrameStats *out_stats, uint32_t out_stats_capacity) {
    RdrRuntimeNode *node=find_handle(runtime);
    float impulse[RDR_VECTOR_COMPONENTS];
    RdrFrameStats stats;
    if (!node || !finite_bits(delta_seconds_bits) ||
        packet_size>packet_capacity || packet_capacity>RDR_CONTROLLER_MAX_BYTES ||
        (packet_size && !pad_copy_size(controller_packet,packet_size)) ||
        (!packet_size && !controller_packet && packet_capacity) ||
        impulse_count!=RDR_VECTOR_COMPONENTS || impulse_capacity<impulse_count ||
        !impulse_bits || !aligned_pointer(impulse_bits,_Alignof(uint32_t)) ||
        !aligned_pointer(out_stats,_Alignof(RdrFrameStats)) ||
        out_stats_capacity<sizeof(*out_stats)) return -1;
    for (unsigned i=0;i<RDR_VECTOR_COMPONENTS;i++) {
        if (!finite_bits(impulse_bits[i])) return -1;
        impulse[i]=bits_float(impulse_bits[i]);
    }
    if (runtime_tick(&node->core,bits_float(delta_seconds_bits),
                     controller_packet,packet_size,impulse)!=1) return -1;
    stats.struct_size=(uint32_t)sizeof(stats);
    stats.frame_count=node->core.clock.iterations;
    stats.controller_current=node->core.controller_current;
    stats.controller_previous=node->core.controller_previous;
    stats.body_calls=node->core.body_calls;
    stats.record_calls=node->core.record_calls;
    stats.record_moves=node->core.moves;
    stats.scene_queries=node->core.queries;
    *out_stats=stats;
    return 1;
}

int32_t rdr_runtime_scene_query(RdrRuntime *runtime,
                                const uint32_t start_bits[3], uint32_t start_count,
                                const uint32_t end_bits[3], uint32_t end_count,
                                uint32_t traversal_budget, uint32_t hit_bits[3],
                                uint32_t hit_capacity) {
    RdrRuntimeNode *node=find_handle(runtime);
    float start[3], end[3], hit[3];
    uint32_t result_bits[3];
    int result;
    if (!node || !start_bits || !end_bits || !hit_bits ||
        !aligned_pointer(start_bits,_Alignof(uint32_t)) ||
        !aligned_pointer(end_bits,_Alignof(uint32_t)) ||
        !aligned_pointer(hit_bits,_Alignof(uint32_t)) ||
        start_count!=RDR_VECTOR_COMPONENTS || end_count!=RDR_VECTOR_COMPONENTS ||
        hit_capacity<RDR_VECTOR_COMPONENTS ||
        !traversal_budget || traversal_budget>RDR_QUERY_MAX_BUDGET)
        return -1;
    for (unsigned i=0;i<RDR_VECTOR_COMPONENTS;i++) {
        if (!finite_bits(start_bits[i]) || !finite_bits(end_bits[i])) return -1;
        start[i]=bits_float(start_bits[i]);
        end[i]=bits_float(end_bits[i]);
    }
    result=runtime_scene_query(&node->core,start,end,traversal_budget,hit);
    if (result==0) return 0;
    if (result!=1) return -1;
    for (unsigned i=0;i<RDR_VECTOR_COMPONENTS;i++) {
        union { float value; uint32_t bits; } word;
        if (!(hit[i]>=-FLT_MAX && hit[i]<=FLT_MAX)) return -1;
        word.value=hit[i];
        result_bits[i]=word.bits;
    }
    for (unsigned i=0;i<RDR_VECTOR_COMPONENTS;i++) hit_bits[i]=result_bits[i];
    return 1;
}

int32_t rdr_runtime_shutdown(RdrRuntime **runtime,
                             uint32_t runtime_slot_capacity) {
    RdrRuntimeNode **link=&handles;
    if (!aligned_pointer(runtime,_Alignof(RdrRuntime *)) ||
        runtime_slot_capacity<sizeof(*runtime)) return -1;
    if (!*runtime) return 1;
    while (*link && &(*link)->public_handle!=*runtime) link=&(*link)->next;
    if (!*link || (*link)->magic!=RDR_HANDLE_MAGIC) return -1;
    RdrRuntimeNode *node=*link;
    *link=node->next;
    node->magic=0;
    free(node->memory);
    node->memory=NULL;
    free(node);
    *runtime=NULL;
    return 1;
}
