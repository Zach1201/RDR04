#include "runtime.h"
#include "synthetic_services.h"
#include <stddef.h>
#if __STDC_HOSTED__
#include <stdlib.h>
#include <stdio.h>
#endif

/* Deliberately separate memory from the scheduler. Only a small synthetic
   scene and the traversal bias are mapped; no executable or disc is needed. */
enum { MANAGER=0x1000, HEADS=0x1100, POOL=0x1200, OBJECT=0x1300,
       HOLDER=0x1400, SHAPE=0x1500, DISPATCH=0x1600, ROOT=0x1700,
       LEAF=0x1800, VERTICES=0x1900, FACES=VERTICES+48, END=FACES+64 };
typedef struct { uint32_t data[(END-MANAGER)/4], descents; } Map;
#define AT(a) map.data[((a)-MANAGER)/4]

static uint32_t bits(float f) {
    union {float f; uint32_t u;} w={f};
    return w.u;
}

/* Private effect bus: no writes to the scene or scheduler. */
typedef struct { uint32_t point[3], calls; } Effect;
static int effect_load(void *state,uint32_t addr,unsigned width,uint32_t *value) {
    (void)state;
    if (width!=4) return 0;
    if (addr==0x4f9f98) *value=0x2000;
    else if (addr==0x3060) *value=0x4000;
    else if (addr==0x4020) *value=0x5000;
    else return 0;
    return 1;
}
static int effect_store(void *state,uint32_t addr,uint32_t value) {
    if (addr<0x3004 || addr>0x300c || (addr&3)) return 0;
    ((Effect *)state)->point[(addr-0x3004)/4]=value;
    return 1;
}
static int effect_allocate(void *state,uint32_t manager,uint32_t selector,uint32_t *object) {
    if (manager!=0x2000 || selector!=7 || ((Effect *)state)->calls) return 0;
    *object=0x3000;
    return 1;
}
static int effect_dispatch(void *state,uint32_t target,uint32_t object) {
    if (target!=0x5000 || object!=0x3000) return 0;
    ++((Effect *)state)->calls;
    return 1;
}

static int read_map(void *state,uint32_t addr,unsigned width,uint32_t *value) {
    Map *m=state;
    if (addr==0x4f7ee0 && width==4) {
        *value=bits(0.5f);
        return 1;
    }
    if ((width!=2 && width!=4) || (addr&(width-1)) ||
        addr<MANAGER || addr>END-width) return 0;
    if (addr==SHAPE+0x7c) m->descents++;
    *value=m->data[(addr-MANAGER)/4]>>(8*(addr&2));
    if (width==2) *value&=65535;
    return 1;
}

#define REQUIRE(x) do { if (!(x)) return __LINE__; } while (0)
static int exercise(uint8_t *ram) {
    Runtime rt;
#if __STDC_HOSTED__
    Map map={0};
#else
    static Map map; /* Fresh ELF BSS, single run. */
#endif
    SceneSource scene={.manager=MANAGER,
                       .flags={16,32},.mask=15,.source26=0xabcd,.source29=0x67,.caller2a=0xa5a5};
    scene.bus.state=&map;
    scene.bus.load=read_map;
    AT(MANAGER+0x84)=0x5071c8;
    AT(MANAGER+0xd4)=bits(1);
    AT(MANAGER+0xdc)=4;
    AT(MANAGER+0xe0)=HEADS;
    AT(MANAGER+0x10)=2<<16;
    AT(MANAGER+0x14)=1<<16;
    AT(MANAGER+0x20)=POOL;
    for (unsigned i=20;i<40;i+=4) AT(HEADS+i)=UINT32_MAX;
    AT(HEADS+28)=0xffff0001;
    AT(POOL+12)=65535;
    AT(POOL+20)=OBJECT;
    AT(OBJECT+4)=HOLDER;
    AT(OBJECT+16)=AT(OBJECT+32)=AT(OBJECT+48)=bits(1);
    AT(HOLDER+12)=SHAPE;
    AT(HOLDER+16)=16;
    AT(HOLDER+20)=32;
    AT(SHAPE)=DISPATCH;
    AT(DISPATCH+0x58)=0x2aca90;
    AT(SHAPE+0x38)=bits(8);
    AT(SHAPE+0x4c)=3;
    AT(SHAPE+0x50)=2;
    AT(SHAPE+0x68)=VERTICES;
    AT(SHAPE+0x6c)=FACES;
    AT(SHAPE+0x70)=END;
    AT(SHAPE+0x7c)=ROOT;
    for (unsigned i=0;i<6;i++) AT(ROOT+4*i)=AT(LEAF+4*i)=bits(i<3 ? -8 : 8);
    AT(ROOT+28)=LEAF;
    AT(LEAF+24)=1|(1<<16);
    const float vertices[]={-3,0,3,5,0,3,-3,0,-5};
    for (unsigned i=0;i<9;i++) AT(VERTICES+4*i)=bits(vertices[i]);
    AT(FACES+36)=bits(1);
    AT(FACES+48)=1<<16;
    AT(FACES+52)=2;

    REQUIRE(seed_synthetic_services(ram) && runtime_init(&rt,ram,GUEST_BYTES,1));
    REQUIRE(!rt.scene && !rt.hooks.impact);
    rt.scene=&scene;
    rt.budget=123;
    const float start[]={0.5f,1,-0.5f},end[]={0.5f,-3,-0.5f};
    float hit[]={-100,-100,-100};
    REQUIRE(runtime_scene_query(&rt,start,end,4,hit)==-1 && rt.budget==123);
    REQUIRE(runtime_scene_query(&rt,start,end,4097,hit)==-1);
    REQUIRE(hit[0]==-100 && hit[1]==-100 && hit[2]==-100);
    REQUIRE(runtime_scene_query(&rt,start,end,5,hit)==1 && rt.budget==123);
    REQUIRE(hit[0]==0.5f && hit[1]==0 && hit[2]==-0.5f);
    /* Separate query consumer: last byte of channel 3, previous sample
       already removed. Check both rates and preserve neighboring samples. */
    uint32_t consumer[34]={0};
    consumer[15]=bits(0.25f);
    consumer[16]=bits(0.5f);
    consumer[20]=bits(1);
    consumer[33]=0x01000101;
    REQUIRE(scene_consume_result(consumer,3,8,1,0.5f));
    REQUIRE(consumer[33]==0x00000101 && consumer[24]==0 && consumer[20]==bits(0.75f));
    consumer[24]=8;
    REQUIRE(scene_consume_result(consumer,3,8,0,0.5f));
    REQUIRE(consumer[33]==0x01000101 && consumer[24]==9 && consumer[20]==bits(0.875f));
    REQUIRE(!scene_consume_result(consumer,3,8,1,0.5f));
    REQUIRE(consumer[33]==0x01000101 && consumer[24]==9 && consumer[20]==bits(0.875f));
    uint32_t payload[11],budget=5;
    REQUIRE(scene_resolve(&scene,start,end,&budget,payload,NULL,NULL)==1 && !budget);
    REQUIRE(payload[0]==OBJECT && payload[7]==bits(0.25f) &&
            payload[9]==0xabcd0001 && payload[10]==0xa5a56701);
    payload[7]=5;
    REQUIRE(scene_resolve(&scene,start,end,payload+7,payload,NULL,NULL)==-1 && payload[7]==5);
    /* No fallback on unsupported lists, unknown method, cycle or bad bounds. */
    hit[0]=-100;
    for (unsigned i=0;i<2;i++) {
        AT(HEADS+20+4*i)=i ? 0xffff0000 : 0x0000ffff;
        REQUIRE(runtime_scene_query(&rt,start,end,20,hit)==-1);
        AT(HEADS+20+4*i)=UINT32_MAX;
    }
    AT(DISPATCH+0x58)=0;
    REQUIRE(runtime_scene_query(&rt,start,end,20,hit)==-1);
    AT(DISPATCH+0x58)=0x2aca90;
    AT(POOL+12)=1;
    REQUIRE(runtime_scene_query(&rt,start,end,20,hit)==-1);
    AT(POOL+12)=65535;
    AT(SHAPE+0x70)=END-4;
    REQUIRE(runtime_scene_query(&rt,start,end,20,hit)==-1);
    AT(SHAPE+0x70)=END;
    scene.exclude=OBJECT;
    REQUIRE(runtime_scene_query(&rt,start,end,2,hit)==0 && hit[0]==-100);
    /* Scheduled motion selects its own masks and excludes no object. */
    scene.mask=0;
    AT(HOLDER+16)=0x100;

    /* Trace both active items through the scheduled service on an empty leaf. */
    const uint8_t pad[]={0,0x41,0xff,0xff};
    const float force[]={0,0,0};
    AT(LEAF+24)=0;
    map.descents=0;
    uint32_t before=rt.queries;
    rt.override_clock=(ClockOverride){.pending=0x80,.rate=32,.accumulated=0.25f};
    REQUIRE(runtime_tick(&rt,0.125f,pad,sizeof pad,force));
    REQUIRE(rt.clock.seconds==0.03125f && rt.override_clock.pending==0 &&
            rt.override_clock.published==0.03125f && rt.override_clock.scaled==0.125f &&
            rt.override_clock.accumulated==0.375f);
    REQUIRE(runtime_tick(&rt,1.0f/60,pad,sizeof pad,force));
    REQUIRE(rt.clock.seconds==1.0f/60 && rt.override_clock.accumulated==0.375f);
    REQUIRE(map.descents==4 && rt.queries==before+4 && !rt.failed);
    REQUIRE(scene.exclude==OBJECT && scene.mask==0 && scene.flags[0]==16);
    /* Force a crossing on the next step. Without an impact service the
       scheduler must stop before disabling the active item. */
    uint32_t array,item,enabled;
    REQUIRE(rt.bus.load(&rt,rt.motion+0x120,4,&array) && rt.bus.load(&rt,array,4,&item));
    for (unsigned i=0;i<3;i++) {
        REQUIRE(rt.bus.store_word(&rt,item+0x24+4*i,bits(start[i])));
        REQUIRE(rt.bus.store_word(&rt,item+0xc4+4*i,bits(end[i])));
    }
    AT(LEAF+24)=1|(1<<16);
    REQUIRE(!runtime_tick(&rt,1.0f/60,pad,sizeof pad,force) && rt.failed);
    REQUIRE(map.descents==5 && rt.queries==before+5 &&
            rt.bus.load(&rt,item+0x280,1,&enabled) && enabled==1);
    Effect effect={{0,0,0},0};
    ImpactServices services={{&effect,effect_load,0,effect_store,0},0x5000,
                             effect_allocate,effect_dispatch};
    REQUIRE(runtime_init(&rt,ram,GUEST_BYTES,2) && !rt.scene &&
            !runtime_bind_impacts(&rt,&services));
    rt.scene=&scene;
    REQUIRE(runtime_bind_impacts(&rt,&services));
    REQUIRE(rt.bus.load(&rt,rt.motion+0x120,4,&array) && rt.bus.load(&rt,array,4,&item));
    uint32_t other;
    REQUIRE(rt.bus.load(&rt,array+8,4,&other) &&
            rt.bus.store_word(&rt,other+0x28,bits(-2)) &&
            rt.bus.store_word(&rt,other+0xc8,bits(-2)));
    /* Cancel gravity for an exactly representable quarter-segment hit. */
    REQUIRE(rt.bus.store_word(&rt,item+0xd4,bits(9.8f)));
    for (unsigned i=0;i<3;i++) {
        REQUIRE(rt.bus.store_word(&rt,item+0x24+4*i,bits(start[i])));
        REQUIRE(rt.bus.store_word(&rt,item+0xc4+4*i,bits(end[i])));
    }
    /* Select only the second holder. Both motion items still get their turns. */
    PhysicsEvent event={0,rt.records+704+32,rt.records+704+0xc0};
    PhysicsSchedule schedule={1,bits(1.0f/60),&event,1};
    REQUIRE(runtime_tick_scheduled(&rt,1.0f/60,pad,sizeof pad,force,&schedule));
    REQUIRE(rt.body_calls==3 && rt.queries==2 && effect.calls==1 &&
            rt.bus.load(&rt,item+0x280,1,&enabled) && !enabled);
    REQUIRE(effect.point[0]==bits(start[0]) && effect.point[1]==0 &&
            effect.point[2]==bits(start[2]));
    REQUIRE(runtime_tick(&rt,1.0f/60,pad,sizeof pad,force));
    REQUIRE(rt.body_calls==6 && rt.queries==3 && effect.calls==1);
    /* Empty holder pass still runs the one remaining active motion item. */
    PhysicsSchedule empty={3,bits(1.0f/60),NULL,0};
    REQUIRE(runtime_tick_scheduled(&rt,1.0f/60,pad,sizeof pad,force,&empty));
    REQUIRE(rt.body_calls==7 && rt.queries==4 && effect.calls==1);
    REQUIRE(runtime_bind_impacts(&rt,0) && !rt.hooks.impact && !rt.impacts);
    REQUIRE(!runtime_tick_scheduled(&rt,1.0f/60,pad,sizeof pad,force,&schedule) &&
            rt.failed && rt.body_calls==7);
    REQUIRE(runtime_init(&rt,ram,GUEST_BYTES,1) && !rt.scene && !rt.impacts);
    return 0;
}

#if __STDC_HOSTED__
int main(void) {
    uint8_t *ram=calloc(GUEST_BYTES,1);
    if (!ram) return 1;
    int status=exercise(ram);
    free(ram);
    if (status) fprintf(stderr,"FAIL scheduled scene at line %d\n",status);
    else puts("PASS runtime mesh, explicit holder schedule and opt-in impact dispatch");
    return status;
}
#else
__attribute__((noreturn)) void _start(void) {
    static uint8_t ram[GUEST_BYTES];
    register long status __asm__("x0")=exercise(ram);
    register long exit_call __asm__("x8")=93;
    __asm__ volatile("svc 0" : : "r"(status),"r"(exit_call) : "memory");
    __builtin_unreachable();
}
#endif
