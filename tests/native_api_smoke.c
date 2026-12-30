#include "android_api.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition, message) do { \
    if (!(condition)) { \
        fprintf(stderr,"FAIL: %s (line %d)\n",message,__LINE__); \
        return 1; \
    } \
} while (0)

static uint32_t float_bits(float value) {
    union { float value; uint32_t bits; } word;
    word.value=value;
    return word.bits;
}

int main(void) {
    RdrRuntime *runtime=NULL;
    RdrRuntime *runtime2=NULL;
    RdrFrameStats stats;
    RdrFrameStats stats2;
    const uint32_t impulse[3]={0,0,0};
    const uint8_t first_packet[4]={0,0x41,0xfe,0xbf};
    const uint8_t second_packet[4]={0,0x41,0xfd,0xbf};
    uint32_t start[3]={0x3f800000u,0,0x40400000u}; /* (1, 0, 3) */
    uint32_t end[3]={0x40400000u,0,0x40400000u};   /* (3, 0, 3) */
    uint32_t far_start[3]={float_bits(100),float_bits(100),float_bits(100)};
    uint32_t far_end[3]={float_bits(101),float_bits(100),float_bits(100)};
    uint32_t hit[3]={0xdeadbeefu,0xdeadbeefu,0xdeadbeefu};
    union { RdrRuntime *alignment; uint8_t bytes[sizeof(RdrRuntime *)+1]; }
        misaligned_handle_storage;
    union { RdrFrameStats alignment; uint8_t bytes[sizeof(RdrFrameStats)+1]; }
        misaligned_stats_storage;
    union { uint32_t alignment; uint8_t bytes[sizeof(hit)+1]; }
        misaligned_hit_storage;

    memset(misaligned_handle_storage.bytes,0xa5,sizeof(misaligned_handle_storage.bytes));
    CHECK(rdr_runtime_create(4,
          (RdrRuntime **)(void *)(misaligned_handle_storage.bytes+1),sizeof(runtime))==-1,
          "misaligned handle output rejected");
    CHECK(misaligned_handle_storage.bytes[0]==0xa5 &&
          misaligned_handle_storage.bytes[1]==0xa5,
          "misaligned handle output remains untouched");
    CHECK(rdr_runtime_create(0,&runtime,sizeof(runtime))==-1,
          "zero-sized synthetic runtime rejected");
    CHECK(rdr_runtime_create(4,&runtime,0)==-1,
          "undersized handle output rejected");
    CHECK(rdr_runtime_create(4,&runtime,sizeof(runtime))==1 && runtime,
          "synthetic runtime initialized without an ISO");

    memset(misaligned_stats_storage.bytes,0xa5,sizeof(misaligned_stats_storage.bytes));
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,4,
          impulse,3,3,(RdrFrameStats *)(void *)(misaligned_stats_storage.bytes+1),
          sizeof(stats))==-1,
          "misaligned stats output rejected");
    CHECK(misaligned_stats_storage.bytes[1]==0xa5 &&
          misaligned_stats_storage.bytes[sizeof(stats)]==0xa5,
          "misaligned stats output remains untouched");

    CHECK(rdr_runtime_step(runtime,0x7fc00000u,first_packet,4,4,
                           impulse,3,3,&stats,sizeof(stats))==-1,
          "NaN delta rejected before stepping");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,3,
                           impulse,3,3,&stats,sizeof(stats))==-1,
          "packet size/capacity mismatch rejected");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,4,
                           impulse,3,2,&stats,sizeof(stats))==-1,
          "undersized impulse capacity rejected");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,21,
                           impulse,3,3,&stats,sizeof(stats))==-1,
          "oversized controller capacity rejected");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,4,
                           impulse,3,3,&stats,sizeof(stats)-1)==-1,
          "undersized stats output rejected");
    const uint32_t bad_impulse[3]={0,0x7f800000u,0};
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,4,
                           bad_impulse,3,3,&stats,sizeof(stats))==-1,
          "infinite impulse rejected");
    const uint8_t short_pressure_packet[4]={0,0x79,0xfe,0xbf};
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),
                           short_pressure_packet,4,4,impulse,3,3,
                           &stats,sizeof(stats))==-1,
          "short pressure packet rejected without stepping");
    CHECK(rdr_runtime_scene_query(runtime,start,2,end,3,4096,hit,3)==-1 &&
          rdr_runtime_scene_query(runtime,start,3,end,3,4096,hit,2)==-1,
          "undersized query vector/output capacities rejected");
    memset(misaligned_hit_storage.bytes,0xa5,sizeof(misaligned_hit_storage.bytes));
    CHECK(rdr_runtime_scene_query(runtime,start,3,end,3,4096,
          (uint32_t *)(void *)(misaligned_hit_storage.bytes+1),3)==-1,
          "misaligned query output rejected");
    CHECK(misaligned_hit_storage.bytes[1]==0xa5 &&
          misaligned_hit_storage.bytes[sizeof(hit)]==0xa5,
          "misaligned query output remains untouched");

    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,4,
                           impulse,3,3,&stats,sizeof(stats))==1,
          "first frame stepped");
    CHECK(stats.frame_count==1 && stats.controller_current==0x0140 &&
          stats.controller_previous==0,
          "first controller state published deterministically");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),second_packet,4,4,
                           impulse,3,3,&stats,sizeof(stats))==1,
          "second frame stepped");
    CHECK(stats.frame_count==2 && stats.controller_current==0x0240 &&
          stats.controller_previous==0x0140,
          "controller changes and previous mask observed");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),NULL,0,0,
                           impulse,3,3,&stats,sizeof(stats))==1,
          "empty controller read handled");
    CHECK(stats.frame_count==3 && stats.controller_current==0 &&
          stats.controller_previous==0,
          "controller failure clears the sampled masks");

    CHECK(rdr_runtime_scene_query(runtime,start,3,end,3,4096,hit,3)==1,
          "synthetic scene query hit");
    CHECK(hit[0]==float_bits(2) && hit[1]==0 && hit[2]==float_bits(3),
          "hit point output is deterministic");
    CHECK(rdr_runtime_scene_query(runtime,far_start,3,far_end,3,4096,hit,3)==0,
          "synthetic scene query miss");
    CHECK(rdr_runtime_scene_query(runtime,start,3,end,3,1,hit,3)==-1,
          "exhausted traversal budget reports error");
    uint32_t bad_start[3]={0x7f800000u,0,0};
    hit[0]=hit[1]=hit[2]=0xdeadbeefu;
    CHECK(rdr_runtime_scene_query(runtime,bad_start,3,end,3,4096,hit,3)==-1,
          "infinite query coordinate rejected");
    CHECK(hit[0]==0xdeadbeefu && hit[1]==0xdeadbeefu && hit[2]==0xdeadbeefu,
          "malformed query leaves output untouched");

    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,4,
                           impulse,3,3,&stats,sizeof(stats))==1 &&
          stats.frame_count==4 && stats.scene_queries==11,
          "runtime remains callable after query hit/miss/error");

    CHECK(rdr_runtime_create(4,&runtime2,sizeof(runtime2))==1 && runtime2,
          "second independent runtime initialized");
    CHECK(rdr_runtime_step(runtime2,float_bits(1.0f/60.0f),second_packet,4,4,
                           impulse,3,3,&stats2,sizeof(stats2))==1 &&
          stats2.frame_count==1 && stats2.controller_current==0x0240 &&
          stats2.controller_previous==0,
          "second runtime starts with independent frame and controller state");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),second_packet,4,4,
                           impulse,3,3,&stats,sizeof(stats))==1 &&
          stats.frame_count==5 && stats.controller_current==0x0240 &&
          stats.controller_previous==0x0140,
          "first runtime advances independently between second-runtime frames");
    CHECK(rdr_runtime_step(runtime2,float_bits(1.0f/60.0f),first_packet,4,4,
                           impulse,3,3,&stats2,sizeof(stats2))==1 &&
          stats2.frame_count==2 && stats2.controller_current==0x0140 &&
          stats2.controller_previous==0x0240,
          "second runtime preserves its own interleaved controller history");
    CHECK(rdr_runtime_shutdown(&runtime2,sizeof(runtime2))==1 && !runtime2,
          "second runtime shuts down independently");
    CHECK(rdr_runtime_step(runtime,float_bits(1.0f/60.0f),first_packet,4,4,
                           impulse,3,3,&stats,sizeof(stats))==1 &&
          stats.frame_count==6 && stats.controller_current==0x0140 &&
          stats.controller_previous==0x0240,
          "first runtime remains usable with its own state after second shutdown");

    CHECK(rdr_runtime_shutdown(&runtime,sizeof(runtime))==1 && !runtime,
          "runtime cleanly shuts down");
    CHECK(rdr_runtime_shutdown(&runtime,sizeof(runtime))==1,
          "shutdown is idempotent");
    puts("PASS public C ABI: 2 isolated handles, 8 frames, controller changes, query hit/miss/error, malformed inputs, teardown");
    return 0;
}
