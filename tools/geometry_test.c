#include "../native/scene.h"
#include <float.h>

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_clock(ClockOverride *clock,const float *scaled) {
    return consume_clock_override(clock,*scaled);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_consumer(uint32_t state[34],const uint32_t args[4]) {
    union { uint32_t u; float f; } dt={args[3]};
    if (args[2]>1) return 0;
    return scene_consume_result(state,args[0],args[1],(int)args[2],dt.f);
}

/* Fixture layout: at most 32 sparse rows of address plus eight guest words.
   The same bridge can replay paused leaf paths without bundling guest data. */
typedef struct {
    uint32_t count;
    uint32_t rows[32][9];
} Nodes;

static int load(void *state, uint32_t address, unsigned width, uint32_t *value) {
    const Nodes *nodes = state;
    if ((width!=2 && width!=4) || (address & (width-1)) || nodes->count > 32) return 0;
    for (unsigned i=0; i<nodes->count; ++i) {
        uint32_t base = nodes->rows[i][0];
        if (address >= base && address-base < 32) {
            *value = nodes->rows[i][1+(address-base)/4];
            if (width==2) *value=(*value >> (8*(address&2))) & 65535;
            return 1;
        }
    }
    return 0;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_leaf(Nodes *nodes, const float *point, uint32_t *budget, uint32_t *leaf) {
    UpdateBus bus = {.state=nodes, .load=load};
    return geometry_start_leaf(&bus,nodes->rows[0][0],point,budget,leaf);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_segment_leaf(Nodes *nodes,const float *packet,uint32_t *budget,uint32_t *out) {
    UpdateBus bus={.state=nodes,.load=load};
    float point[3];
    uint32_t leaf;
    int status=geometry_segment_leaf(&bus,nodes->rows[0][0],packet,packet+3,
                                     packet[6],budget,&leaf,point);
    if (status==1) {
        for (unsigned i=0;i<3;i++) {
            union {float f; uint32_t u;} value={point[i]};
            out[i]=value.u;
        }
        out[3]=leaf;
    }
    return status;
}

static int traversal_finite(float x) {
    return x >= -FLT_MAX && x <= FLT_MAX;
}

static int valid_rows(const Nodes *nodes) {
    if (nodes->count>32) return 0;
    for (unsigned i=0; i<nodes->count; ++i) {
        uint32_t base=nodes->rows[i][0];
        if (!base || (base&3) || base>UINT32_MAX-31) return 0;
        for (unsigned j=0; j<i; ++j) {
            uint32_t other=nodes->rows[j][0];
            if ((base>other ? base-other : other-base)<32) return 0;
        }
    }
    return 1;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_candidate(Nodes *nodes, const uint32_t *args, const float *segment) {
    if (!nodes || !args || !segment || (((uintptr_t)nodes | (uintptr_t)args |
        (uintptr_t)segment) & 3) || !valid_rows(nodes)) return -1;
    UpdateBus bus={.state=nodes,.load=load};
    return scene_accept_object(&bus,args,segment);
}

/* 002ACE90..B8. The result is the retained hit flag at exit. A continuing
   walk publishes the next (previous,current) pair and has no hit yet. */
#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_walk_decision(const uint32_t *args, uint32_t *next) {
    if (!args || !next || (((uintptr_t)args|(uintptr_t)next)&3)) return -1;
    uint32_t previous=args[0], current=args[1], candidate=args[2], flag=args[3];
    if (!current || flag>1 || ((previous|current|candidate)&3) ||
        previous>0x2000000-32 || current>0x2000000-32 || candidate>0x2000000-32) return -1;
    if (candidate==current) return 0;
    if (!candidate) return (int)flag;
    if (candidate==previous) return 0;
    next[0]=current;
    next[1]=candidate;
    return 0;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_traversal(Nodes *nodes, const float *args, uint32_t *budget, uint32_t *out) {
    if (!nodes || !args || !budget || !out ||
        (((uintptr_t)nodes | (uintptr_t)args | (uintptr_t)budget | (uintptr_t)out) & 3))
        return -1;
    for (unsigned i=0; i<4; ++i)
        if (budget==out+i) return -1;
    if (!*budget || nodes->count<2 || !valid_rows(nodes) || !traversal_finite(args[9]))
        return -1;

    UpdateBus bus={.state=nodes,.load=load};
    return geometry_advance_leaf(&bus,nodes->rows[0][0],nodes->rows[1][0],args,budget,out);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_leaf_entries(Nodes *nodes, const float *segment, uint32_t *out) {
    UpdateBus bus = {.state=nodes, .load=load};
    uint16_t indices[16], count=0;
    int status=geometry_leaf_entries(&bus,nodes->rows[0][0],segment,
                                     segment+3,indices,16,&count);
    out[0]=(uint32_t)status;
    if (status==1) {
        out[1]=count;
        for (unsigned i=0; i<count; ++i) out[2+i]=indices[i];
    }
    return status;
}

static int cap_load(void *state, uint32_t address, unsigned width, uint32_t *value) {
    (void)state;
    if (width==4 && address==0x1018) { *value=0; return 1; }
    if (width==4 && address==0x101c) { *value=0x2000; return 1; }
    if (width==4 && address>=0x2000 && address<0x2018) {
        *value=(address<0x200c) ? 0xbf800000u : 0x3f800000u;
        return 1;
    }
    if (width==2 && address==0x2018) { *value=4097; return 1; }
    return 0;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_leaf_entries_cap(uint32_t *out) {
    UpdateBus bus;
    bus.state=out;
    bus.load=cap_load;
    uint16_t indices[4097], count=0;
    const float segment[6] = {-0.5f,-0.5f,-0.5f,0.5f,0.5f,0.5f};
    int status=geometry_leaf_entries(&bus,0x1000,segment,segment+3,
                                     indices,4097,&count);
    out[0]=(uint32_t)status;
    return status;
}

static int fail_index_load(void *state, uint32_t address, unsigned width, uint32_t *value) {
    (void)state;
    if (width==4 && address==0x1018) { *value=0; return 1; }
    if (width==4 && address==0x101c) { *value=0x2000; return 1; }
    if (width==4 && address>=0x2000 && address<0x2018) {
        *value=(address<0x200c) ? 0xbf800000u : 0x3f800000u;
        return 1;
    }
    if (width==2 && address==0x2018) { *value=2; return 1; }
    if (width==2 && address==0x201a) { *value=123; return 1; }
    return 0;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_leaf_entries_read_failure(uint32_t *out) {
    UpdateBus bus;
    bus.state=out;
    bus.load=fail_index_load;
    uint16_t indices[2]={0xdead,0xbeef}, count=0xcafe;
    const float segment[6] = {-0.5f,-0.5f,-0.5f,0.5f,0.5f,0.5f};
    int status=geometry_leaf_entries(&bus,0x1000,segment,segment+3,
                                     indices,2,&count);
    out[0]=(uint32_t)status;
    out[1]=count;
    out[2]=indices[0];
    out[3]=indices[1];
    return status;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_leaf_entries_alias(uint32_t *out) {
    UpdateBus bus;
    bus.state=out;
    bus.load=cap_load;
    uint16_t storage[4]={0};
    const float segment[6] = {-0.5f,-0.5f,-0.5f,0.5f,0.5f,0.5f};
    int exact=geometry_leaf_entries(&bus,0x1000,segment,segment+3,
                                    storage,4,storage);
    int partial=geometry_leaf_entries(&bus,0x1000,segment,segment+3,
                                      storage,4,storage+1);
    out[0]=(uint32_t)exact;
    out[1]=(uint32_t)partial;
    return exact==-1 && partial==-1 ? 0 : -1;
}

static int nonleaf_bad_table_load(void *state, uint32_t address, unsigned width,
                                  uint32_t *value) {
    (void)state;
    if (width==4 && address==0x1018) {
        *value=0x3000;
        return 1;
    }
    return 0;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_leaf_entries_nonleaf_bad_table(uint32_t *out) {
    UpdateBus bus;
    bus.state=out;
    bus.load=nonleaf_bad_table_load;
    uint16_t indices[2]={0xdead,0xbeef}, count=0xcafe;
    const float segment[6] = {-0.5f,-0.5f,-0.5f,0.5f,0.5f,0.5f};
    int status=geometry_leaf_entries(&bus,0x1000,segment,segment+3,
                                     indices,2,&count);
    out[0]=(uint32_t)status;
    out[1]=count;
    out[2]=indices[0];
    out[3]=indices[1];
    return status;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_entry(const float *in, GeometryEntry *out) {
    return geometry_outside_entry(in,in+3,in+6,in+9,out);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_box(const float *in, GeometryBoxHit *out) {
    return geometry_segment_box(in,in+3,in+6,in+9,out);
}

/* All arguments passed via memory for a shared Windows/AArch64 test ABI. */
typedef struct {
    float start[3], end[3], vector[3], limit, scalar, fraction;
    uint32_t code;
} Face;

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_face(const Face *in, GeometryResult *out) {
    return geometry_face_result(in->start,in->end,in->vector,in->limit,in->code,
                                in->scalar,in->fraction,out);
}

typedef struct {
    Nodes nodes;
    uint32_t codes[2], calls, addresses[6];
} Indexed;

static int triangle(void *state, const float a[3], const float b[3],
                    const float n[3], const float v[3][3], float *scalar, float *t) {
    Indexed *in=state;
    if (in->calls>=2 || a[0]!=1 || b[2]!=-8 || n[1]!=1) return -1;
    for (unsigned i=0;i<3;i++) {
        if (v[i][0]<0 || v[i][0]>65535 || v[i][1]!=2 || v[i][2]!=-3) return -1;
        in->addresses[3*in->calls+i]=(uint32_t)v[i][0];
    }
    *scalar=in->calls ? -0.5f : -0.75f;
    *t=in->calls ? 0.5f : 0.25f;
    return (int)in->codes[in->calls++];
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_indexed(Indexed *in, GeometryResult *out) {
    UpdateBus bus={.state=in,.load=load};
    const float a[]={1,-2,4}, b[]={5,6,-8};
    return geometry_indexed_face(&bus,0x1000,0x2000,5,a,b,0.5f,triangle,out);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_indexed_vector(Nodes *nodes, GeometryResult *out) {
    UpdateBus bus={.state=nodes,.load=load};
    const float start[]={0.2f,1.0f,-0.2f};
    const float end[]={0.2f,-3.0f,-0.2f};
    return geometry_indexed_face_vector(&bus,0x1000,0x2000,4,
                                        start,end,1.0f,out);
}

typedef struct {
    uint32_t mode, calls, posts;
    uint32_t objects[16], slots[16], sources[16];
} BroadphaseFixture;

static int broad_descriptor(void *state, uint32_t manager, uint32_t group,
                            uint16_t heads[5]) {
    BroadphaseFixture *in=state;
    (void)manager;
    for (unsigned i=0; i<5; ++i) heads[i]=UINT16_MAX;
    if (group>1 || in->mode==2) return 0;
    heads[0]=(uint16_t)(group ? 5 : 0);
    if (!group) {
        heads[1]=1; heads[2]=2; heads[3]=3; heads[4]=4;
    }
    return 1;
}

static int broad_visit(void *state, uint32_t manager, BroadphaseSource source,
                       uint16_t index, uint32_t *object, uint16_t *next,
                       uint16_t *quantized) {
    BroadphaseFixture *in=state;
    (void)manager;
    if (in->calls>=16) return 0;
    in->sources[in->calls]=(uint32_t)source;
    in->objects[in->calls]=0x1000u+(uint32_t)source*0x100u+
                           (index==5 ? 0x500u : 0);
    *object=in->objects[in->calls];
    *quantized=(uint16_t)(index+(uint16_t)source);
    *next=(in->mode==1 && source==BROADPHASE_RECORD_HEAD0) ? index :
          UINT16_MAX;
    ++in->calls;
    return 1;
}

static int broad_predicate(void *state, uint32_t manager, uint32_t object) {
    (void)manager;
    return ((BroadphaseFixture *)state)->mode==3 || object!=0x1200;
}

static int broad_post(void *state, uint32_t manager, uint32_t object,
                      uint32_t slot, uint16_t quantized) {
    BroadphaseFixture *in=state;
    (void)manager; (void)object; (void)quantized;
    if (in->posts>=16) return 0;
    in->slots[in->posts++]=slot;
    return 1;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_broadphase(BroadphaseFixture *in, uint32_t *out) {
    UpdateBus bus={.state=in};
    BroadphaseHooks hooks;
    hooks.descriptor=broad_descriptor;
    hooks.visit=broad_visit;
    hooks.predicate=broad_predicate;
    hooks.post=broad_post;
    uint32_t budget=in->mode==1 ? 2 : 16, visited=0;
    uint32_t mask=in->mode==2 ? 0x10 : 0x0f;
    int status=geometry_broadphase(&bus,0x7000,2,mask,&budget,&hooks,&visited);
    out[0]=(uint32_t)status; out[1]=visited;
    out[2]=in->calls; out[3]=in->posts;
    for (unsigned i=0; i<6; ++i) out[4+i]=in->sources[i];
    for (unsigned i=0; i<6; ++i) out[10+i]=in->slots[i];
    return status;
}

/* One 002ACE54 iteration: endpoint inclusion, optional walker, branch policy.
   The caller owns the remaining traversal budget across iterations. */
typedef struct {
    float walk[10], end[3];
    uint32_t previous, retained;
} WalkStep;

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_walk_step(Nodes *nodes, const WalkStep *step, uint32_t *budget, uint32_t *next) {
    if (!nodes || !step || !budget || !next ||
        (((uintptr_t)nodes|(uintptr_t)step|(uintptr_t)budget|(uintptr_t)next)&3) ||
        nodes->count<2 || !valid_rows(nodes) || !*budget ||
        next==budget || next+1==budget || nodes->rows[1][7]) return -1;
    UpdateBus bus={.state=nodes,.load=load};
    uint32_t current=nodes->rows[1][0],leaf,walk[4],candidate=0;
    int inside=geometry_start_leaf(&bus,current,step->end,budget,&leaf);
    if (inside<0) return -1;
    if (!inside) {
        int status=probe_traversal(nodes,step->walk,budget,walk);
        if (status<0) return -1;
        if (status) candidate=walk[3];
    }
    uint32_t args[4]={step->previous,current,candidate,step->retained};
    return probe_walk_decision(args,next);
}

/* Fixture-only replay: input rows are decoded from paused RAM. */
typedef struct {
    uint32_t groups, mask, budget, sources, capacity[4];
    uint16_t heads[75][5], padding;
    struct {
        uint32_t channel, index, next, object, accepted;
    } row[128];
} ListInput;

typedef struct {
    uint32_t base[4], capacity[4], exclude, mask1, mask2;
    float segment[6];
    struct {
        uint32_t address, body[16], holder[8], shape[8];
    } source[128];
} ListGeometry;

typedef struct {
    const ListInput *in;
    const ListGeometry *geometry;
    uint32_t active;
    uint16_t count[4], indices[4][128];
} ListState;

static int list_descriptor(void *state, uint32_t manager, uint32_t group, uint16_t heads[5]) {
    const ListInput *in=((ListState *)state)->in;
    (void)manager;
    if (group>=in->groups) return 0;
    for (unsigned i=0; i<5; ++i) heads[i]=in->heads[group][i];
    return 1;
}

static int list_visit(void *state, uint32_t manager, BroadphaseSource source, uint16_t index,
                      uint32_t *object, uint16_t *next, uint16_t *quantized) {
    ListState *s=state;
    const ListInput *in=s->in;
    (void)manager;
    unsigned channel=source<2 ? 0 : (unsigned)source-1;
    unsigned found=in->sources;
    for (unsigned i=0; i<in->sources; ++i) {
        if (in->row[i].channel!=channel || in->row[i].index!=index) continue;
        if (found!=in->sources || in->row[i].next>UINT16_MAX) return 0;
        found=i;
    }
    if (found==in->sources) return 0;
    if (s->geometry) {
        const ListGeometry *g=s->geometry;
        uint32_t stride=channel==0 ? 704 : 12;
        uint32_t base=g->base[channel], capacity=g->capacity[channel];
        if (!base || (base&3) || capacity>UINT16_MAX || index>=capacity ||
            (uint64_t)base+capacity*stride>0x2000000u ||
            base+index*stride!=g->source[found].address ||
            (in->row[found].next!=UINT16_MAX && in->row[found].next>=capacity))
            return 0;
    }
    s->active=found;
    *object=in->row[found].object;
    *next=(uint16_t)in->row[found].next;
    *quantized=index;
    return 1;
}

static int list_predicate(void *state, uint32_t manager, uint32_t object) {
    ListState *s=state;
    (void)manager;
    if (s->geometry) {
        const ListGeometry *g=s->geometry;
        unsigned i=s->active;
        if (object==g->exclude) return 0;
        const uint32_t *body=g->source[i].body, *holder=g->source[i].holder;
        if (!object || object>0x2000000-64 || !body[1] || body[1]>0x2000000-32)
            return -1;
        Nodes nodes;
        nodes.count=3;
        nodes.rows[0][0]=object;
        nodes.rows[1][0]=object+32;
        nodes.rows[2][0]=body[1];
        /* A rejected mask never dereferences the shape. Leave unavailable
           shapes unmapped so only a surviving candidate fails its read. */
        if (holder[3] && holder[3]<=0x2000000-64) {
            nodes.rows[3][0]=holder[3]+32;
            nodes.count=4;
        }
        for (unsigned j=0; j<8; ++j) {
            nodes.rows[0][1+j]=body[j];
            nodes.rows[1][1+j]=body[8+j];
            nodes.rows[2][1+j]=holder[j];
            nodes.rows[3][1+j]=g->source[i].shape[j];
        }
        uint32_t args[4]={object,g->exclude,g->mask1,g->mask2};
        return probe_candidate(&nodes,args,g->segment);
    }
    uint32_t result=s->in->row[s->active].accepted;
    return result<=1 ? (int)result : -1;
}

static int list_post(void *state, uint32_t manager, uint32_t object, uint32_t slot, uint16_t index) {
    ListState *s=state;
    (void)manager; (void)object;
    unsigned c=s->in->row[s->active].channel;
    if (c>=4 || slot!=0xa8+4*c || s->count[c]>=s->in->capacity[c]) return 0;
    s->indices[c][s->count[c]++]=index;
    return 1;
}

static int collect_lists(const ListInput *in, const ListGeometry *geometry, uint16_t *out) {
    if (!in || !out || ((uintptr_t)in&3) || ((uintptr_t)out&1) ||
        in->groups>75 || in->sources>128 || in->budget>512) return -1;
    for (unsigned i=0; i<4; ++i) if (in->capacity[i]>128) return -1;
    ListState s;
    s.in=in;
    s.geometry=geometry;
    for (unsigned i=0; i<4; ++i) s.count[i]=0;
    UpdateBus bus={.state=&s};
    BroadphaseHooks hooks;
    hooks.descriptor=list_descriptor;
    hooks.visit=list_visit;
    hooks.predicate=list_predicate;
    hooks.post=list_post;
    uint32_t budget=in->budget, visited;
    if (geometry_broadphase(&bus,1,in->groups,in->mask,&budget,&hooks,&visited)!=1)
        return -1;
    unsigned total=0;
    for (unsigned c=0; c<4; ++c) {
        total+=s.count[c];
        out[c]=s.count[c];
        for (unsigned i=0; i<s.count[c]; ++i) out[4+128*c+i]=s.indices[c][i];
    }
    out[516]=(uint16_t)total;
    return total!=0;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_lists(const ListInput *in, uint16_t *out) {
    return collect_lists(in,0,out);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_joined(const ListInput *in, uint16_t *out, const ListGeometry *geometry) {
    if (!geometry || ((uintptr_t)geometry&3)) return -1;
    for (unsigned i=0; i<6; ++i)
        if (!traversal_finite(geometry->segment[i])) return -1;
    return collect_lists(in,geometry,out);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_groups(const SceneGrid *in, uint32_t *out) {
    return scene_grid_groups(in,out);
}

/* Sparse EE snapshot: ascending aligned words with one validity bit per byte.
   No host pointers or precomputed predicate decisions cross the fixture ABI. */
typedef struct {
    uint32_t count;
    struct { uint32_t address, value, valid; } cell[4095];
} Sparse;

typedef struct {
    const Sparse *ram;
    uint32_t rows[75], table, size, args[4], capacity[4];
    SceneGrid grid;
    uint16_t counts[4], indices[4][128];
} Snapshot;

static int snapshot_load(void *state, uint32_t addr, unsigned width, uint32_t *value) {
    const Sparse *ram=((Snapshot *)state)->ram;
    if ((width!=2 && width!=4) || (addr&(width-1)) || addr>=0x2000000u) return 0;
    uint32_t key=addr&~3u, lo=0, hi=ram->count;
    while (lo<hi) {
        uint32_t mid=lo+(hi-lo)/2;
        if (ram->cell[mid].address<key) lo=mid+1;
        else hi=mid;
    }
    unsigned valid=width==4 ? 15 : 3u<<(addr&2);
    if (lo==ram->count || ram->cell[lo].address!=key ||
        (ram->cell[lo].valid&valid)!=valid) return 0;
    *value=ram->cell[lo].value>>(8*(addr&2));
    if (width==2) *value&=65535;
    return 1;
}

static int snapshot_group(void *state, uint32_t m, uint32_t g, uint16_t heads[5]) {
    Snapshot *s=state;
    (void)m;
    if (g>=75 || s->rows[g]>=s->size) return 0;
    for (unsigned i=0;i<5;i++) {
        uint32_t h;
        if (!snapshot_load(s,s->table+10*s->rows[g]+2*i,2,&h)) return 0;
        heads[i]=(uint16_t)h;
    }
    return 1;
}

typedef struct {
    uint32_t receiver, leaf, index, face_count, vertex_count;
    float segment[6],limit;
} MeshProbe;

static int selected_face(const UpdateBus *bus, const MeshProbe *p, GeometryResult *out) {
    uint16_t ids[128],count;
    int status=geometry_leaf_entries(bus,p->leaf,p->segment,p->segment+3,ids,128,&count);
    if (status!=1) return status;
    for (unsigned i=0;i<count;i++) {
        if (ids[i]!=p->index) continue;
        return geometry_mesh_face(bus,p->receiver,p->index,p->face_count,p->vertex_count,
                                  p->segment,p->segment+3,p->limit,out);
    }
    return -1;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_mesh_face(const MeshProbe *p, GeometryResult *out, const Sparse *ram) {
    if (!p || !ram || !out || ram->count>2047) return -1;
    Snapshot s;
    s.ram=ram;
    UpdateBus bus={.state=&s,.load=snapshot_load};
    return selected_face(&bus,p,out);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_mesh_walk(const MeshWalk *p,MeshTrace *out,const Sparse *ram) {
    if (!p || !ram || !out || ram->count>2047) return -1;
    Snapshot s;
    s.ram=ram;
    UpdateBus bus={.state=&s,.load=snapshot_load};
    MeshWalk request=*p;
    return geometry_walk_mesh(&bus,&request,out,0);
}

typedef struct {
    MeshWalk request;
    uint32_t object, source26, source29;
} MeshPublication;

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_mesh_publish(const MeshPublication *p,uint32_t *output,const Sparse *ram) {
    if (!p || !output || p->source26>65535 || p->source29>255) return -1;
    MeshTrace trace;
    int status=probe_mesh_walk(&p->request,&trace,ram);
    if (status!=1) return status;
    return scene_pack_mesh(output,p->object,&trace.hit,trace.index,
                           (uint16_t)p->source26,(uint8_t)p->source29);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_pose_product(float *owner,const float *scratch) {
    return owner_pose_compose(owner,scratch,owner);
}

static int snapshot_visit(void *state, uint32_t m, BroadphaseSource source, uint16_t index,
                          uint32_t *object, uint16_t *next, uint16_t *quantized) {
    static const unsigned field[]={52,68,84,32}, cap[]={36,56,72,18};
    unsigned c=source<2 ? 0 : (unsigned)source-1;
    uint32_t base,n,link,v,stride=c ? 12 : 704;
    if (c>=4 || !snapshot_load(state,m+field[c],4,&base) || !base || (base&3) ||
        !snapshot_load(state,m+cap[c],2,&n) || index>=n ||
        (uint64_t)base+n*stride>0x2000000u) return 0;
    uint32_t addr=base+index*stride;
    if (!snapshot_load(state,addr,2,&v) || (v!=UINT16_MAX && v>=n)) return 0;
    *next=(uint16_t)v;
    *quantized=index;
    if (c) return snapshot_load(state,addr+8,4,object);
    return snapshot_load(state,addr+20,4,&link) && link && snapshot_load(state,link,4,object);
}

static int snapshot_predicate(void *state, uint32_t m, uint32_t object) {
    Snapshot *s=state;
    (void)m;
    UpdateBus bus={.state=s,.load=snapshot_load};
    s->args[0]=object;
    return scene_accept_object(&bus,s->args,s->grid.segment);
}

static int snapshot_post(void *state, uint32_t m, uint32_t object, uint32_t slot, uint16_t index) {
    Snapshot *s=state;
    (void)m; (void)object;
    unsigned c=(slot-0xa8)/4;
    if (c>=4 || (slot&3) || s->counts[c]>=s->capacity[c]) return 0;
    s->indices[c][s->counts[c]++]=index;
    return 1;
}

static int build_lists(const uint32_t *query, uint16_t *out, const Sparse *ram,
                       uint32_t *remaining) {
    static const unsigned limits[]={0x2a,0x3c,0x4c,0x16};
    if (!query || !out || !ram || (((uintptr_t)query|(uintptr_t)ram)&3) ||
        ((uintptr_t)out&1) || ram->count>4095) return -1;
    for (unsigned i=0;i<ram->count;i++)
        if ((ram->cell[i].address&3) || ram->cell[i].address>=0x2000000 ||
            (i && ram->cell[i].address<=ram->cell[i-1].address) ||
            !ram->cell[i].valid || ram->cell[i].valid>15) return -1;
    Snapshot s;
    s.ram=ram;
    uint32_t m=query[0],budget=query[5],visited,table;
    if (!m || m>0x2000000-0xe4 || budget>512 ||
        !snapshot_load(&s,m+0x84,4,&table) || table!=0x5071c8 ||
        !snapshot_load(&s,m+0xdc,2,&s.size) ||
        !snapshot_load(&s,m+0xe0,4,&s.table) || !s.table || (s.table&1) ||
        (uint64_t)s.table+10*s.size>0x2000000) return -1;
    for (unsigned i=0;i<4;i++) {
        uint32_t b;
        if (!snapshot_load(&s,m+0xc8+2*i,2,&b) ||
            !snapshot_load(&s,m+limits[i],2,&s.capacity[i]) || s.capacity[i]>128) return -1;
        s.grid.bounds[i]=(int16_t)b;
        s.counts[i]=0;
    }
    union {uint32_t u; float f;} v;
    if (!snapshot_load(&s,m+0xd4,4,&v.u)) return -1;
    s.grid.scale=v.f;
    if (!snapshot_load(&s,m+0xd8,4,&v.u)) return -1;
    s.grid.margin=v.f;
    for (unsigned i=1;i<4;i++) s.args[i]=query[i];
    for (unsigned i=0;i<6;i++) {
        v.u=query[6+i];
        if (!traversal_finite(v.f)) return -1;
        s.grid.segment[i]=v.f;
    }
    int n=probe_groups(&s.grid,s.rows);
    if (n<1) return -1;
    UpdateBus bus={.state=&s};
    BroadphaseHooks hooks;
    hooks.descriptor=snapshot_group;
    hooks.visit=snapshot_visit;
    hooks.predicate=snapshot_predicate;
    hooks.post=snapshot_post;
    if (geometry_broadphase(&bus,m,(unsigned)n,query[4],&budget,&hooks,&visited)!=1) return -1;
    unsigned total=0;
    for (unsigned c=0;c<4;c++) {
        out[c]=s.counts[c];
        total+=s.counts[c];
        for (unsigned i=0;i<s.counts[c];i++) out[4+128*c+i]=s.indices[c][i];
    }
    out[516]=(uint16_t)total;
    if (remaining) *remaining=budget;
    return total!=0;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_bus_lists(const uint32_t *query, uint16_t *out, const Sparse *ram) {
    return build_lists(query,out,ram,0);
}

/* Fixture-only query. Capture every narrow call; scripted fractions test
   notification order and narrowing without attributing hits to live play. */
enum { TRACE_MAX=16, OUTPUT_ADDR=0x2000000 };
typedef struct {
    Snapshot source;
    SceneLists lists;
    SceneCursor cursor;
    UpdateBus bus;
    uint32_t request[12], budget, resets, output[11], hit_mode;
    uint32_t counts[TRACE_MAX][3];
    uint32_t calls, notifications, trace[TRACE_MAX][11];
} QueryFixture;

static int query_load(void *state,uint32_t addr,unsigned width,uint32_t *value) {
    QueryFixture *q=state;
    if (addr>=OUTPUT_ADDR && addr<OUTPUT_ADDR+44 && width==4 && !(addr&3)) {
        *value=q->output[(addr-OUTPUT_ADDR)/4];
        return 1;
    }
    return snapshot_load(&q->source,addr,width,value);
}

static int query_word(void *state,uint32_t addr,uint32_t value) {
    QueryFixture *q=state;
    if (addr<OUTPUT_ADDR || addr>=OUTPUT_ADDR+44 || (addr&3)) return 0;
    q->output[(addr-OUTPUT_ADDR)/4]=value;
    return 1;
}

static int query_clear(void *state,uint32_t addr,unsigned width,uint32_t value) {
    static const unsigned offsets[]={0x4e,0x3e,0x2c,0x18};
    QueryFixture *q=state;
    if (width!=2 || value || q->resets>=4 || addr!=q->request[0]+offsets[q->resets]) return 0;
    q->resets++;
    return 1;
}

static int query_prepare(void *state,uint32_t manager,const float *start,const float *end) {
    QueryFixture *q=state;
    if (manager!=q->request[0] || q->resets!=4) return 0;
    for (unsigned i=0;i<6;i++) {
        union {float f; uint32_t u;} x={i<3 ? start[i] : end[i-3]};
        q->request[6+i]=x.u;
    }
    uint16_t packet[517];
    if (build_lists(q->request,packet,q->source.ram,&q->budget)<0) return 0;
    for (unsigned c=0;c<4;c++) {
        q->lists.count[c]=packet[c];
        for (unsigned j=0;j<packet[c];j++) q->lists.indices[c][j]=packet[4+128*c+j];
    }
    return 1;
}

static int query_next(void *state,uint32_t m,uint32_t mask,uint32_t *budget,SceneCandidate *out) {
    QueryFixture *q=state;
    if (budget!=&q->budget) return -1;
    return scene_next_candidate(&q->bus,m,mask,&q->lists,&q->cursor,out);
}

static int query_narrow(void *state,uint32_t obj,uint32_t receiver,const float *start,
                        const float *end,float limit,GeometryResult *result) {
    QueryFixture *q=state;
    if (q->calls>=TRACE_MAX) return -1;
    uint32_t *row=q->trace[q->calls++];
    row[0]=obj; row[1]=receiver;
    union {float f; uint32_t u;} x={limit};
    row[2]=x.u;
    for (unsigned i=0;i<6;i++) {
        x.f=i<3 ? start[i] : end[i-3];
        row[3+i]=x.u;
    }
    row[9]=row[10]=UINT32_MAX;
    if (!q->hit_mode) return 0;
    if (q->hit_mode==2) {
        MeshTrace trace;
        uint32_t *counts=q->counts[q->calls-1];
        MeshWalk p={.receiver=receiver,.faces=1,.vertices=3,.budget=q->budget,
                    .limit=limit,.bias=0.125f};
        for (unsigned i=0;i<3;i++) {
            p.start[i]=start[i];
            p.end[i]=end[i];
        }
        int status=geometry_walk_mesh(&q->bus,&p,&trace,counts);
        q->budget=p.budget;
        if (status==1) *result=trace.hit;
        return status;
    }
    float t=q->calls==1 ? 0.75f : q->calls==2 ? 0.25f : 0.5f;
    if (t>limit) return 0;
    result->fraction=t;
    return 1;
}

static int query_publish(void *state,uint32_t addr,uint32_t obj,const GeometryResult *result) {
    QueryFixture *q=state;
    return scene_publish(&q->bus,addr,obj,result);
}

static int query_notify(void *state,uint32_t manager,uint32_t list,uint32_t index) {
    QueryFixture *q=state;
    if (!q->calls || manager!=q->request[0]) return 0;
    uint32_t *row=q->trace[q->calls-1];
    if (q->output[0]!=row[0]) return 0;
    row[9]=list; row[10]=index;
    q->notifications++;
    return 1;
}

static int query_post(void *state,uint32_t addr,uint32_t obj) {
    QueryFixture *q=state;
    return addr==OUTPUT_ADDR && obj==q->output[0] && q->notifications;
}

static int query_finish(void *state,uint32_t m) {
    return m==((QueryFixture *)state)->request[0];
}

static void record_visit(void *state,const SceneCandidate *candidate,uint32_t receiver,
                         const float local[6],float limit,const uint32_t counts[3],int accepted) {
    QueryFixture *q=state;
    unsigned n=q->calls++;
    if (n>=TRACE_MAX) return;
    uint32_t *row=q->trace[n];
    row[0]=candidate->object;
    row[1]=receiver;
    union {float f; uint32_t u;} x={limit};
    row[2]=x.u;
    for (unsigned i=0;i<6;i++) {
        x.f=local[i];
        row[3+i]=x.u;
    }
    row[9]=accepted ? candidate->list : UINT32_MAX;
    row[10]=accepted ? candidate->index : UINT32_MAX;
    q->notifications+=accepted;
    for (unsigned j=0;j<3;j++) q->counts[n][j]=counts[j];
}

static int bus_scene(const uint32_t *request,uint32_t *out,const Sparse *ram,int full) {
    if (!request || !out || !ram || (((uintptr_t)request|(uintptr_t)ram|(uintptr_t)out)&3)
        || (full ? request[12]!=3 : request[12]>2)) return -1;
    QueryFixture q;
    q.source.ram=ram;
    q.cursor=(SceneCursor){0,0};
    q.resets=q.calls=q.notifications=0;
    q.hit_mode=request[12];
    if (full) {
        if (request[13]>65535 || request[14]>255 || ram->count>4095) return -1;
        for (unsigned i=0;i<ram->count;i++)
            if ((ram->cell[i].address&3) || ram->cell[i].address>=0x2000000 ||
                (i && ram->cell[i].address<=ram->cell[i-1].address) ||
                !ram->cell[i].valid || ram->cell[i].valid>15) return -1;
        for (unsigned i=0;i<11;i++) q.output[i]=request[15+i];
    }
    q.budget=request[5];
    float segment[6];
    for (unsigned i=0;i<12;i++) q.request[i]=request[i];
    for (unsigned i=0;i<6;i++) {
        union {uint32_t u; float f;} x={request[6+i]};
        segment[i]=x.f;
    }
    q.bus.state=&q;
    q.bus.load=query_load;
    q.bus.store_word=query_word;
    q.bus.store_small=query_clear;
    q.bus.dispatch=0;
    SceneQueryHooks h;
    h.prepare=query_prepare;
    h.enumerate=query_next;
    h.narrow=query_narrow;
    h.publish=query_publish;
    h.notify=query_notify;
    h.post=query_post;
    h.finish=query_finish;
    int status;
    if (full) {
        SceneSource s={.bus={.state=&q.source,.load=snapshot_load},
                       .manager=request[0],.exclude=request[1],.flags={request[2],request[3]},
                       .mask=request[4],.source26=request[13],.source29=request[14],
                       .caller2a=request[25]>>16};
        status=scene_resolve(&s,segment,segment+3,&q.budget,q.output,record_visit,&q);
        if (q.calls>TRACE_MAX) return -1;
        if (status!=1) for (unsigned i=0;i<11;i++)
            if (q.output[i]!=request[15+i]) return -2;
    } else
        status=scene_query(&q.bus,request[0],request[4],segment,segment+3,
                           OUTPUT_ADDR,&q.budget,&h);
    if (status<0) return -1;
    out[0]=q.output[0]; out[1]=q.output[7]; out[2]=q.calls;
    out[3]=q.notifications; out[4]=q.budget;
    for (unsigned i=0;i<q.calls;i++)
        for (unsigned j=0;j<11;j++) out[5+i*11+j]=q.trace[i][j];
    if (full) {
        for (unsigned j=0;j<11;j++) out[181+j]=q.output[j];
        for (unsigned i=0;i<q.calls;i++)
            for (unsigned j=0;j<3;j++) out[192+3*i+j]=q.counts[i][j];
    }
    return status;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_bus_scene(const uint32_t *request,uint32_t *out,const Sparse *ram) {
    return bus_scene(request,out,ram,0);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_local_segment(const float pose[12],const float xyz[6],float local[6]) {
    return scene_local_segment(pose,xyz,xyz+3,local);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_capsule_side(const float args[9],GeometryResult *out) {
    return geometry_capsule_side(args,args[6],args[7],args[8],out);
}

/* Fixture only: follow the two recorded receiver tables, reject overrides,
   masks and offset children. Do not write to the snapshot. */
#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_nested(const uint32_t request[9],uint32_t output[11],const Sparse *ram) {
    if (!request || !output || !ram || ram->count>2047 || request[1]>64) return -1;
    for (unsigned i=0;i<ram->count;i++)
        if ((ram->cell[i].address&3) || ram->cell[i].address>=0x2000000 ||
            (i && ram->cell[i].address<=ram->cell[i-1].address) ||
            !ram->cell[i].valid || ram->cell[i].valid>15) return -1;
    Snapshot s;
    s.ram=ram;
    uint32_t obj=request[0],holder,outer,source,nested,array,count,table,v;
    union {uint32_t u; float f;} word;
    float world[6],local[6],pose[12],child_pose[12],segment[6],limit;
    uint32_t staged[11],winner=UINT32_MAX;
#define N_READ(base,off,dst) do { \
    if (!(base) || (base)>0x2000000u-4-(off) || \
        !snapshot_load(&s,(base)+(off),4,&(dst))) return -1; \
} while (0)
#define N_EXPECT(base,off,want) do { N_READ(base,off,v); if (v!=(want)) return -1; } while (0)
    N_READ(obj,4,holder);
    N_READ(holder,12,outer);
    N_EXPECT(outer,0,0x504ad8);
    N_EXPECT(0x504ad8u,0x58,0x21a980);
    N_READ(outer,0x50,source);
    N_EXPECT(source,0x14,0);
    N_READ(outer,0x5c,nested);
    N_EXPECT(nested,0,0x507360);
    N_EXPECT(0x507360u,0x58,0x2b4800);
    N_EXPECT(nested,0x58,0);
    N_READ(nested,0x50,count);
    N_READ(nested,0x54,array);
    if (count>64 || count>request[1]) return -1;
    for (unsigned i=0;i<12;i++) {
        N_READ(obj,16+4*i,word.u);
        pose[i]=word.f;
    }
    for (unsigned i=0;i<6;i++) {
        word.u=request[3+i];
        world[i]=word.f;
    }
    if (scene_local_segment(pose,world,world+3,local)!=1) return -1;
    word.u=request[2];
    limit=word.f;
    if (!traversal_finite(limit) || limit<0) return -1;
    for (unsigned i=0;i<11;i++) staged[i]=output[i];
    for (unsigned i=0;i<count;i++) {
        uint32_t child;
        N_READ(array,4*i,child);
        N_READ(child,0,table);
        if (table!=0x506b00) return -1;
        N_EXPECT(table,0x58,0x292ea0);
        N_READ(child,4,v);
        if (v&0xff0000) return -1;
        for (unsigned j=0;j<12;j++) {
            N_READ(outer,0x100+48*i+4*j,word.u);
            child_pose[j]=word.f;
        }
        if (scene_local_segment(child_pose,local,local+3,segment)!=1) return -1;
        N_READ(child,0x4c,word.u);
        float radius=word.f;
        N_READ(child,0x50,word.u);
        GeometryResult hit;
        int status=geometry_capsule_side(segment,radius,word.f,limit,&hit);
        if (status<0) return -1;
        if (status) {
            if (scene_pack_mesh(staged,obj,&hit,2,2,(uint8_t)i)!=1) return -1;
            limit=hit.fraction;
            winner=i;
        }
    }
    if (winner==UINT32_MAX) return 0;
    for (unsigned i=0;i<12;i++) {
        N_READ(outer,0x100+48*winner+4*i,word.u);
        child_pose[i]=word.f;
    }
#undef N_EXPECT
#undef N_READ
    if (scene_transform_result(staged,child_pose)!=1 ||
        scene_transform_result(staged,pose)!=1) return -1;
    for (unsigned i=0;i<11;i++) output[i]=staged[i];
    return 1;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_full_scene(const uint32_t *request,uint32_t *out,const Sparse *ram) {
    return bus_scene(request,out,ram,1);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_result_transform(uint32_t *output,const float *pose) {
    return scene_transform_result(output,pose);
}
