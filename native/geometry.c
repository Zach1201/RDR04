#include "update.h"
#include "face_float.h"
#include <float.h>
#include <stddef.h>

typedef union { uint32_t u; float f; } Scalar;

static int valid_float(float x) {
    return x >= -FLT_MAX && x <= FLT_MAX;
}

/* Finite EE scalar add/sub model for clipping and local transforms. Align the
   smaller operand with one guard bit before truncating the result. */
static float clip_add(float a,float b) {
    Scalar large={.f=a}, small={.f=b};
    unsigned x=(large.u>>23)&255, y=(small.u>>23)&255;
    if (x==255 || y==255) return face_chop((double)a+b);
    if (x<y) {
        large.f=b;
        small.f=a;
    }
    unsigned shift=x>y ? x-y : y-x;
    if (shift>=25) return large.f;
    if (shift>1) small.u &= UINT32_MAX << (shift-1);
    return face_chop((double)large.f+small.f);
}

/* 002B1D88: advance past one current-box face, then restart at the root. */
int geometry_advance_leaf(const UpdateBus *bus,uint32_t root,uint32_t current,
                          const float args[10],uint32_t *budget,uint32_t out[4]) {
    if (!bus || !bus->load || !args || !budget || !out ||
        (((uintptr_t)args | (uintptr_t)budget | (uintptr_t)out) & 3) ||
        !current || (current&3) || current>UINT32_MAX-31 ||
        !root || (root&3) || root>UINT32_MAX-31 || !*budget || !valid_float(args[9]))
        return -1;
    for (unsigned i=0;i<4;i++) if (budget==out+i) return -1;
    Scalar box[6], word;
    for (unsigned i=0;i<6;i++)
        if (!bus->load(bus->state,current+4*i,4,&box[i].u) || !valid_float(box[i].f))
            return -1;
    float bias=args[9]*0.5f, times[3], candidate[3];
    for (unsigned i=0;i<3;i++) {
        float delta=args[i], point=args[6+i];
        if (box[i].f>box[i+3].f || !valid_float(delta) || !valid_float(point)) return -1;
        if (delta==0.0f) {
            times[i]=2.0f;
            continue;
        }
        float distance=box[delta>0 ? i+3 : i].f-point;
        if (!valid_float(distance) || !valid_float(args[3+i])) return -1;
        times[i]=distance*args[3+i];
        if (!valid_float(times[i])) return -1;
    }
    /* Equal minima prefer Y, then Z, then X. */
    unsigned axis=times[2]<times[1] ? 2 : 1;
    if (times[0]<times[axis]) axis=0;
    for (unsigned i=0;i<3;i++) {
        volatile float step=times[axis]*args[i]; /* Separate mul.s and add.s. */
        if (!valid_float(step)) return -1;
        candidate[i]=args[6+i]+step;
        if (!valid_float(candidate[i])) return -1;
    }
    if (args[axis]>=0) candidate[axis]+=bias;
    else candidate[axis]-=bias;
    if (!valid_float(candidate[axis])) return -1;
    uint32_t leaf;
    int status=geometry_start_leaf(bus,root,candidate,budget,&leaf);
    if (status==1) {
        for (unsigned i=0;i<3;i++) {
            word.f=candidate[i];
            out[i]=word.u;
        }
        out[3]=leaf;
    }
    return status;
}

/* 002B1438 and 002B1CE0, including the clipped selector from 002ACBA4. */
static int descend_leaf(const UpdateBus *bus, uint32_t node, const float point[3],
                        uint32_t *budget, uint32_t *leaf, int clipped) {
    if (!bus || !bus->load || !point || !budget || !leaf || leaf == budget) return -1;
    for (unsigned i=0; i<3; ++i)
        if (!valid_float(point[i])) return -1;
    int root = 1;
    while (*budget) {
        if (!node || (node & 3) || node > UINT32_MAX-31) return -1;
        --*budget;
        Scalar box[6];
        for (unsigned i=0; i<6; ++i)
            if (!bus->load(bus->state,node+4*i,4,&box[i].u) || !valid_float(box[i].f))
                return -1;
        int outside = 0;
        for (unsigned i=0; i<3; ++i) {
            if (box[i].f > box[i+3].f) return -1;
            if (point[i] < box[i].f || box[i+3].f < point[i]) outside = 1;
        }
        /* Fail closed for inconsistent child bounds. */
        /* 002ACC3C calls 002B1CE0 directly with an outward-biased point.
           The bias can deliberately put the selector outside the root. */
        if (outside && !clipped) return root ? 0 : -1;
        uint32_t children;
        if (!bus->load(bus->state,node+0x18,4,&children)) return -1;
        if (!children) {
            *leaf = node;
            return 1;
        }
        if ((children & 3) || children > UINT32_MAX-255) return -1;
        unsigned index = 0;
        for (unsigned i=0; i<3; ++i) {
            float mid = (box[i].f + box[i+3].f)*0.5f;
            Scalar diff = {.f = mid-point[i]};
            if (!valid_float(diff.f)) return -1;
            index |= (diff.u >> 31) << i;
        }
        node = children + index*32;
        root = 0;
    }
    return -1;
}

int geometry_start_leaf(const UpdateBus *bus, uint32_t node, const float point[3],
                        uint32_t *budget, uint32_t *leaf) {
    return descend_leaf(bus,node,point,budget,leaf,0);
}

int geometry_segment_leaf(const UpdateBus *bus,uint32_t root,const float start[3],
                          const float end[3],float bias,uint32_t *budget,
                          uint32_t *leaf,float origin[3]) {
    if (!origin || !end || !valid_float(bias)) return -1;
    for (unsigned i=0;i<3;i++) if (!valid_float(end[i])) return -1;
    int status=geometry_start_leaf(bus,root,start,budget,leaf);
    if (status<0) return -1;
    if (status) {
        for (unsigned i=0;i<3;i++) origin[i]=start[i];
        return 1;
    }
    float bounds[6],selector[3];
    for (unsigned i=0;i<6;i++) {
        Scalar word;
        if (!bus->load(bus->state,root+4*i,4,&word.u)) return -1;
        bounds[i]=word.f;
    }
    GeometryEntry entry;
    status=geometry_outside_entry(bounds,bounds+3,start,end,&entry);
    if (status!=1) return status;
    for (unsigned i=0;i<3;i++)
        selector[i]=clip_add(entry.box.point[i],entry.direction[i]*(bias*0.5f));
    status=descend_leaf(bus,root,selector,budget,leaf,1);
    if (status==1)
        for (unsigned i=0;i<3;i++) origin[i]=entry.box.point[i];
    return status;
}

static int spans_overlap(const void *a, size_t a_size,
                         const void *b, size_t b_size) {
    uintptr_t ap=(uintptr_t)a, bp=(uintptr_t)b;
    if (!a_size || !b_size) return 0;
    return ap<=bp ? bp-ap<a_size : ap-bp<b_size;
}

int geometry_leaf_entries(const UpdateBus *bus, uint32_t node,
                          const float start[3], const float end[3],
                          uint16_t *out_indices, uint16_t capacity,
                          uint16_t *out_count) {
    uint32_t child, table, raw;
    float lower[3], upper[3];
    uint16_t count;
    uint16_t decoded[0x1000];
    if (!bus || !bus->load || !start || !end || !out_count ||
        (!out_indices && capacity) || !node || (node & 3) ||
        node > UINT32_MAX-0x1f)
        return -1;
    if (spans_overlap(out_indices,(size_t)capacity*sizeof(*out_indices),
                      out_count,sizeof(*out_count))) return -1;
    for (unsigned i=0; i<3; ++i)
        if (!valid_float(start[i]) || !valid_float(end[i])) return -1;
    if (!bus->load(bus->state,node+0x18,4,&child))
        return -1;
    if (child) return 0;
    if (!bus->load(bus->state,node+0x1c,4,&table))
        return -1;
    /* 002ACC90..002ACCA0: absent and zero-count tables skip all bounds. */
    if (!table) return 0;
    if ((table & 3) || table > UINT32_MAX-0x19) return -1;
    if (!bus->load(bus->state,table+0x18,2,&raw)) return -1;
    count=(uint16_t)raw;
    if (!count) return 0;
    if (!out_indices || count>capacity || count>0x1000 ||
        table > UINT32_MAX-(0x19+2u*(uint32_t)count)) return -1;
    for (unsigned i=0; i<3; ++i) {
        Scalar scalar;
        if (!bus->load(bus->state,table+4*i,4,&raw)) return -1;
        scalar.u=raw;
        lower[i]=scalar.f;
        if (!valid_float(lower[i])) return -1;
        if (!bus->load(bus->state,table+0xc+4*i,4,&raw)) return -1;
        scalar.u=raw;
        upper[i]=scalar.f;
        if (!valid_float(upper[i]) || lower[i]>upper[i]) return -1;
    }
    /* 002ACCC0..002ACD34: compare the endpoint envelope on each axis.
       Even disjoint slab intervals may still reach the face scan. */
    for (unsigned i=0; i<3; ++i)
        if ((start[i]<lower[i] && end[i]<lower[i]) ||
            (start[i]>upper[i] && end[i]>upper[i])) return 0;
    for (uint32_t i=0; i<count; ++i) {
        if (!bus->load(bus->state,table+0x1a+2*i,2,&raw)) return -1;
        decoded[i]=(uint16_t)raw;
    }
    for (uint32_t i=0; i<count; ++i) out_indices[i]=decoded[i];
    *out_count=count;
    return 1;
}

static int segment_box(const float lower[3], const float upper[3],
                       const float start[3], const float end[3],
                       GeometryBoxHit *out, float *direction) {
    float entry=0.0f, exit=1.0f, deltas[3];
    unsigned plane=3;
    if (!lower || !upper || !start || !end || !out) return -1;
    for (unsigned i=0; i<3; ++i) {
        float delta, inverse, a, b;
        if (!valid_float(lower[i]) || !valid_float(upper[i]) ||
            !valid_float(start[i]) || !valid_float(end[i]) ||
            lower[i]>upper[i]) return -1;
        /* Preserve the ordinary host segment-box API. Only the guest
           outside-entry adapter requests a plane direction. */
        deltas[i]=delta=direction ? clip_add(end[i],-start[i]) : end[i]-start[i];
        if (!valid_float(delta)) return -1;
        if (delta==0.0f) {
            if (start[i]<lower[i] || start[i]>upper[i]) return 0;
            continue;
        }
        /* 002B1760 uses div.s 1/delta followed by mul.s for both
           slab endpoints, rather than a direct divide. */
        inverse=1.0f/delta;
        if (direction) {
            a=face_chop((double)clip_add(lower[i],-start[i])*inverse);
            b=face_chop((double)clip_add(upper[i],-start[i])*inverse);
        } else {
            a=(lower[i]-start[i])*inverse;
            b=(upper[i]-start[i])*inverse;
        }
        if (!valid_float(a) || !valid_float(b)) return -1;
        if (a>b) {
            float swap=a;
            a=b;
            b=swap;
        }
        /* Strict updates preserve the first entering axis on a tie. */
        if (a>entry) {
            entry=a;
            plane=i;
        }
        if (b<exit) exit=b;
        if (!valid_float(entry) || !valid_float(exit)) return -1;
        if (entry>exit) return 0;
    }
    if (entry<0.0f) entry=0.0f;
    if (exit>1.0f) exit=1.0f;
    if (entry>exit) return 0;
    GeometryBoxHit result={entry,exit,{0,0,0}};
    for (unsigned i=0; i<3; ++i) {
        result.point[i]=direction ? clip_add(start[i],face_chop((double)deltas[i]*entry))
                                  : start[i]+deltas[i]*entry;
        if (!valid_float(result.point[i])) return -1;
    }
    if (direction) {
        if (plane==3) return 0;
        for (unsigned i=0;i<3;i++)
            direction[i]=i!=plane ? 0.0f : start[i]>end[i] ? 1.0f : -1.0f;
    }
    *out=result;
    return 1;
}

int geometry_segment_box(const float lower[3], const float upper[3],
                         const float start[3], const float end[3], GeometryBoxHit *out) {
    return segment_box(lower,upper,start,end,out,NULL);
}

int geometry_outside_entry(const float lower[3], const float upper[3],
                           const float start[3], const float end[3], GeometryEntry *out) {
    if (!out) return -1;
    GeometryEntry result;
    int status=segment_box(lower,upper,start,end,&result.box,result.direction);
    if (status==1) *out=result;
    return status;
}

int geometry_broadphase(const UpdateBus *bus, uint32_t manager,
                        uint32_t groups, uint32_t mask, uint32_t *budget,
                        const BroadphaseHooks *hooks, uint32_t *visited) {
    static const struct {
        uint32_t bit;
        unsigned head;
        uint32_t slot;
        BroadphaseSource source;
    } stages[] = {
        {0x02,0,0xA8,BROADPHASE_RECORD_HEAD0},
        {0x02,3,0xA8,BROADPHASE_RECORD_HEAD6},
        {0x04,1,0xAC,BROADPHASE_ARRAY_44},
        {0x08,2,0xB0,BROADPHASE_ARRAY_54},
        {0x01,4,0xB4,BROADPHASE_ARRAY_20}
    };
    uint32_t count=0;
    if (!bus || !bus->state || !budget || !visited || !hooks ||
        !hooks->descriptor || !hooks->visit || !hooks->predicate ||
        !hooks->post || groups>65535 || (mask & ~0x0fu))
        return -1;
    for (uint32_t group=0; group<groups; ++group) {
        uint16_t heads[5];
        if (hooks->descriptor(bus->state,manager,group,heads)!=1) return -1;
        for (unsigned stage=0; stage<sizeof(stages)/sizeof(stages[0]); ++stage) {
            uint16_t index;
            if (!(mask & stages[stage].bit)) continue;
            index=heads[stages[stage].head];
            while (index!=UINT16_MAX) {
                uint32_t object;
                uint16_t next, quantized;
                int status;
                if (!*budget) return -1;
                --*budget;
                status=hooks->visit(bus->state,manager,stages[stage].source,
                                    index,&object,&next,&quantized);
                if (status!=1 || !object || (object&3)) return -1;
                status=hooks->predicate(bus->state,manager,object);
                if (status<0 || status>1) return -1;
                if (status &&
                    hooks->post(bus->state,manager,object,stages[stage].slot,
                                quantized)!=1) return -1;
                if (count==UINT32_MAX) return -1;
                ++count;
                index=next;
            }
        }
    }
    *visited=count;
    return 1;
}

/* 001A28A4..001A295C after the final 0014D6E0 return. The vector
   routine itself and the possible second triangle are external. */
int geometry_face_result(const float start[3], const float end[3], const float face[3],
                         float limit, uint32_t code, float scalar, float t,
                         GeometryResult *out) {
    if (!out || !start || !end || !face || !valid_float(limit)) return -1;
    if (code) {
        switch (code) {
            case 1: case 2: case 3: case 5: case 9: case 10: return 0;
            default: return -1;
        }
    }
    if (!valid_float(t) || !valid_float(scalar) || t < 0 || t > 1) return -1;
    if (limit < t) return 0;
    GeometryResult result;
    for (unsigned i=0; i<3; ++i) {
        if (!valid_float(start[i]) || !valid_float(end[i]) || !valid_float(face[i])) return -1;
        float delta = face_chop((double)end[i] - start[i]);
        float step = face_chop((double)delta*t);
        result.point[i] = face_chop((double)start[i] + step);
        if (!valid_float(result.point[i])) return -1;
        result.vector[i] = face[i];
    }
    result.fraction = t;
    result.scalar = -scalar;
    result.flag = 1;
    *out = result;
    return 1;
}

/*
 * Host-side equivalent of the scalar part of 0014D6E0.  Keep this separate
 * from geometry_indexed_face: the latter deliberately accepts a scripted
 * callback so that unresolved guest geometry cannot silently become a host
 * guess.  This routine is suitable once a receiver has supplied a triangle.
 */
int geometry_segment_triangle(const float start[3], const float end[3],
                              const float triangle[3][3], float *scalar,
                              float *fraction) {
    float edge1[3], edge2[3], direction[3], p[3], q[3];
    float det, inv, u, v, t;
    if (!start || !end || !triangle || !scalar || !fraction) return 2;
    for (unsigned i=0; i<3; ++i) {
        if (!valid_float(start[i]) || !valid_float(end[i])) return 2;
        for (unsigned j=0; j<3; ++j)
            if (!valid_float(triangle[i][j])) return 2;
        direction[i]=end[i]-start[i];
        edge1[i]=triangle[1][i]-triangle[0][i];
        edge2[i]=triangle[2][i]-triangle[0][i];
        if (!valid_float(direction[i]) || !valid_float(edge1[i]) ||
            !valid_float(edge2[i])) return 2;
    }
    p[0]=direction[1]*edge2[2]-direction[2]*edge2[1];
    p[1]=direction[2]*edge2[0]-direction[0]*edge2[2];
    p[2]=direction[0]*edge2[1]-direction[1]*edge2[0];
    det=edge1[0]*p[0]+edge1[1]*p[1]+edge1[2]*p[2];
    if (!valid_float(det) || det==0) return 2;
    inv=1.0f/det;
    q[0]=start[0]-triangle[0][0];
    q[1]=start[1]-triangle[0][1];
    q[2]=start[2]-triangle[0][2];
    u=(q[0]*p[0]+q[1]*p[1]+q[2]*p[2])*inv;
    if (!valid_float(u) || u<0 || u>1) return 1;
    p[0]=q[1]*edge1[2]-q[2]*edge1[1];
    p[1]=q[2]*edge1[0]-q[0]*edge1[2];
    p[2]=q[0]*edge1[1]-q[1]*edge1[0];
    v=(direction[0]*p[0]+direction[1]*p[1]+direction[2]*p[2])*inv;
    if (!valid_float(v) || v<0 || u+v>1) return 1;
    t=(edge2[0]*p[0]+edge2[1]*p[1]+edge2[2]*p[2])*inv;
    if (!valid_float(t) || t<0 || t>1) return 1;
    *fraction=t;
    *scalar=-(edge1[0]*(edge2[1]*direction[2]-edge2[2]*direction[1]) +
              edge1[1]*(edge2[2]*direction[0]-edge2[0]*direction[2]) +
              edge1[2]*(edge2[0]*direction[1]-edge2[1]*direction[0]));
    return valid_float(*scalar) ? 0 : 2;
}

/* ---- 002BF168 ---------------------------------------------------------- */
#define SQ_READ(p,n,v) do { if (!bus->load(bus->state,(p),(n),&(v))) return -1; } while (0)
#define SQ_FLOAT(p,v) do { Scalar s_; \
    if (!bus->load(bus->state,(p),4,&s_.u) || !valid_float(s_.f)) return -1; \
    (v)=s_.f; } while (0)
#define SQ_STORE(p,v) do { if (!bus->store_word(bus->state,(p),(v))) return -1; } while (0)

static int scene_span(uint32_t p, uint32_t size) {
    return p && !(p&3) && p <= UINT32_MAX-(size-1);
}

int geometry_box_contains(const UpdateBus *bus, uint32_t node, const float point[3]) {
    float box[6];
    if (!bus || !bus->load || !point || !scene_span(node,32)) return -1;
    for (unsigned i=0;i<3;i++) if (!valid_float(point[i])) return -1;
    for (unsigned i=0;i<6;i++) {
        Scalar word;
        if (!bus->load(bus->state,node+4*i,4,&word.u) || !valid_float(word.f))
            return -1;
        box[i]=word.f;
    }
    for (unsigned i=0;i<3;i++) if (box[i]>box[i+3]) return -1;
    for (unsigned i=0;i<3;i++)
        if (point[i]<box[i] || box[i+3]<point[i]) return 0;
    return 1;
}

int geometry_next_child(const UpdateBus *bus, uint32_t root, uint32_t node,
                        const float delta[3], const float reciprocal[3],
                        const float point[3], float nudge, GeometryChildSelect select,
                        float exit_point[3], uint32_t *child) {
    float lower[3], upper[3], times[3], staged[3];
    unsigned axis;
    if (!bus || !bus->load || !delta || !reciprocal || !point || !select ||
        !exit_point || !child || !scene_span(node,32) || !scene_span(root,32))
        return -1;
    for (unsigned i=0;i<3;i++)
        if (!valid_float(delta[i]) || !valid_float(reciprocal[i]) ||
            !valid_float(point[i])) return -1;
    if (!valid_float(nudge)) return -1;
    for (unsigned i=0;i<3;i++) {
        Scalar lo, hi;
        if (!bus->load(bus->state,node+4*i,4,&lo.u) ||
            !bus->load(bus->state,node+12+4*i,4,&hi.u) ||
            !valid_float(lo.f) || !valid_float(hi.f) || lo.f>hi.f)
            return -1;
        lower[i]=lo.f;
        upper[i]=hi.f;
        if (delta[i]==0.0f) times[i]=2.0f;
        else times[i]=((delta[i]>0.0f ? upper[i] : lower[i])-point[i])*reciprocal[i];
        if (!valid_float(times[i])) return -1;
    }
    /* Equal minima prefer Y, then Z, then X. */
    axis=times[2]<times[1] ? 2 : 1;
    if (times[0]<times[axis]) axis=0;
    for (unsigned i=0;i<3;i++) {
        staged[i]=point[i]+times[axis]*delta[i];
        if (!valid_float(staged[i])) return -1;
    }
    staged[axis]=delta[axis]>=0.0f ? staged[axis]+nudge : staged[axis]-nudge;
    if (!valid_float(staged[axis])) return -1;
    int inside=geometry_box_contains(bus,root,staged);
    if (inside<0) return -1;
    if (!inside) {
        for (unsigned i=0;i<3;i++) exit_point[i]=staged[i];
        return 0;
    }
    uint32_t selected=0;
    if (!select(bus->state,root,staged,&selected)) return -1;
    for (unsigned i=0;i<3;i++) exit_point[i]=staged[i];
    *child=selected;
    return 1;
}

/* 002BF310/330/364: mask, count, then object fetch. The caller charges
   scene_query's candidate budget. At most four selectors are examined. */
int scene_next_candidate(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                         const SceneLists *lists, SceneCursor *cursor, SceneCandidate *out) {
    static const unsigned bases[]={0x20,0x34,0x44,0x54};
    static const unsigned capacities[]={0x12,0x24,0x38,0x48};
    if (!bus || !bus->load || !scene_span(manager,0x58) || !lists || !cursor || !out ||
        (mask&~15u) || cursor->selector>4 || (cursor->selector==4 && cursor->position) ||
        spans_overlap(cursor,sizeof *cursor,out,sizeof *out) ||
        spans_overlap(lists,sizeof *lists,cursor,sizeof *cursor) ||
        spans_overlap(lists,sizeof *lists,out,sizeof *out)) return -1;
    for (unsigned i=0;i<4;i++) if (lists->count[i]>128) return -1;
    unsigned j=cursor->position;
    for (unsigned sel=cursor->selector;sel<4;sel++,j=0) {
        unsigned channel=(sel+3)%4;
        if (j>lists->count[channel]) return -1;
        if (!(mask&(1u<<sel)) || j==lists->count[channel]) continue;
        uint32_t capacity,base,object,index=lists->indices[channel][j];
        unsigned stride=sel==1 ? 704 : 12;
        SQ_READ(manager+capacities[sel],2,capacity);
        SQ_READ(manager+bases[sel],4,base);
        if (capacity>UINT16_MAX || index>=capacity || !scene_span(base,capacity*stride))
            return -1;
        uint32_t row=base+stride*index;
        if (sel==1) {
            uint32_t link;
            SQ_READ(row+20,4,link);
            if (!scene_span(link,4)) return -1;
            SQ_READ(link,4,object);
        } else {
            SQ_READ(row+8,4,object);
        }
        if (!scene_span(object,64)) return -1;
        *out=(SceneCandidate){sel,j,object};
        *cursor=(SceneCursor){sel,j+1};
        return 1;
    }
    *cursor=(SceneCursor){4,0};
    return 0;
}

int geometry_indexed_face(const UpdateBus *bus, uint32_t face, uint32_t vertices,
                          uint32_t vertex_count, const float start[3], const float end[3],
                          float limit, TriangleTest test, GeometryResult *out) {
    float normal[3], triangle[3][3];
    if (!bus || !bus->load || !test || !out || !start || !end ||
        !valid_float(limit) || limit<0 || !scene_span(face,32) ||
        !vertex_count || vertex_count>65536 || !scene_span(vertices,12*vertex_count))
        return -1;
    for (unsigned i=0;i<3;i++) {
        if (!valid_float(start[i]) || !valid_float(end[i]) ||
            !valid_float(end[i]-start[i])) return -1;
        SQ_FLOAT(face+4*i,normal[i]);
    }
    /* 001A2844 tests ABC. Only high rejection codes reach the fourth
       index at 001A285C. Zero there means the face has no second triangle. */
    for (unsigned corner=0;corner<4;corner++) {
        uint32_t index;
        SQ_READ(face+0x10+2*corner,2,index);
        if (corner==3 && !index) return 0;
        if (index>=vertex_count) return -1;
        for (unsigned j=0;j<3;j++)
            SQ_FLOAT(vertices+12*index+4*j,triangle[corner<3 ? corner : 2][j]);
        if (corner<2) continue;
        float scalar=0, fraction=-1;
        int code=test(bus->state,start,end,normal,(const float (*)[3])triangle,
                      &scalar,&fraction);
        if (corner==2 && (code==5 || code==9 || code==10)) {
            for (unsigned j=0;j<3;j++) triangle[1][j]=triangle[2][j];
            continue;
        }
        return geometry_face_result(start,end,normal,limit,(uint32_t)code,scalar,fraction,out);
    }
    return -1;
}

static float scene_local(const float row[3], const float rel[3]) {
    float acc=row[0]*rel[0];
    acc=acc+row[1]*rel[1];
    return acc+row[2]*rel[2];
}

/* 002BF370..002BF518. Model each finite scalar product and accumulation
   separately. The input is already snapped by the query prologue. */
int scene_local_segment(const float pose[12],const float start[3],const float end[3],
                        float local[6]) {
    if (!pose || !start || !end || !local ||
        (((uintptr_t)pose|(uintptr_t)start|(uintptr_t)end|(uintptr_t)local)&3)) return -1;
    for (unsigned i=0;i<12;i++) if (!valid_float(pose[i])) return -1;
    float staged[6];
    for (unsigned n=0;n<2;n++) {
        const float *point=n ? end : start;
        float relative[3];
        for (unsigned i=0;i<3;i++) {
            relative[i]=clip_add(point[i],-pose[9+i]);
            if (!valid_float(relative[i])) return -1;
        }
        for (unsigned i=0;i<3;i++) {
            const float *row=pose+3*i;
            float acc=face_chop((double)row[0]*relative[0]);
            for (unsigned j=1;j<3;j++)
                acc=clip_add(acc,face_chop((double)row[j]*relative[j]));
            if (!valid_float(acc)) return -1;
            staged[3*n+i]=acc;
        }
    }
    for (unsigned i=0;i<6;i++) local[i]=staged[i];
    return 1;
}

int scene_publish(const UpdateBus *bus, uint32_t out, uint32_t object,
                  const GeometryResult *result) {
    Scalar fraction, scalar, value[6];
    if (!bus || !bus->store_word || !result || !scene_span(out,0x2c) || !object ||
        !valid_float(result->fraction) || result->fraction<0 || result->fraction>1)
        return 0;
    fraction.f=result->fraction;
    scalar.f=result->scalar;
    if (!valid_float(scalar.f)) return 0;
    for (unsigned i=0;i<3;i++) {
        if (!valid_float(result->point[i]) || !valid_float(result->vector[i]))
            return 0;
        value[i].f=result->point[i];
        value[i+3].f=result->vector[i];
    }
    /* 004729D8 writes the result area first; 00472A70 publishes the object
       word only after the copy succeeds. +24 remains caller-owned. */
    for (unsigned i=0;i<3;i++)
        if (!bus->store_word(bus->state,out+4*i+4,value[i].u)) return 0;
    for (unsigned i=0;i<3;i++)
        if (!bus->store_word(bus->state,out+4*i+0x10,value[i+3].u)) return 0;
    return bus->store_word(bus->state,out+0x1c,fraction.u) &&
           bus->store_word(bus->state,out+0x20,scalar.u) &&
           bus->store_word(bus->state,out+0x28,result->flag) &&
           bus->store_word(bus->state,out,object);
}

int scene_pack_mesh(uint32_t output[11], uint32_t object, const GeometryResult *hit,
                    uint32_t index, uint16_t source26, uint8_t source29) {
    if (!output || !hit || !scene_span(object,64) || index>65535 || hit->flag>255 ||
        !valid_float(hit->fraction) || hit->fraction<0 || hit->fraction>1 ||
        !valid_float(hit->scalar)) return -1;
    uint32_t staged[11];
    for (unsigned i=0;i<3;i++) {
        if (!valid_float(hit->point[i]) || !valid_float(hit->vector[i])) return -1;
        staged[1+i]=(Scalar){.f=hit->point[i]}.u;
        staged[4+i]=(Scalar){.f=hit->vector[i]}.u;
    }
    staged[7]=(Scalar){.f=hit->fraction}.u;
    staged[8]=(Scalar){.f=hit->scalar}.u;
    staged[9]=index | ((uint32_t)source26<<16);
    staged[10]=(output[10]&0xffff0000u) | ((uint32_t)source29<<8) | hit->flag;
    for (unsigned i=1;i<11;i++) output[i]=staged[i];
    output[0]=object;
    return 1;
}

/* 004728C0: the point includes translation; the normal uses only the basis. */
int scene_transform_result(uint32_t output[11], const float pose[12]) {
    if (!output || !pose || !output[0]) return -1;
    for (unsigned i=0;i<12;i++) if (!valid_float(pose[i])) return -1;
    Scalar staged[6];
    for (unsigned i=0;i<6;i++) {
        unsigned col=i%3, base=i-col+1;
        float sum=0;
        for (unsigned k=0;k<3;k++) {
            Scalar v={.u=output[base+k]};
            if (!valid_float(v.f)) return -1;
            float product=face_chop((double)v.f*pose[3*k+col]);
            sum=k ? clip_add(sum,product) : product;
        }
        staged[i].f=i<3 ? clip_add(sum,pose[9+i]) : sum;
        if (!valid_float(staged[i].f)) return -1;
    }
    for (unsigned i=0;i<6;i++) output[1+i]=staged[i].u;
    return 1;
}

static float capsule_mul(float a,float b) {
    return face_chop((double)a*b);
}

static float capsule_dot(const float a[3],const float b[3]) {
    return clip_add(clip_add(capsule_mul(a[0],b[0]),capsule_mul(a[1],b[1])),
                    capsule_mul(a[2],b[2]));
}

/* 00292EA0, 00293D70, 00293E58 and 002944B0. Only centered, upright
   capsules with an outside start and finite non-axial segment. Unsupported
   cap intersections and uncertain branches fail closed. */
int geometry_capsule_side(const float xyz[6],float radius,float height,float limit,
                          GeometryResult *out) {
    const float epsilon=1e-6f;
    if (!xyz || !out || (((uintptr_t)xyz|(uintptr_t)out)&3) ||
        !valid_float(radius) || !valid_float(height) || !valid_float(limit) ||
        radius<=0 || height<=0 || limit<0) return -1;
    float d[3];
    for (unsigned i=0;i<3;i++) {
        d[i]=clip_add(xyz[i+3],-xyz[i]);
        if (!valid_float(d[i])) return -1;
    }
    float half=height*0.5f, r2=capsule_mul(radius,radius);
    float xz=clip_add(capsule_mul(xyz[0],xyz[0]),capsule_mul(xyz[2],xyz[2]));
    float a=clip_add(capsule_mul(d[0],d[0]),capsule_mul(d[2],d[2]));
    if (!valid_float(r2) || !valid_float(xz) || !valid_float(a) ||
        r2<=0 || half<=0 || a<=epsilon) return -1;
    if (xz<=r2) {
        float y=xyz[1]>half ? clip_add(xyz[1],-half) :
                xyz[1]<-half ? clip_add(xyz[1],half) : 0;
        float dist=clip_add(xz,capsule_mul(y,y));
        if (!valid_float(dist)) return -1;
        if (dist<=r2) return 0;
        return -1;
    }
    float inv=1.0f/__builtin_sqrtf(a);
    float axis[3]={capsule_mul(-d[2],inv),0,capsule_mul(d[0],inv)};
    float offset=capsule_dot(axis,xyz);
    if (!valid_float(offset)) return -1;
    if (offset>radius || offset< -radius) return 0;
    float b=clip_add(capsule_mul(xyz[0],d[0]),capsule_mul(xyz[2],d[2]));
    float disc=clip_add(capsule_mul(b,b),-capsule_mul(a,clip_add(xz,-r2)));
    if (!valid_float(disc) || disc<=epsilon) return -1;
    float root=__builtin_sqrtf(disc);
    float t=capsule_mul(clip_add(-b,-root),1.0f/a);
    float other=capsule_mul(clip_add(-b,root),1.0f/a);
    float y=clip_add(xyz[1],capsule_mul(t,d[1]));
    float y2=clip_add(xyz[1],capsule_mul(other,d[1]));
    if (!valid_float(y) || !valid_float(y2) || !(t<other)) return -1;
    if (y>half && y2>half) {
        /* Both roots above the cylinder: only a negative upper-cap
           discriminant has a verified outcome here. */
        float rel[3]={xyz[0],clip_add(xyz[1],-half),xyz[2]};
        float dot=capsule_dot(rel,d);
        float cap=clip_add(capsule_mul(dot,dot),-capsule_mul(capsule_dot(d,d),
                           clip_add(capsule_dot(rel,rel),-r2)));
        return valid_float(cap) && cap<0 ? 0 : -1;
    }
    if (y< -half || y>half || y2< -half || y2>half) return -1;
    if (t<0 || t>1) return -1;
    if (t>limit) return 0;
    GeometryResult hit;
    float rel[3];
    for (unsigned i=0;i<3;i++) {
        hit.point[i]=clip_add(xyz[i],capsule_mul(d[i],t));
        rel[i]=clip_add(hit.point[i],-xyz[i+3]);
        if (!valid_float(rel[i])) return -1;
    }
    float normal[3]={hit.point[0],0,hit.point[2]};
    float length2=capsule_dot(normal,normal);
    if (!valid_float(length2) || length2<=epsilon) return -1;
    inv=1.0f/__builtin_sqrtf(length2);
    for (unsigned i=0;i<3;i++) hit.vector[i]=capsule_mul(normal[i],inv);
    hit.scalar=capsule_dot(rel,hit.vector);
    if (!valid_float(hit.scalar)) return -1;
    hit.fraction=t;
    hit.flag=1;
    *out=hit;
    return 1;
}

static int query_impl(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                      const float start[3], const float end[3], uint32_t out,
                      uint32_t *budget, const SceneQueryHooks *hooks, int guest_pose) {
    const uint32_t clears[4]={0x4e,0x3e,0x2c,0x18};
    const Scalar epsilon={0x3727c5acu};
    float snapped[3], local[6];
    uint32_t published=0;
    if (!bus || !bus->load || !bus->store_word || !bus->store_small ||
        !hooks || !budget || !start || !end || !hooks->prepare ||
        !hooks->enumerate || !hooks->narrow || !hooks->publish ||
        !hooks->notify || !hooks->post || !hooks->finish) return -1;
    if (!scene_span(manager,0x50) || !scene_span(out,0x20)) return -1;
    for (unsigned i=0;i<3;i++) if (!valid_float(start[i]) || !valid_float(end[i])) return -1;
    if (!*budget) return -1;
    for (unsigned i=0;i<3;i++) {
        Scalar delta={.f=end[i]-start[i]};
        if (!valid_float(delta.f)) return -1;
        delta.u&=0x7fffffffu;
        snapped[i]=(end[i]==start[i] || delta.f<epsilon.f) ? start[i] : end[i];
    }
    for (unsigned i=0;i<4;i++)
        if (!bus->store_small(bus->state,manager+clears[i],2,0)) return -1;
    SQ_STORE(out,0);
    SQ_STORE(out+0x1c,0x40000000u);
    if (!hooks->prepare(bus->state,manager,start,snapped)) return -1;
    for (;;) {
        float pose[12], limit;
        SceneCandidate candidate={0};
        GeometryResult result={{0,0,0},{0,0,0},0,0,0};
        uint32_t parent,receiver;
        int status;
        if (!*budget) return -1;
        --*budget;
        uint32_t remaining=*budget;
        status=hooks->enumerate(bus->state,manager,mask,budget,&candidate);
        if (*budget>remaining || status<0 || status>1) return -1;
        if (!status) break;
        if (!scene_span(candidate.object,0x40)) return -1;
        SQ_READ(candidate.object+4,4,parent);
        if (!scene_span(parent,16)) return -1;
        SQ_READ(parent+12,4,receiver);
        if (!receiver || (receiver&3)) return -1;
        for (unsigned i=0;i<12;i++) SQ_FLOAT(candidate.object+0x10+4*i,pose[i]);
        if (guest_pose) {
            if (scene_local_segment(pose,start,snapped,local)!=1) return -1;
        } else {
            float rel_start[3],rel_end[3];
            for (unsigned j=0;j<3;j++) {
                rel_start[j]=start[j]-pose[9+j];
                rel_end[j]=snapped[j]-pose[9+j];
            }
            for (unsigned i=0;i<3;i++) {
                local[i]=scene_local(pose+3*i,rel_start);
                local[i+3]=scene_local(pose+3*i,rel_end);
                if (!valid_float(local[i]) || !valid_float(local[i+3])) return -1;
            }
        }
        SQ_FLOAT(out+0x1c,limit);
        if (limit<0) return -1;
        result.fraction=limit;
        status=hooks->narrow(bus->state,candidate.object,receiver,
                             local,local+3,limit,&result);
        if (status<0 || status>1) return -1;
        if (!status) continue;
        if (!valid_float(result.fraction) || result.fraction<0 ||
            result.fraction>1 || result.fraction>limit) return -1;
        if (!hooks->publish(bus->state,out,candidate.object,&result)) return -1;
        if (!hooks->notify(bus->state,manager,candidate.list,candidate.index)) return -1;
    }
    SQ_READ(out,4,published);
    if (published && !hooks->post(bus->state,out,published)) return -1;
    if (!hooks->finish(bus->state,manager)) return -1;
    SQ_READ(out,4,published);
    return published!=0;
}

int scene_query(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                const float start[3], const float end[3], uint32_t out,
                uint32_t *budget, const SceneQueryHooks *hooks) {
    return query_impl(bus,manager,mask,start,end,out,budget,hooks,0);
}

int scene_query_guest_pose(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                           const float start[3], const float end[3], uint32_t out,
                           uint32_t *budget, const SceneQueryHooks *hooks) {
    return query_impl(bus,manager,mask,start,end,out,budget,hooks,1);
}
