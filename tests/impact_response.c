#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../native/impact.h"
#include <assert.h>
#include <string.h>

enum {
    OWNER=0x1000, ARRAY=0x2000, BODY=0x3000, OTHER=0x3400,
    MANAGER=0x4000, QUERY_TABLE=0x4200, EFFECT=0x5000, TABLE=0x6000,
    TARGET=0xf00100, GLOBAL=0x4f9f98
};
static unsigned char ram[0x7000];
static char trace[64];
static unsigned used;
static int result, redirect, allocation, delivery;
static uint32_t object, blocked, receiver;
static ImpactServices services;
static const uint32_t payload[]={0x67452301,0xefcdab89,0x10325476};

static void event(char c) {
    assert(used+1<sizeof trace);
    trace[used++]=c;
    trace[used]=0;
}

static void put(uint32_t p, uint32_t v) {
    assert(p<=sizeof ram-4);
    memcpy(ram+p,&v,4);
}

static int load(void *state, uint32_t p, unsigned n, uint32_t *v) {
    assert(state==ram);
    if (p==blocked) return 0;
    if (p==GLOBAL) {
        event('G');
        *v=receiver;
    } else if (p==0x4f7df0) *v=0; /* no timed body dispatch */
    else if (p==0x4f80ac) *v=MANAGER;
    else {
        if (p==EFFECT+0x60) event('T');
        if (p==TABLE+0x20) event('S');
        if (p>sizeof ram-n) return 0;
        *v=0;
        memcpy(v,ram+p,n);
    }
    return 1;
}

static int word(void *state, uint32_t p, uint32_t v) {
    assert(state==ram);
    if (p==blocked || p>sizeof ram-4) return 0;
    if (p>=EFFECT && p<EFFECT+0x64) {
        assert(p>=EFFECT+4 && p<=EFFECT+12);
        event("XYZ"[(p-EFFECT-4)/4]);
    }
    put(p,v);
    return 1;
}

static int small(void *state, uint32_t p, unsigned n, uint32_t v) {
    assert(state==ram && n==1 && p<sizeof ram);
    if (p==blocked) return 0;
    if (p==BODY+0x280 || p==OTHER+0x280) event('C');
    ram[p]=(unsigned char)v;
    return 1;
}

static int unexpected(void *state, uint32_t target, uint32_t p, uint32_t arg) {
    (void)state; (void)target; (void)p; (void)arg;
    assert(0);
    return 0;
}

static int query(void *state, uint32_t manager, uint32_t target,
                 const float start[3], const float end[3], float hit[3]) {
    assert(state==ram && manager==MANAGER && target==0x2bf168 && start && end);
    event('Q');
    if (redirect) put(ARRAY,OTHER);
    if (result==1) memcpy(hit,payload,12);
    return result;
}

static int allocate(void *state, uint32_t manager, uint32_t selector, uint32_t *out) {
    assert(state==ram && manager==0x7000 && selector==7);
    assert(!ram[(redirect ? OTHER : BODY)+0x280]);
    event('A');
    *out=object;
    return allocation;
}

static int dispatch(void *state, uint32_t target, uint32_t p) {
    assert(state==ram && target==TARGET && p==EFFECT);
    assert(!memcmp(ram+p+4,payload,12));
    for (unsigned i=0;i<4;i++) assert(ram[p+i]==0xcc && ram[p+16+i]==0xcc);
    event('D');
    return delivery;
}

static int impact(void *state, const float hit[3]) {
    assert(state==ram);
    return impact_response(&services,hit);
}

static int center(void *state, uint32_t owner, const float point[3]) {
    assert(state==ram && owner==OWNER && point);
    event('F');
    return 1;
}

static void reset(void) {
    memset(ram,0,sizeof ram);
    used=0;
    trace[0]=0;
    result=allocation=delivery=1;
    redirect=blocked=0;
    object=EFFECT;
    receiver=0x7000;
    put(OWNER+0x350,1);
    put(OWNER+0x120,ARRAY);
    put(OWNER+0x124,1);
    put(ARRAY,BODY);
    ram[BODY+0x280]=ram[OTHER+0x280]=0xa5;
    put(MANAGER+0x84,QUERY_TABLE);
    put(QUERY_TABLE+0xe4,0x2bf168);
    memset(ram+EFFECT,0xcc,20);
    put(EFFECT+0x60,TABLE);
    put(TABLE+0x20,TARGET);
    services=(ImpactServices){{ram,load,unexpected,word,small},TARGET,allocate,dispatch};
}

static int run(int enabled) {
    const MotionHooks hooks={query,enabled ? impact : 0,center};
    uint32_t budget=1;
    int ok=schedule_motion(&services.bus,OWNER,&budget,&hooks);
    assert(!budget);
    return ok;
}

int main(void) {
    reset();
    assert(run(1) && !strcmp(trace,"QCGAXYZTSDF"));
    assert(!ram[BODY+0x280]);
    assert(run(1) && !strcmp(trace,"QCGAXYZTSDF")); /* disabled on next pass */
    reset();
    redirect=1;
    assert(run(1) && ram[BODY+0x280]==0xa5 && !ram[OTHER+0x280]);
    reset();
    assert(!run(0) && !strcmp(trace,"Q") && ram[BODY+0x280]==0xa5);
    const int returns[]={0,-1,0x100,0x101};
    for (unsigned i=0;i<sizeof returns/sizeof *returns;i++) {
        reset();
        result=returns[i];
        assert(run(1)==(result==0) && ram[BODY+0x280]==0xa5);
        assert(!strcmp(trace,result ? "Q" : "QF"));
    }
    reset();
    blocked=BODY+0x280; /* failed initial read */
    assert(!run(1) && !used);
    reset();
    services.dispatch=0;
    assert(!impact_services_valid(&services) && !run(1) && !strcmp(trace,"QC"));
    reset();
    blocked=GLOBAL;
    assert(!run(1) && !strcmp(trace,"QC"));
    reset();
    receiver=0;
    assert(!run(1) && !strcmp(trace,"QCG"));
    reset();
    allocation=-1;
    assert(!run(1) && !strcmp(trace,"QCGA"));
    const uint32_t bad[]={0,3,0xfffffff0};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++) {
        reset();
        object=bad[i];
        assert(!run(1) && !strcmp(trace,"QCGA"));
        reset();
        put(EFFECT+0x60,bad[i]);
        assert(!run(1) && !strcmp(trace,"QCGAXYZT"));
    }
    reset();
    blocked=EFFECT+8;
    assert(!run(1) && !strcmp(trace,"QCGAX"));
    reset();
    put(TABLE+0x20,TARGET+4);
    assert(!run(1) && !strcmp(trace,"QCGAXYZTS"));
    reset();
    delivery=-1;
    assert(!run(1) && !strcmp(trace,"QCGAXYZTSD") && !ram[BODY+0x280]);
    return 0;
}
