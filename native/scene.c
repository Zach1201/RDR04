#include "scene.h"
#include <float.h>

enum { EE_END=0x2000000, SCRATCH=EE_END, MAX_ROWS=75 };
typedef union { float f; uint32_t u; } Word;

static int finite_value(float v) { return v>=-FLT_MAX && v<=FLT_MAX; }

int scene_consume_result(uint32_t state[34], uint32_t channel, uint32_t sample,
                         int hit, float seconds) {
    if (!state || channel>=4 || sample>=9 || (hit!=0 && hit!=1) ||
        !finite_value(seconds) || seconds<0) return 0;
    uint32_t total=state[0x54/4+channel];
    if (total>8) return 0;
    /* s0 selects one byte of a nine-sample group; s1 and s6 select
       the matching integer total and rate-limited float. */
    uint32_t byte=0x64+9*channel+sample, shift=8*(byte%4);
    uint32_t miss=1u-(uint32_t)hit;
    Word current={.u=state[0x44/4+channel]}, scale={.u=0x3de38e39};
    float change=(float)(total+miss)*scale.f-current.f;
    Word rate={.u=state[change>0 ? 0x3c/4 : 0x40/4]};
    if (!finite_value(current.f) || !finite_value(change) ||
        !finite_value(rate.f) || rate.f<0) return 0;
    float limit=rate.f*seconds;
    if (!finite_value(limit)) return 0;
    if (change>limit) change=limit;
    if (change < -limit) change=-limit;
    current.f+=change;
    if (!finite_value(current.f)) return 0;
    state[byte/4]=(state[byte/4]&~(255u<<shift)) | (miss<<shift);
    state[0x54/4+channel]=total+miss;
    state[0x44/4+channel]=current.u;
    return 1;
}

/* 001440E0 corrects truncation for negative non-integers. */
static int group_floor(float v, int32_t *out) {
    if (!(v>=-2147483648.0f && v<2147483648.0f)) return 0;
    int32_t n=(int32_t)v;
    *out=n-(v<(float)n);
    return 1;
}

/* 002C0330. Group two precedes the clipped X/Z rectangle. */
int scene_grid_groups(const SceneGrid *in, uint32_t out[75]) {
    if (!in || !out || (((uintptr_t)in|(uintptr_t)out)&3) ||
        !finite_value(in->scale) || in->scale<=0 ||
        !finite_value(in->margin) || in->margin<0) return -1;
    int32_t lo[2], hi[2];
    uint32_t size[2];
    for (unsigned i=0; i<2; ++i) {
        int32_t a=in->bounds[2*i], b=in->bounds[2*i+1];
        if (b<a) return -1;
        size[i]=(uint32_t)(b-a+1);
        float u=in->segment[2*i], v=in->segment[2*i+3];
        if (!finite_value(u) || !finite_value(v)) return -1;
        if (!group_floor(((u<v ? u : v)-in->margin)*in->scale,&lo[i]) ||
            !group_floor(((u>v ? u : v)+in->margin)*in->scale,&hi[i])) return -1;
        if (lo[i]<a) lo[i]=a;
        if (hi[i]>b) hi[i]=b;
    }
    if ((uint64_t)size[0]*size[1]+3>UINT16_MAX) return -1;
    unsigned n=1;
    out[0]=2;
    if (lo[1]>hi[1]) return 1;
    for (int32_t x=lo[0]; x<=hi[0]; ++x)
        for (int32_t z=lo[1]; z<=hi[1]; ++z) {
            out[n++]=3+(uint32_t)(x-in->bounds[0])*size[1]+(uint32_t)(z-in->bounds[2]);
            if (n==MAX_ROWS) return MAX_ROWS;
        }
    return (int)n;
}

static float dot3(const float *a, const float *b) {
    return (a[0]*b[0]+a[1]*b[1])+a[2]*b[2];
}

/* 002842F0 takes the squared radius in f12. Keep the guest comparison order. */
static int overlap(const float *center, const float *segment, float r2) {
    float v[3], d[3];
    if (!finite_value(r2)) return -1;
    for (unsigned i=0; i<3; ++i) {
        v[i]=segment[i]-center[i];
        d[i]=segment[i+3]-segment[i];
        if (!finite_value(v[i]) || !finite_value(d[i])) return -1;
    }
    float projection=dot3(v,d);
    if (!finite_value(projection)) return -1;
    if (projection<0) {
        float length2=dot3(d,d);
        if (!finite_value(length2)) return -1;
        if (length2<=-projection) {
            for (unsigned i=0; i<3; ++i) v[i]=segment[i+3]-center[i];
        } else {
            float lhs=dot3(v,v)*length2-projection*projection;
            float rhs=r2*length2;
            if (!finite_value(lhs) || !finite_value(rhs)) return -1;
            return lhs<=rhs;
        }
    }
    float distance2=dot3(v,v);
    return finite_value(distance2) ? distance2<=r2 : -1;
}

/* 002BCA40: object, excluded object, two masks. */
int scene_accept_object(const UpdateBus *bus, const uint32_t args[4], const float segment[6]) {
    if (!bus || !bus->load || !args || !segment) return -1;
    uint32_t object=args[0],holder,shape,flags;
    if (object==args[1]) return 0;
    if (!object || object>EE_END-64 || (object&15) ||
        !bus->load(bus->state,object+4,4,&holder) || !holder || holder>EE_END-24 ||
        (holder&3) || !bus->load(bus->state,holder+16,4,&flags)) return -1;
    if (!((flags & args[2]) >> 4)) return 0;
    if (!bus->load(bus->state,holder+20,4,&flags)) return -1;
    if (!((flags & args[3]) >> 4)) return 0;
    if (!bus->load(bus->state,holder+12,4,&shape) || !shape ||
        (shape&3) || shape>EE_END-60) return -1;
    float center[3];
    Word radius;
    if (!transform_point(bus,shape,object+16,center) ||
        !bus->load(bus->state,shape+56,4,&radius.u)) return -1;
    return overlap(center,segment,radius.f*radius.f);
}

typedef struct {
    const SceneSource *source;
    SceneGrid grid;
    uint32_t rows[MAX_ROWS], table, size, capacity[4], *budget;
    SceneLists lists;
    SceneCursor cursor;
    SceneCandidate candidate;
    uint32_t output[11], face;
    uint16_t source26;
    uint8_t source29;
    SceneVisit visit;
    void *observer;
} Query;

static int read_guest(void *state,uint32_t addr,unsigned width,uint32_t *v) {
    Query *q=state;
    if ((width!=2 && width!=4) || (addr&(width-1))) return 0;
    const UpdateBus *bus=&q->source->bus;
    return addr<=EE_END-width && bus->load(bus->state,addr,width,v)==1 &&
           (width==4 || *v<=UINT16_MAX);
}

static int read_query(void *state,uint32_t addr,unsigned width,uint32_t *v) {
    Query *q=state;
    if ((addr==SCRATCH || addr==SCRATCH+0x1c) && width==4) {
        *v=q->output[(addr-SCRATCH)/4];
        return 1;
    }
    return read_guest(state,addr,width,v);
}

static int write_scratch(void *state,uint32_t addr,uint32_t value) {
    Query *q=state;
    if (addr<SCRATCH || addr>=SCRATCH+44 || (addr&3)) return 0;
    q->output[(addr-SCRATCH)/4]=value;
    return 1;
}

static int reset_list(void *state,uint32_t addr,unsigned width,uint32_t value) {
    Query *q=state;
    static const unsigned offsets[]={0x2c,0x3e,0x4e,0x18};
    if (width!=2 || value) return 0;
    for (unsigned i=0;i<4;i++) if (addr==q->source->manager+offsets[i]) {
        q->lists.count[i]=0;
        return 1;
    }
    return 0;
}

static int descriptor(void *state,uint32_t m,uint32_t g,uint16_t heads[5]) {
    Query *q=state;
    if (m!=q->source->manager || g>=MAX_ROWS || q->rows[g]>=q->size) return 0;
    for (unsigned i=0;i<5;i++) {
        uint32_t h;
        if (!read_guest(q,q->table+10*q->rows[g]+2*i,2,&h)) return 0;
        heads[i]=(uint16_t)h;
    }
    return 1;
}

static int visit_row(void *state,uint32_t m,BroadphaseSource source,uint16_t index,
                     uint32_t *object,uint16_t *next,uint16_t *quantized) {
    /* No verified populated +44/+54 sources. Never silently skip one. */
    int record=source==BROADPHASE_RECORD_HEAD0 || source==BROADPHASE_RECORD_HEAD6;
    if (!record && source!=BROADPHASE_ARRAY_20) return 0;
    uint32_t base,n,link,v,stride=record ? 704 : 12;
    if (!read_guest(state,m+(record ? 0x34 : 0x20),4,&base) || !base || (base&3) ||
        !read_guest(state,m+(record ? 0x24 : 0x12),2,&n) || index>=n ||
        (uint64_t)base+n*stride>EE_END) return 0;
    uint32_t addr=base+index*stride;
    if (!read_guest(state,addr,2,&v) || (v!=UINT16_MAX && v>=n)) return 0;
    *next=(uint16_t)v;
    *quantized=index;
    if (!record) return read_guest(state,addr+8,4,object);
    return read_guest(state,addr+20,4,&link) && link && link<=EE_END-4 &&
           read_guest(state,link,4,object);
}

static int predicate(void *state,uint32_t m,uint32_t object) {
    Query *q=state;
    const SceneSource *s=q->source;
    uint32_t args[]={object,s->exclude,s->flags[0],s->flags[1]};
    if (m!=s->manager) return -1;
    UpdateBus bus={.state=q,.load=read_guest};
    return scene_accept_object(&bus,args,q->grid.segment);
}

static int append(void *state,uint32_t m,uint32_t obj,uint32_t slot,uint16_t index) {
    Query *q=state;
    unsigned channel=(slot-0xa8)/4;
    if (!obj || m!=q->source->manager || (slot!=0xa8 && slot!=0xb4) ||
        q->lists.count[channel]>=q->capacity[channel]) return 0;
    q->lists.indices[channel][q->lists.count[channel]++]=index;
    return 1;
}

static int prepare(void *state,uint32_t m,const float *start,const float *end) {
    static const unsigned limits[]={0x2a,0x3c,0x4c,0x16};
    Query *q=state;
    uint32_t table,visited;
    if (!read_guest(q,m+0x84,4,&table) || table!=0x5071c8 ||
        !read_guest(q,m+0xdc,2,&q->size) ||
        !read_guest(q,m+0xe0,4,&q->table) || !q->table || (q->table&1) ||
        (uint64_t)q->table+10*q->size>EE_END) return 0;
    for (unsigned i=0;i<4;i++) {
        uint32_t b;
        if (!read_guest(q,m+0xc8+2*i,2,&b) ||
            !read_guest(q,m+limits[i],2,&q->capacity[i]) || q->capacity[i]>128) return 0;
        q->grid.bounds[i]=(int16_t)b;
    }
    Word v;
    if (!read_guest(q,m+0xd4,4,&v.u)) return 0;
    q->grid.scale=v.f;
    if (!read_guest(q,m+0xd8,4,&v.u)) return 0;
    q->grid.margin=v.f;
    for (unsigned i=0;i<3;i++) {
        q->grid.segment[i]=start[i];
        q->grid.segment[i+3]=end[i];
    }
    int n=scene_grid_groups(&q->grid,q->rows);
    if (n<1) return 0;
    UpdateBus bus={.state=q};
    /* Construct callback tables at runtime: the freestanding ARM64 replay
       has no dynamic loader to relocate a static function pointer array. */
    BroadphaseHooks hooks;
    hooks.descriptor=descriptor;
    hooks.visit=visit_row;
    hooks.predicate=predicate;
    hooks.post=append;
    return geometry_broadphase(&bus,m,(unsigned)n,q->source->mask,q->budget,&hooks,&visited)==1;
}

static int enumerate(void *state,uint32_t m,uint32_t mask,uint32_t *budget,SceneCandidate *out) {
    Query *q=state;
    if (budget!=q->budget) return -1;
    UpdateBus bus={.state=q,.load=read_guest};
    int status=scene_next_candidate(&bus,m,mask,&q->lists,&q->cursor,out);
    if (status==1) q->candidate=*out;
    return status;
}

/* 0021A980 -> 002B4800. Only the captured unmasked, centered child
   layout is supported. Stage each child result in its own coordinate
   frame and apply the winning child pose once, before the object pose. */
static int nested(Query *q,uint32_t outer,const float local[6],float limit,
                  GeometryResult *result,uint32_t counts[3]) {
    uint32_t source,group,array,count,v,winner=UINT32_MAX;
    GeometryResult best;
    float pose[12],winning_pose[12],segment[6];
    Word word;
#define GET(base,off,dst) do { \
    if (!(base) || (base)>EE_END-4u-(off) || !read_guest(q,(base)+(off),4,&(dst))) return -1; \
} while (0)
#define EXPECT(base,off,want) do { GET(base,off,v); if (v!=(want)) return -1; } while (0)
    EXPECT(0x504ad8u,0x58,0x21a980);
    GET(outer,0x50,source);
    EXPECT(source,0x14,0);
    GET(outer,0x5c,group);
    EXPECT(group,0,0x507360);
    EXPECT(0x507360u,0x58,0x2b4800);
    EXPECT(group,0x58,0);
    EXPECT(group,0x60,outer+0x100);
    EXPECT(group,0x74,0);
    GET(group,0x50,count);
    GET(group,0x54,array);
    if (count>64 || count>*q->budget) return -1;
    counts[0]=counts[1]=counts[2]=0;
    for (unsigned i=0;i<count;i++) {
        uint32_t child;
        --*q->budget;
        GET(array,4*i,child);
        EXPECT(child,0,0x506b00);
        EXPECT(0x506b00u,0x58,0x292ea0);
        GET(child,4,v);
        if (v&0xff0000) return -1;
        for (unsigned j=0;j<12;j++) {
            GET(outer,0x100+48*i+4*j,word.u);
            pose[j]=word.f;
        }
        if (scene_local_segment(pose,local,local+3,segment)!=1) return -1;
        GET(child,0x4c,word.u);
        float radius=word.f;
        GET(child,0x50,word.u);
        GeometryResult hit;
        int status=geometry_capsule_side(segment,radius,word.f,limit,&hit);
        if (status<0) return -1;
        ++counts[1];
        if (!status) continue;
        ++counts[2];
        limit=hit.fraction;
        best=hit;
        winner=i;
        for (unsigned j=0;j<12;j++) winning_pose[j]=pose[j];
    }
#undef EXPECT
#undef GET
    if (winner==UINT32_MAX) return 0;
    uint32_t packed[11];
    packed[10]=0;
    if (scene_pack_mesh(packed,q->candidate.object,&best,2,2,(uint8_t)winner)!=1 ||
        scene_transform_result(packed,winning_pose)!=1) return -1;
    *result=best;
    for (unsigned i=0;i<3;i++) {
        result->point[i]=(Word){.u=packed[1+i]}.f;
        result->vector[i]=(Word){.u=packed[4+i]}.f;
    }
    q->face=2;
    q->source26=2;
    q->source29=(uint8_t)winner;
    return 1;
}

static int narrow(void *state,uint32_t obj,uint32_t receiver,const float *start,
                  const float *end,float limit,GeometryResult *result) {
    Query *q=state;
    MeshTrace trace;
    uint32_t counts[3],table;
    float local[]={start[0],start[1],start[2],end[0],end[1],end[2]};
    if (q->candidate.object!=obj || receiver>EE_END-4 ||
        !read_guest(q,receiver,4,&table)) return -1;
    int status;
    if (table==0x504ad8) {
        status=nested(q,receiver,local,limit,result,counts);
    } else {
        UpdateBus bus={.state=q,.load=read_guest};
        status=geometry_query_receiver(&bus,receiver,start,end,limit,
                                        q->budget,&trace,counts);
        if (status==1) {
            q->face=trace.index;
            q->source26=q->source->source26;
            q->source29=q->source->source29;
            *result=trace.hit;
        }
    }
    if (status>=0 && q->visit) {
        q->visit(q->observer,&q->candidate,receiver,local,limit,counts,status);
    }
    return status;
}

static int publish(void *state,uint32_t addr,uint32_t obj,const GeometryResult *hit) {
    Query *q=state;
    return addr==SCRATCH && scene_pack_mesh(q->output,obj,hit,q->face,
                              q->source26,q->source29)==1;
}

static int notify(void *state,uint32_t m,uint32_t list,uint32_t index) {
    Query *q=state;
    return m==q->source->manager && q->output[0]==q->candidate.object &&
           list==q->candidate.list && index==q->candidate.index;
}

static int post(void *state,uint32_t addr,uint32_t obj) {
    Query *q=state;
    if (addr!=SCRATCH || obj!=q->output[0] || obj>EE_END-64) return 0;
    float pose[12];
    for (unsigned i=0;i<12;i++) {
        Word w;
        if (!read_guest(q,obj+16+4*i,4,&w.u)) return 0;
        pose[i]=w.f;
    }
    return scene_transform_result(q->output,pose)==1;
}

static int finish(void *state,uint32_t m) {
    return m==((Query *)state)->source->manager;
}

static int overlaps(const void *p,uintptr_t n,const void *q,uintptr_t m) {
    uintptr_t a=(uintptr_t)p,b=(uintptr_t)q;
    return a<=b ? b-a<n : a-b<m;
}

int scene_resolve(const SceneSource *s,const float start[3],const float end[3],
                  uint32_t *budget,uint32_t output[11],SceneVisit visit,void *state) {
    if (!s || !s->bus.load || !s->manager || (s->manager&3) || s->manager>EE_END-0xe4 ||
        (s->mask&~15u) || !start || !end || !budget || !output ||
        (((uintptr_t)start|(uintptr_t)end|(uintptr_t)budget|(uintptr_t)output)&3) ||
        overlaps(output,44,budget,4) || overlaps(output,44,s,sizeof *s) ||
        overlaps(output,44,start,12) || overlaps(output,44,end,12) ||
        overlaps(budget,4,start,12) || overlaps(budget,4,end,12) ||
        overlaps(budget,4,s,sizeof *s) || !*budget || *budget>4096) return -1;
    Query q;
    q.source=s;
    q.budget=budget;
    q.visit=visit;
    q.observer=state;
    q.cursor=(SceneCursor){0,0};
    q.output[10]=(uint32_t)s->caller2a<<16;
    UpdateBus bus={&q,read_query,0,write_scratch,reset_list};
    SceneQueryHooks hooks;
    hooks.prepare=prepare;
    hooks.enumerate=enumerate;
    hooks.narrow=narrow;
    hooks.publish=publish;
    hooks.notify=notify;
    hooks.post=post;
    hooks.finish=finish;
    int status=scene_query_guest_pose(&bus,s->manager,s->mask,start,end,SCRATCH,budget,&hooks);
    if (status==1) {
        for (unsigned i=1;i<11;i++) output[i]=q.output[i];
        output[0]=q.output[0];
    }
    return status;
}
