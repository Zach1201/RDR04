#include "../native/update.h"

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
    const float end[]={0.2f,-1.0f,-0.2f};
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
    (void)state; (void)manager;
    return object==0x1200 ? 0 : 1;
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
    for (unsigned i=0; i<5; ++i) out[10+i]=in->slots[i];
    return status;
}
