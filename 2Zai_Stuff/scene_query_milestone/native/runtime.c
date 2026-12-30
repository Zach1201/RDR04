#include "runtime.h"
#include <float.h>

/* A host-owned arena for the headless test scene. This is separate from the
   game's allocator. Only populated ranges and known globals are writable. */
static int allowed(Runtime *rt, uint32_t p, unsigned n, int writing) {
    if ((n!=1 && n!=2 && n!=4) || (p&(n-1))) return 0;
    if (p>=ARENA && p<=rt->used-n) return 1;
    if (!writing && p>=GUEST_IMAGE && p<=GUEST_IMAGE+IMAGE_BYTES-n) return 1;
    return (p>=0x73b780 && p<=0x73b940-n) ||
           (n==4 && (p==0x4f7df0 || p==0x4f7df8 || p==0x4f7e0c ||
                     p==0x4f80ac || p==0x770d30 || p==0x79eea4 || p==0x79eea8));
}

static int load(void *state, uint32_t p, unsigned n, uint32_t *value) {
    Runtime *rt=state;
    if (!allowed(rt,p,n,0)) return 0;
    *value=0;
    for (unsigned i=0; i<n; i++) *value|=(uint32_t)rt->memory[p+i]<<(8*i);
    return 1;
}
static int store(void *state, uint32_t p, unsigned n, uint32_t value) {
    Runtime *rt=state;
    if (!allowed(rt,p,n,1)) return 0;
    for (unsigned i=0; i<n; i++) rt->memory[p+i]=(uint8_t)(value>>(8*i));
    return 1;
}
static int word(void *state, uint32_t p, uint32_t value) {
    return store(state,p,4,value);
}
static uint32_t bits(float f) {
    union {float f; uint32_t u;} v={f};
    return v.u;
}
static uint32_t allocate(Runtime *rt, uint32_t size) {
    uint32_t p=(rt->used+15u)&~15u;
    if (!size || p>GUEST_BYTES || size>GUEST_BYTES-p) return 0;
    rt->used=p+size;
    for (uint32_t i=p; i<rt->used; i++) rt->memory[i]=0;
    return p;
}
static int finite_float(float value) {
    return value>=-FLT_MAX && value<=FLT_MAX;
}

static int finite_vector(const float value[3]) {
    return value && finite_float(value[0]) && finite_float(value[1]) &&
           finite_float(value[2]);
}

static int runtime_float(Runtime *rt, uint32_t address, float *value) {
    union { uint32_t u; float f; } word;
    if (!rt || !value || !rt->bus.load ||
        !rt->bus.load(rt,address,4,&word.u) || !finite_float(word.f))
        return 0;
    *value=word.f;
    return 1;
}

/*
 * Host stand-ins for the services 002BF168 calls whose bodies are not
 * recovered. None of them performs guest work. A published hit still fails
 * closed later: schedule_motion requires the impact hook, which stays null.
 */
static int runtime_accept(void *state, uint32_t manager, const float start[3], const float end[3]) {
    (void)state; (void)manager; (void)start; (void)end;
    return 1; /* manager slot +110 */
}
static int runtime_notify(void *state, uint32_t manager, uint32_t list, uint32_t index) {
    (void)state; (void)manager; (void)list; (void)index;
    return 1; /* manager slot +10C after a publication */
}
static int runtime_post(void *state, uint32_t out, uint32_t published) {
    (void)state; (void)out; (void)published;
    return 1; /* 004728C0 */
}
static int runtime_finish(void *state, uint32_t manager) {
    (void)state; (void)manager;
    return 1; /* manager slot +B8 */
}

/* Scratch inside the synthetic motion object's unread tail: 0x20 bytes for
   the published output at +3A0 and the enumeration cursor at +3C0. */
#define QUERY_OUT 0x3a0u
#define QUERY_CURSOR 0x3c0u

static int cursor_save(Runtime *rt, uint32_t group, uint32_t chain, uint32_t index,
                       uint32_t visited) {
    uint32_t c=rt->motion+QUERY_CURSOR;
    return word(rt,c,group) && word(rt,c+4,chain) && word(rt,c+8,index) && word(rt,c+12,visited);
}

/* 002BD528/002B8118/002B80B0/002B8180 stand-in over the proxy manager: the
   primary (mask bit 0) and secondary (mask bit 1) chains of every group
   except the free pool. The original per-object test (table +108) is not
   recovered; a clear shape byte +07 skips the record as before. The list
   label passed to slot +10C is 2*group+chain with the record index. */
static int runtime_enumerate(void *state, uint32_t manager, uint32_t mask, uint32_t *budget,
                             SceneCandidate *candidate) {
    Runtime *rt=state;
    uint32_t groups, heads, records, c=rt->motion+QUERY_CURSOR, group, chain, index, visited;
    if (!budget || !candidate || manager!=rt->manager) return -1;
    if (!load(rt,manager+0xdc,2,&groups) || !groups || groups>1024 ||
        !load(rt,manager+0xe0,4,&heads) || !load(rt,manager+0x34,4,&records) ||
        records!=rt->records ||
        !load(rt,c,4,&group) || !load(rt,c+4,4,&chain) || !load(rt,c+8,4,&index) ||
        !load(rt,c+12,4,&visited)) return -1;
    for (;;) {
        uint32_t current, record, member, holder, object, parent, shape, enabled;
        if (index==0xffff) {
            for (;;) {
                if (chain) { chain=0; group++; } else chain=1;
                if (group>=groups) {
                    if (!cursor_save(rt,group,chain,index,visited)) return -1;
                    return 0;
                }
                if (!(mask & (chain ? 2u : 1u))) continue;
                if (!load(rt,heads+10*group+(chain ? 6u : 0u),2,&index)) return -1;
                if (index!=0xffff) break;
            }
        }
        /* More visits than pool records means a cycle or duplicate membership. */
        if (++visited>rt->count || index>=rt->count) return -1;
        current=index;
        record=records+704u*index;
        if (!load(rt,record,2,&index) || !cursor_save(rt,group,chain,index,visited)) return -1;
        if (!load(rt,record+0x10,2,&member) || member!=group) return -1;
        if (!load(rt,record+0x14,4,&holder) || !holder || (holder&3) ||
            !load(rt,holder,4,&object) || !object || (object&3)) return -1;
        if (!load(rt,object+4,4,&parent) || !parent || (parent&3) ||
            !load(rt,parent+12,4,&shape) || !shape || (shape&3)) return -1;
        if (!load(rt,shape+7,1,&enabled)) return -1;
        if (!enabled) continue;
        *candidate=(SceneCandidate){2*group+chain,current,object};
        return 1;
    }
}

/* The former sphere proxy, now the receiver slot +58 stand-in in the object
   frame. Its center, radius and clamped fraction are unchanged. */
static int runtime_narrow(void *state, uint32_t object, uint32_t receiver,
                          const float local_start[3], const float local_end[3],
                          float limit, GeometryResult *result) {
    Runtime *rt=state;
    float rows[3][3], position[3], center_world[3], center[3]={0,0,0}, radius=0, radius2;
    float delta[3], length2, t=0, closest[3], distance2;
    if (!rt || !result || !rt->bus.load || !receiver || (receiver&3) || !finite_float(limit))
        return -1;
    if (!transform_point(&rt->bus,receiver,object+16,center_world) ||
        !runtime_float(rt,receiver+0x38,&radius) || radius<0) return -1;
    for (unsigned i=0; i<3; i++) {
        if (!runtime_float(rt,object+0x10+12*i,&rows[i][0]) ||
            !runtime_float(rt,object+0x14+12*i,&rows[i][1]) ||
            !runtime_float(rt,object+0x18+12*i,&rows[i][2]) ||
            !runtime_float(rt,object+0x34+4*i,&position[i])) return -1;
    }
    for (unsigned i=0; i<3; i++) {
        float rel[3], acc;
        for (unsigned j=0; j<3; j++) rel[j]=center_world[j]-position[j];
        acc=rows[i][0]*rel[0]; acc=acc+rows[i][1]*rel[1]; center[i]=acc+rows[i][2]*rel[2];
    }
    for (unsigned i=0; i<3; i++) delta[i]=local_end[i]-local_start[i];
    length2=delta[0]*delta[0]+delta[1]*delta[1]+delta[2]*delta[2];
    radius2=radius*radius;
    if (!finite_vector(center) || !finite_float(length2) || length2<0 || !finite_float(radius2))
        return -1;
    if (length2>0) {
        float rel[3]={center[0]-local_start[0],center[1]-local_start[1],center[2]-local_start[2]};
        float projection=rel[0]*delta[0]+rel[1]*delta[1]+rel[2]*delta[2];
        if (!finite_float(projection)) return -1;
        t=projection/length2;
        if (!finite_float(t)) return -1;
        if (t<0) t=0;
        if (t>1) t=1;
    }
    for (unsigned i=0; i<3; i++) closest[i]=local_start[i]+t*delta[i];
    distance2=0;
    for (unsigned i=0; i<3; i++) {
        float d=center[i]-closest[i];
        distance2+=d*d;
    }
    if (!finite_float(distance2)) return -1;
    if (!(distance2<=radius2) || limit<t) return 0;
    result->fraction=t;
    result->flag=1;
    for (unsigned i=0; i<3; i++) {
        float world=position[i], normal=0;
        for (unsigned j=0; j<3; j++) world+=rows[j][i]*closest[j];
        if (radius>0) normal=(closest[i]-center[i])/radius;
        if (!finite_float(world) || !finite_float(normal)) return -1;
        result->point[i]=world;
        result->vector[i]=normal;
    }
    return 1;
}

/* 00472A70 stand-in: the two translated words, then the world hit point at
   +04 as a host extension read back by runtime_query. */
static int runtime_publish(void *state, uint32_t out, uint32_t object,
                           const GeometryResult *result) {
    Runtime *rt=state;
    if (!scene_publish(&rt->bus,out,object,result)) return 0;
    for (unsigned i=0; i<3; i++)
        if (!word(rt,out+4+4*i,bits(result->point[i]))) return 0;
    return 1;
}

static const SceneQueryHooks scene_hooks={
    runtime_accept,runtime_enumerate,runtime_narrow,runtime_publish,
    runtime_notify,runtime_post,runtime_finish};

/*
 * The recovered 002BF168 method clears query state, asks the manager for
   candidates and then walks bounded record lists before invoking each
 * candidate's virtual geometry method. scene_query now keeps those stages
   separate. The runtime supplies the list membership walk and the sphere
   narrow phase; the exact shape callback remains an unresolved service.
 */
static int runtime_query(void *state, uint32_t manager, uint32_t target,
                         const float start[3], const float end[3], float hit[3]) {
    Runtime *rt=state;
    uint32_t groups=0, out=rt->motion+QUERY_OUT, c=rt->motion+QUERY_CURSOR, value;
    int result;
    if (!rt || manager!=rt->manager || target!=0x2bf168 ||
        !finite_vector(start) || !finite_vector(end) || !hit ||
        !rt->records || !rt->count || rt->count>MAX_BODIES ||
        rt->records>UINT32_MAX-704u*(rt->count-1) ||
        !rt->bus.load || !rt->bus.store_word || !rt->bus.store_small)
        return -1;
    if (!load(rt,manager+0xdc,2,&groups) || !groups) return -1;
    /* An exhausted secondary chain of group 0: the first call advances to the
       primary chain of group 1, so the free pool is never enumerated. */
    if (!word(rt,c,0) || !word(rt,c+4,1) || !word(rt,c+8,0xffff) || !word(rt,c+12,0))
        return -1;
    rt->queries++;
    result=scene_query(&rt->bus,manager,0xf,start,end,out,&rt->budget,&scene_hooks);
    if (result!=1) return result;
    for (unsigned i=0; i<3; i++) {
        union {uint32_t u; float f;} v;
        if (!load(rt,out+4+4*i,4,&value)) return -1;
        v.u=value;
        if (!finite_float(v.f)) return -1;
        hit[i]=v.f;
    }
    return 1;
}
static int save_center(void *state, uint32_t owner, const float *point) {
    Runtime *rt=state;
    if (owner!=rt->motion) return 0;
    for (unsigned i=0; i<3; i++) rt->center[i]=point[i];
    return 1;
}
static int dispatch(void *state, uint32_t target, uint32_t p, uint32_t arg) {
    Runtime *rt=state;
    const UpdateBus *b=&rt->bus;
    switch (target) {
    case 0x468b18: return p==rt->motion && schedule_motion(b,p,&rt->budget,&rt->hooks);
    case 0x4c50d0: return update_registered(b,p);
    case 0x2b2f48: return update_records(b,p,&rt->budget);
    case 0x2b2ec0: return snapshot_transform(b,p);
    case 0x2bc400: {
        uint32_t old, now;
        if (!load(rt,arg+16,2,&old) || !update_record(b,p,arg) ||
            !load(rt,arg+16,2,&now)) return 0;
        rt->record_calls++;
        if (old!=now) rt->moves++;
        return 1;
    }
    case 0x2b7030: return step_holder(b,p);
    case 0x3ede40: {
        union {uint32_t u; float f;} dt={arg};
        rt->body_calls++;
        return integrate_body(b,p,dt.f);
    }
    case 0x4bda70: return 1;
    default: return 0;
    }
}

#define REQUIRE(x) do { if (!(x)) return 0; } while (0)
#define W(p,v) REQUIRE(word(rt,(p),(v)))
#define H(p,v) REQUIRE(store(rt,(p),2,(v)))

int runtime_init(Runtime *rt, uint8_t *memory, uint32_t bytes, unsigned count) {
    if (!rt || !memory || bytes<GUEST_BYTES || !count || count>MAX_BODIES) return 0;
    rt->failed=1;
    rt->bus=(UpdateBus){rt,load,dispatch,word,store};
    rt->hooks.query=runtime_query;
    rt->hooks.impact=0;
    rt->hooks.center=save_center;
    rt->memory=memory; rt->used=ARENA; rt->count=count;
    rt->clock=(UpdateClock){0,0,0};
    rt->body_calls=rt->record_calls=rt->moves=rt->queries=0;
    for (unsigned j=0; j<3; j++) rt->center[j]=0;
    for (unsigned i=0; i<0x1c0; i++) memory[0x73b780+i]=0;
    W(0x770d30,1);
    uint32_t root=rt->root=allocate(rt,32), wrapper=allocate(rt,32);
    uint32_t m=rt->manager=allocate(rt,0x100);
    uint32_t pool=allocate(rt,16+704*count), heads=allocate(rt,120);
    uint32_t tags=allocate(rt,count), indices=allocate(rt,2*count);
    uint32_t list=allocate(rt,2*count), flags=allocate(rt,(count+7)/8);
    rt->bucket=allocate(rt,0x654);
    REQUIRE(root && wrapper && m && pool && heads && tags && indices && list && flags && rt->bucket);
    W(pool,count);
    rt->records=pool+16;
    W(0x79eea4,1); W(0x79eea8,rt->bucket);
    W(0x4f80ac,m);
    /* A separate scheduled child exercises the array branch of 00468B18.
       Two active items straddle a disabled item. */
    uint32_t motion=rt->motion=allocate(rt,0x400), array=allocate(rt,12);
    REQUIRE(motion && array);
    W(motion,0x50e950); W(motion+12,1); W(motion+0x350,1);
    W(motion+0x120,array); H(motion+0x124,3);
    for (unsigned j=0; j<3; j++) {
        uint32_t item=allocate(rt,0x290);
        REQUIRE(item && init_body(&rt->bus,item+0x40));
        W(array+4*j,item); REQUIRE(store(rt,item+0x280,1,j!=1));
        W(item+0x24,bits((float)j)); W(item+0xc4,bits((float)j));
    }
    REQUIRE(attach_child(&rt->bus,root,motion,1));
    W(wrapper,0x505040); W(wrapper+12,1); W(wrapper+0x1c,m);
    REQUIRE(attach_child(&rt->bus,root,wrapper,1));
    W(m+8,tags); W(m+12,indices); H(m+0x24,count); W(m+0x34,rt->records);
    W(m+0x84,0x5071c8); W(m+0x90,list); W(m+0x94,flags);
    W(m+0xbc,bits(29)); W(m+0xc4,bits(29)); H(m+0xca,2); H(m+0xce,2);
    W(m+0xd4,bits(0.1f)); H(m+0xdc,12); W(m+0xe0,heads);
    for (unsigned j=0; j<12; j++) {
        H(heads+10*j,65535); H(heads+10*j+6,65535);
    }
    for (unsigned j=0; j<count; j++) {
        uint32_t r=rt->records+j*704;
        H(r,j+1<count ? j+1 : 65535); H(r+2,j ? j-1 : 65535);
        REQUIRE(init_body(&rt->bus,r+0xc0));
    }
    H(heads,0);
    for (unsigned j=0; j<count; j++) {
        uint32_t r, o=allocate(rt,0x84), parent=allocate(rt,16), shape=allocate(rt,64);
        REQUIRE(o && parent && shape && take_record(&rt->bus,m,count,&r) && r);
        REQUIRE(init_object(&rt->bus,o));
        W(o+4,parent); W(parent+12,shape); REQUIRE(store(rt,shape+7,1,1));
        W(o+16,bits(1)); W(o+32,bits(1)); W(o+48,bits(1));
        W(o+0x34,bits(2.0f+3*(j%7))); W(o+0x3c,bits(3.0f+4*(j%6)));
        H(o+8,j); W(r+0x14,r+32);
        REQUIRE(bind_holder(&rt->bus,r+32,o,r+0xc0));
        H(r+36,j);
        /* Group zero is the free pool. take_record has already detached r. */
        H(r+16,0);
        REQUIRE(update_record(&rt->bus,m,r));
    }
    rt->failed=0;
    return 1;
}

int runtime_tick(Runtime *rt, float dt, const uint8_t *packet, unsigned size,
                 const float impulse[3]) {
    if (!rt || rt->failed || !rt->memory || !impulse) return 0;
    rt->failed=1;
    rt->clock.seconds=dt;
    REQUIRE(finish_clock(&rt->clock,0.0001f,0.1f));
    W(0x4f7df0,bits(rt->clock.seconds)); W(0x4f7df8,bits(rt->clock.reciprocal));
    W(0x4f7e0c,rt->clock.iterations);
    REQUIRE(apply_pad(&rt->bus,0x73b780,packet,size));
    /* Test driver supplies impulses independently of button bindings. */
    for (unsigned i=0; i<3; i++) {
        REQUIRE(impulse[i]>=-FLT_MAX && impulse[i]<=FLT_MAX);
        W(rt->records+0xc0+0xa8+4*i,bits(impulse[i]));
    }
    /* Explicit test schedule. No claim that the original holder loop has
       this order or that the queue is cleared here by the game. */
    for (unsigned j=0; j<rt->count; j++) {
        uint32_t h=rt->records+704*j+32, table, target;
        REQUIRE(load(rt,h+0x8c,4,&table) && table==0x507508 &&
                load(rt,table+12,4,&target) && target==0x2b7030 &&
                dispatch(rt,target,h,0));
    }
    W(rt->bucket+4,0);
    rt->budget=5+rt->count*10;
    REQUIRE(update_children(&rt->bus,rt->root,&rt->budget));
    uint32_t queued;
    REQUIRE(load(rt,rt->bucket+4,4,&queued) && queued==1);
    rt->failed=0;
    return 1;
}
