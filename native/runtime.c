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

/* Host stand-ins for the unresolved services surrounding 002BF168. */
static int runtime_accept(void *state, uint32_t manager, const float start[3],
                          const float end[3]) {
    Runtime *rt=state;
    (void)start; (void)end;
    if (!rt || manager!=rt->manager) return 0;
    rt->broadphase_count=0;
    rt->broadphase_position=0;
    rt->broadphase_group=0;
    rt->broadphase_chain=0;
    rt->broadphase_ready=0;
    return 1;
}
static int runtime_notify(void *state, uint32_t manager, uint32_t list,
                          uint32_t index) {
    (void)state; (void)manager; (void)list; (void)index;
    return 1;
}
static int runtime_post(void *state, uint32_t out, uint32_t published) {
    (void)state; (void)out; (void)published;
    return 1;
}
static int runtime_finish(void *state, uint32_t manager) {
    (void)state; (void)manager;
    return 1;
}

/* Scratch in the synthetic motion object's unused tail. */
#define QUERY_OUT 0x3a0u
#define QUERY_CURSOR 0x3d0u

/*
 * The recovered broadphase boundary is callback-driven because the live
 * manager arrays and post-filter services are not yet a production contract.
 * The synthetic runtime does, however, own the same record pool and the
 * already-verified +0/+6 record heads.  Use that one proven stage here rather
 * than maintaining a second record-chain enumerator.  The 0x04/0x08/0x01
 * array stages remain deliberately outside the runtime query.
 */
static int runtime_broad_descriptor(void *state, uint32_t manager,
                                    uint32_t group, uint16_t heads[5]) {
    Runtime *rt=state;
    uint32_t groups, base, value;
    if (!rt || !heads || manager!=rt->manager ||
        !load(rt,manager+0xdc,2,&groups) || group>=groups ||
        !load(rt,manager+0xe0,4,&base) || !base ||
        base>UINT32_MAX-10u*group-8u)
        return 0;
    for (unsigned i=0; i<5; ++i) heads[i]=UINT16_MAX;
    /* Group zero is the free pool and group one is the parked pool in this
       fixture; the recovered query starts at group two. */
    if (group<2) {
        rt->broadphase_group=group;
        return 1;
    }
    if (!load(rt,base+10u*group,2,&value)) return 0;
    heads[0]=(uint16_t)value;
    if (!load(rt,base+10u*group+6u,2,&value)) return 0;
    heads[3]=(uint16_t)value;
    rt->broadphase_group=group;
    return 1;
}

static int runtime_broad_visit(void *state, uint32_t manager,
                               BroadphaseSource source, uint16_t index,
                               uint32_t *object, uint16_t *next,
                               uint16_t *quantized) {
    Runtime *rt=state;
    uint32_t record, holder, value, seen, slot, bit;
    if (!rt || manager!=rt->manager || !object || !next || !quantized ||
        (source!=BROADPHASE_RECORD_HEAD0 &&
         source!=BROADPHASE_RECORD_HEAD6) ||
        index>=rt->count || !rt->records ||
        rt->records>UINT32_MAX-704u*index)
        return 0;
    record=rt->records+704u*index;
    if (!load(rt,record+0x10,2,&value) || value!=rt->broadphase_group ||
        !load(rt,record,2,&value) || value>UINT16_MAX)
        return -1;
    *next=(uint16_t)value;
    if (!load(rt,record+0x14,4,&holder) || !holder || (holder&3) ||
        !load(rt,holder,4,object) || !*object || (*object&3))
        return -1;
    slot=rt->motion+QUERY_CURSOR+16u+(index/32u)*4u;
    bit=1u<<(index%32u);
    if (!load(rt,slot,4,&seen) || (seen&bit) || !word(rt,slot,seen|bit))
        return -1;
    *quantized=index;
    rt->broadphase_chain=(source==BROADPHASE_RECORD_HEAD6);
    return 1;
}

static int runtime_broad_predicate(void *state, uint32_t manager,
                                   uint32_t object) {
    Runtime *rt=state;
    uint32_t parent, shape, enabled;
    if (!rt || manager!=rt->manager || !object || (object&3) ||
        !load(rt,object+4,4,&parent) || !parent || (parent&3) ||
        !load(rt,parent+12,4,&shape) || !shape || (shape&3) ||
        !load(rt,shape+7,1,&enabled))
        return -1;
    return enabled ? 1 : 0;
}

static int runtime_broad_post(void *state, uint32_t manager,
                              uint32_t object, uint32_t slot,
                              uint16_t quantized) {
    Runtime *rt=state;
    if (!rt || manager!=rt->manager || !object || slot!=0xa8 ||
        quantized>=rt->count || rt->broadphase_count>=MAX_BODIES)
        return 0;
    rt->broadphase_candidates[rt->broadphase_count++]=(SceneCandidate){
        2u*rt->broadphase_group+rt->broadphase_chain, quantized, object};
    return 1;
}

static int cursor_save(Runtime *rt, uint32_t group, uint32_t chain,
                       uint32_t index, uint32_t visited) {
    uint32_t c=rt->motion+QUERY_CURSOR;
    return word(rt,c,group) && word(rt,c+4,chain) && word(rt,c+8,index) &&
           word(rt,c+12,visited);
}

static int runtime_enumerate(void *state, uint32_t manager, uint32_t mask,
                             uint32_t *budget, SceneCandidate *candidate) {
    Runtime *rt=state;
    uint32_t groups, declared_count, records, heads, expected, visited;
    if (!rt || !budget || !candidate || manager!=rt->manager) return -1;
    if (!load(rt,manager+0xdc,2,&groups) || groups!=12 ||
        !load(rt,manager+0x24,2,&declared_count) ||
        declared_count!=rt->count ||
        !load(rt,manager+0x34,4,&records) || records!=rt->records ||
        rt->records>UINT32_MAX-704u*rt->count ||
        !load(rt,manager+0xe0,4,&heads) ||
        heads!=(expected=rt->records+704u*rt->count))
        return -1;
    if (!(mask & 0x02u)) return 0;
    if (!rt->broadphase_ready) {
        BroadphaseHooks hooks;
        hooks.descriptor=runtime_broad_descriptor;
        hooks.visit=runtime_broad_visit;
        hooks.predicate=runtime_broad_predicate;
        hooks.post=runtime_broad_post;
        int status=geometry_broadphase(&rt->bus,manager,groups,0x02u,
                                       budget,&hooks,&visited);
        if (status<0) return -1;
        rt->broadphase_ready=1;
    }
    if (rt->broadphase_position>=rt->broadphase_count) return 0;
    *candidate=rt->broadphase_candidates[rt->broadphase_position++];
    return 1;
}

static int runtime_narrow(void *state, uint32_t object, uint32_t receiver,
                          const float local_start[3], const float local_end[3],
                          float limit, GeometryResult *result) {
    Runtime *rt=state;
    float rows[3][3], position[3], center_world[3], center[3]={0,0,0};
    float radius, radius2, delta[3], length2, t=0, closest[3], distance2;
    if (!rt || !result || !receiver || (receiver&3) || !finite_float(limit) ||
        !transform_point(&rt->bus,receiver,object+16,center_world) ||
        !runtime_float(rt,receiver+0x38,&radius) || radius<0) return -1;
    for (unsigned i=0;i<3;i++) {
        if (!runtime_float(rt,object+0x10+12*i,&rows[i][0]) ||
            !runtime_float(rt,object+0x14+12*i,&rows[i][1]) ||
            !runtime_float(rt,object+0x18+12*i,&rows[i][2]) ||
            !runtime_float(rt,object+0x34+4*i,&position[i])) return -1;
    }
    for (unsigned i=0;i<3;i++) {
        float rel[3], acc;
        for (unsigned j=0;j<3;j++) rel[j]=center_world[j]-position[j];
        acc=rows[i][0]*rel[0]; acc=acc+rows[i][1]*rel[1];
        center[i]=acc+rows[i][2]*rel[2];
    }
    for (unsigned i=0;i<3;i++) delta[i]=local_end[i]-local_start[i];
    length2=delta[0]*delta[0]+delta[1]*delta[1]+delta[2]*delta[2];
    radius2=radius*radius;
    if (!finite_vector(center) || !finite_float(length2) || length2<0 ||
        !finite_float(radius2)) return -1;
    if (length2>0) {
        float rel[3]={center[0]-local_start[0],center[1]-local_start[1],
                      center[2]-local_start[2]};
        float projection=rel[0]*delta[0]+rel[1]*delta[1]+rel[2]*delta[2];
        if (!finite_float(projection)) return -1;
        t=projection/length2;
        if (!finite_float(t)) return -1;
        if (t<0) t=0;
        if (t>1) t=1;
    }
    for (unsigned i=0;i<3;i++) closest[i]=local_start[i]+t*delta[i];
    distance2=0;
    for (unsigned i=0;i<3;i++) {
        float d=center[i]-closest[i];
        distance2+=d*d;
    }
    if (!finite_float(distance2)) return -1;
    if (distance2>radius2 || limit<t) return 0;
    result->fraction=t; result->flag=1;
    for (unsigned i=0;i<3;i++) {
        float world=position[i], normal=0;
        for (unsigned j=0;j<3;j++) world+=rows[j][i]*closest[j];
        if (radius>0) normal=(closest[i]-center[i])/radius;
        if (!finite_float(world) || !finite_float(normal)) return -1;
        result->point[i]=world; result->vector[i]=normal;
    }
    return 1;
}

static int runtime_publish(void *state, uint32_t out, uint32_t object,
                           const GeometryResult *result) {
    Runtime *rt=state;
    if (!scene_publish(&rt->bus,out,object,result)) return 0;
    for (unsigned i=0;i<3;i++)
        if (!word(rt,out+4+4*i,bits(result->point[i]))) return 0;
    return 1;
}

static int query_impl(void *state, uint32_t manager, uint32_t target,
                      const float start[3], const float end[3], float hit[3], int scheduled) {
    Runtime *rt=state;
    uint32_t groups=0, out, c, value;
    int result;
    SceneQueryHooks hooks;
    hooks.prepare=runtime_accept;
    hooks.enumerate=runtime_enumerate;
    hooks.narrow=runtime_narrow;
    hooks.publish=runtime_publish;
    hooks.notify=runtime_notify;
    hooks.post=runtime_post;
    hooks.finish=runtime_finish;
    if (!rt || manager!=rt->manager || target!=0x2bf168 ||
        !finite_vector(start) || !finite_vector(end) || !hit) return -1;
    if (rt->scene) {
        uint32_t output[11];
        SceneSource request=*rt->scene;
        if (scheduled) {
            /* 00468D98..00468E04, including the JALR delay slot. */
            request.exclude=0;
            request.flags[0]=0x110f;
            request.flags[1]=UINT32_MAX;
            request.mask=15;
        }
        rt->queries++;
        result=scene_resolve(&request,start,end,&rt->budget,output,0,0);
        if (result==1) for (unsigned i=0;i<3;i++) {
            union { uint32_t u; float f; } point={output[1+i]};
            hit[i]=point.f;
        }
        return result;
    }
    if (!rt->records || !rt->count || rt->count>MAX_BODIES ||
        rt->records>UINT32_MAX-704u*(rt->count-1) ||
        !rt->bus.load || !rt->bus.store_word || !rt->bus.store_small) return -1;
    if (!load(rt,manager+0xdc,2,&groups) || !groups) return -1;
    out=rt->motion+QUERY_OUT; c=rt->motion+QUERY_CURSOR;
    /* Synthetic active groups begin at 2; 0 is free and 1 is parked. */
    if (!cursor_save(rt,1,1,0xffff,0) || !word(rt,c+16,0) || !word(rt,c+20,0)) return -1;
    rt->queries++;
    result=scene_query(&rt->bus,manager,0xf,start,end,out,&rt->budget,&hooks);
    if (result!=1) return result;
    for (unsigned i=0;i<3;i++) {
        union {uint32_t u; float f;} v;
        if (!load(rt,out+4+4*i,4,&value)) return -1;
        v.u=value;
        if (!finite_float(v.f)) return -1;
        hit[i]=v.f;
    }
    return 1;
}
static int runtime_query(void *state, uint32_t manager, uint32_t target,
                          const float start[3], const float end[3], float hit[3]) {
    return query_impl(state,manager,target,start,end,hit,1);
}
static int runtime_impact(void *state, const float hit[3]) {
    Runtime *rt=state;
    return rt->scene && finite_vector(hit) && impact_response(rt->impacts,hit);
}
int runtime_bind_impacts(Runtime *rt, const ImpactServices *services) {
    if (!rt || !rt->memory || rt->failed ||
        (services && (!rt->scene || !impact_services_valid(services)))) return 0;
    rt->impacts=services;
    rt->hooks.impact=services ? runtime_impact : 0;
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
    rt->impacts=0;
    rt->hooks.center=save_center;
    rt->scene=0;
    rt->memory=memory; rt->used=ARENA; rt->count=count;
    rt->budget=0; /* runtime_tick or a direct query caller supplies the budget. */
    rt->clock=(UpdateClock){0,0,0};
    rt->override_clock=(ClockOverride){0};
    rt->body_calls=rt->record_calls=rt->moves=rt->queries=0;
    rt->broadphase_count=rt->broadphase_position=0;
    rt->broadphase_group=rt->broadphase_chain=0;
    rt->broadphase_ready=0;
    rt->controller_current=rt->controller_previous=0;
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
    H(m+4,count); W(m+8,tags); W(m+12,indices); H(m+0x24,count);
    W(m+0x34,rt->records);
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

int runtime_scene_query(Runtime *rt, const float start[3], const float end[3],
                        uint32_t budget, float hit[3]) {
    float result_point[3];
    uint32_t previous_budget;
    int result;
    if (!rt || rt->failed || !rt->memory || !start || !end || !hit ||
        !finite_vector(start) || !finite_vector(end) || !budget ||
        budget>1000000u) return -1;
    previous_budget=rt->budget;
    rt->budget=budget;
    result=query_impl(rt,rt->manager,0x2bf168u,start,end,result_point,0);
    rt->budget=previous_budget;
    if (result==1) {
        if (!finite_vector(result_point)) return -1;
        for (unsigned i=0;i<3;i++) hit[i]=result_point[i];
    }
    return result;
}

int runtime_tick(Runtime *rt, float dt, const uint8_t *packet, unsigned size,
                 const float impulse[3]) {
    return runtime_tick_scheduled(rt,dt,packet,size,impulse,0);
}

int runtime_tick_scheduled(Runtime *rt, float dt, const uint8_t *packet, unsigned size,
                           const float impulse[3], const PhysicsSchedule *schedule) {
    if (!rt || rt->failed || !rt->memory || !impulse) return 0;
    rt->failed=1;
    REQUIRE(!rt->impacts || (rt->scene && impact_services_valid(rt->impacts)));
    int overridden=consume_clock_override(&rt->override_clock,dt);
    REQUIRE(overridden>=0);
    rt->clock.seconds=overridden ? rt->override_clock.published : dt;
    REQUIRE(finish_clock(&rt->clock,0.0001f,0.1f));
    W(0x4f7df0,bits(rt->clock.seconds)); W(0x4f7df8,bits(rt->clock.reciprocal));
    W(0x4f7e0c,rt->clock.iterations);
    REQUIRE(apply_pad(&rt->bus,0x73b780,packet,size));
    REQUIRE(load(rt,0x73b780+0x17c,4,&rt->controller_current));
    REQUIRE(load(rt,0x73b780+0x188,4,&rt->controller_previous));
    /* Test driver supplies impulses independently of button bindings. */
    for (unsigned i=0; i<3; i++) {
        REQUIRE(impulse[i]>=-FLT_MAX && impulse[i]<=FLT_MAX);
        W(rt->records+0xc0+0xa8+4*i,bits(impulse[i]));
    }
    if (schedule) {
        uint32_t remaining=PHYSICS_MAX_EVENTS;
        REQUIRE((!schedule->count || schedule->events) && schedule->count<=remaining);
        for (uint32_t j=0; j<schedule->count; ++j) {
            uint32_t h=schedule->events[j].holder;
            uint32_t offset=h-(rt->records+32);
            REQUIRE(offset%704==0 && offset/704<rt->count &&
                    schedule->events[j].body==h+0xa0);
        }
        REQUIRE(replay_physics(&rt->bus,schedule,&remaining));
    } else {
        /* Default diagnostic order, independent of live cadence. */
        for (unsigned j=0; j<rt->count; j++) {
            uint32_t h=rt->records+704*j+32, table, target;
            REQUIRE(load(rt,h+0x8c,4,&table) && table==0x507508 &&
                    load(rt,table+12,4,&target) && target==0x2b7030 &&
                    dispatch(rt,target,h,0));
        }
    }
    W(rt->bucket+4,0);
    /* Scene enumeration charges one unit per list probe, including empty
       primary/secondary heads and the final end probe. */
    rt->budget=5+rt->count*30;
    REQUIRE(update_children(&rt->bus,rt->root,&rt->budget));
    uint32_t queued;
    REQUIRE(load(rt,rt->bucket+4,4,&queued) && queued==1);
    rt->failed=0;
    return 1;
}
