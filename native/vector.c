#include "update.h"
#include "face_float.h"
#include <float.h>

typedef union {
    uint32_t u;
    float f;
} VectorScalar;

static int vector_float(float value) {
    return value == value && value >= -FLT_MAX && value <= FLT_MAX;
}

#define VECTOR_SIGN(value_) ((VectorScalar){.f=(value_)}.u >> 31)
#define VECTOR_DIFF(out_, a_, b_) do { \
    float vector_tmp_[3] = { \
        (a_)[0] - (b_)[0], (a_)[1] - (b_)[1], (a_)[2] - (b_)[2] \
    }; \
    if (!vector_finite3(vector_tmp_)) return -1; \
    (out_)[0] = vector_tmp_[0]; \
    (out_)[1] = vector_tmp_[1]; \
    (out_)[2] = vector_tmp_[2]; \
} while (0)

static int vector_finite3(const float value[3]) {
    return vector_float(value[0]) && vector_float(value[1]) &&
           vector_float(value[2]);
}

static int vector_inputs(unsigned count, const float *const vectors[]) {
    for (unsigned i = 0; i < count; ++i)
        if (!vectors[i] || !vector_finite3(vectors[i]))
            return 0;
    return 1;
}

/* VMUL.xyz followed by the EE horizontal product accumulation. */
static int vector_dot(const float a[3], const float b[3], float *sum) {
    float product[3];
    for (unsigned i = 0; i < 3; ++i) {
        product[i] = a[i] * b[i];
        if (!vector_float(product[i]))
            return 0;
    }
    *sum = (product[0] + product[1]) + product[2];
    return vector_float(*sum);
}

/* OPMULA followed by OPMSUB: a cross b. */
static int vector_cross(float out[3], const float a[3], const float b[3]) {
    float result[3] = {
        a[1] * b[2] - b[1] * a[2],
        a[2] * b[0] - b[2] * a[0],
        a[0] * b[1] - b[0] * a[1]
    };
    if (!vector_finite3(result))
        return 0;
    out[0] = result[0];
    out[1] = result[1];
    out[2] = result[2];
    return 1;
}

/* VDIV Q = a/b. The EE path produces signed MAX_F for a zero divisor. */
static float vector_divide(float a, float b) {
    if (b == 0.0f) {
        VectorScalar result = {
            .u = ((VECTOR_SIGN(a) ^ VECTOR_SIGN(b)) << 31) | 0x7f7fffffu
        };
        return result.f;
    }
    return a / b;
}

/* Apply the sign of reference to value, as the VU sign-relative operations do. */
static float vector_relative(float value, float reference) {
    VectorScalar result = {.f = value};
    if (VECTOR_SIGN(reference))
        result.u ^= 0x80000000u;
    return result.f;
}

static int vector_prepare(const float start[3], const float end[3],
                          const float normal[3], const float plane[3],
                          const float vertex1[3], const float vertex2[3],
                          float ab[3], float da[3], float eb[3], float fb[3],
                          float c1[3], float c2[3], float *s_a, float *s_d,
                          float *s_e, float *s_da) {
    float db[3];
    VECTOR_DIFF(ab, start, plane);
    VECTOR_DIFF(db, end, plane);
    VECTOR_DIFF(da, end, start);
    VECTOR_DIFF(eb, vertex1, plane);
    VECTOR_DIFF(fb, vertex2, plane);
    if (!vector_dot(ab, normal, s_a) || !vector_dot(db, normal, s_d))
        return -1;
    if (!vector_cross(c1, da, fb) || !vector_cross(c2, ab, eb))
        return -1;
    if (!vector_dot(eb, c1, s_e) || !vector_dot(da, c2, s_da))
        return -1;
    return 0;
}

/* 0014D730..D7A0, including the two separate horizontal adds. */
static float face_distance(const float point[3], const float plane[3],
                           const float normal[3]) {
    float p[3];
    for (unsigned i=0;i<3;i++) {
        float d=face_chop((double)point[i]-plane[i]);
        p[i]=face_chop((double)d*normal[i]);
    }
    return face_chop((double)face_chop((double)p[0]+p[1])+p[2]);
}

/*
 * 0014D6E0: segment A->D against B,E,F with plane normal C.
 * The argument order follows the EE registers: A, unused, D, C, B, E, F.
 * Outputs are committed only for code 0. Codes 1, 2, 3, 5, 9 and 10 are
 * the recovered rejection classes; -1 is the bounded host rejection.
 */
static int triangle_kernel(int indexed, const float start[3], const float end[3],
                             const float normal[3], const float plane[3],
                             const float vertex1[3], const float vertex2[3],
                             float *scalar, float *plane_distance,
                             float *fraction) {
    float ab[3], da[3], eb[3], fb[3], c1[3], c2[3];
    float s_a, s_d, s_e, s_aa, s_da, q, one_minus, both, u, eps;
    const VectorScalar epsilon = {.u = 0x37000000u};
    const float *vectors[6] = {
        start, end, normal, plane, vertex1, vertex2
    };
    if (!scalar || !plane_distance || !fraction ||
        !vector_inputs(6, vectors))
        return -1;
    if (vector_prepare(start, end, normal, plane, vertex1, vertex2,
                       ab, da, eb, fb, c1, c2,
                       &s_a, &s_d, &s_e, &s_da))
        return -1;
    if (indexed) {
        s_a=face_distance(start,plane,normal);
        s_d=face_distance(end,plane,normal);
        if (!vector_float(s_a) || !vector_float(s_d)) return -1;
    }
    if (VECTOR_SIGN(s_a))
        return 2;
    if (!VECTOR_SIGN(s_d))
        return 2;
    if (!vector_dot(ab, c1, &s_aa))
        return -1;
    float denominator = indexed ? face_chop((double)s_a-s_d) : s_a-s_d;
    if (!vector_float(denominator)) return -1;
    q = indexed && denominator != 0 ? face_chop((double)s_a/denominator)
                                    : vector_divide(s_a,denominator);
    if (!vector_float(q))
        return -1;
    if (VECTOR_SIGN(s_aa))
        return 9;
    if (VECTOR_SIGN(s_da))
        return 5;
    one_minus = 1.0f - q;
    both = s_e - (s_da + s_aa);
    u = s_e - s_aa;
    eps = s_e - epsilon.f;
    if (!vector_float(one_minus) || !vector_float(both) ||
        !vector_float(u) || !vector_float(eps))
        return -1;
    if (VECTOR_SIGN(eps))
        return 1;
    if (VECTOR_SIGN(q))
        return 3;
    if (VECTOR_SIGN(u))
        return 10;
    if (VECTOR_SIGN(one_minus))
        return 3;
    if (VECTOR_SIGN(both))
        return 5;
    *scalar = s_a;
    *plane_distance = s_d;
    *fraction = q;
    return 0;
}

int geometry_vector_triangle(const float start[3], const float end[3],
                             const float normal[3], const float plane[3],
                             const float vertex1[3], const float vertex2[3],
                             float *scalar, float *plane_distance, float *fraction) {
    return triangle_kernel(0,start,end,normal,plane,vertex1,vertex2,
                           scalar,plane_distance,fraction);
}

/*
 * 0014D8C0: the two-triangle sibling. The first triangle is B,E,F and the
 * optional second triangle is B,F,G. A null G preserves the first rejection.
 */
int geometry_vector_quad(const float start[3], const float end[3],
                         const float normal[3], const float plane[3],
                         const float vertex1[3], const float vertex2[3],
                         const float vertex3[3], float *scalar,
                         float *plane_distance, float *fraction) {
    float ab[3], da[3], eb[3], fb[3], gb[3];
    float c1[3], c2[3], c3[3], c4[3];
    float s_a, s_d, s_e, s_aa, s_da, s_f, s_g, s_x;
    float q, one_minus, first, second, eps;
    const VectorScalar epsilon = {.u = 0x37000000u};
    const float *vectors[7] = {
        start, end, normal, plane, vertex1, vertex2, vertex3
    };
    if (!scalar || !plane_distance || !fraction)
        return -1;
    if (!vector_inputs(vertex3 ? 7 : 6, vectors))
        return -1;
    if (vector_prepare(start, end, normal, plane, vertex1, vertex2,
                       ab, da, eb, fb, c1, c2,
                       &s_a, &s_d, &s_e, &s_da))
        return -1;
    if (!vector_dot(ab, c1, &s_aa))
        return -1;
    if (VECTOR_SIGN(s_a) == VECTOR_SIGN(s_d))
        return 3;
    if (s_a - s_d == 0.0f)
        return -1;
    q = s_a / (s_a - s_d);
    eps = vector_relative(s_e, s_e) - epsilon.f;
    first = vector_relative(s_e, s_e) - vector_relative(s_aa, s_e);
    second = first - vector_relative(s_da, s_e);
    one_minus = 1.0f - q;
    if (!vector_float(q) || !vector_float(one_minus) ||
        !vector_float(first) || !vector_float(second) ||
        !vector_float(eps))
        return -1;
    if (VECTOR_SIGN(q))
        return 4;
    if (VECTOR_SIGN(eps))
        return 1;
    if (VECTOR_SIGN(one_minus))
        return 4;
    if (VECTOR_SIGN(s_aa) == VECTOR_SIGN(s_e) && !VECTOR_SIGN(first) &&
        VECTOR_SIGN(s_da) == VECTOR_SIGN(s_e) && !VECTOR_SIGN(second)) {
        *scalar = s_a;
        *plane_distance = s_d;
        *fraction = q;
        return 0;
    }
    if (!vertex3)
        return (VECTOR_SIGN(s_aa) != VECTOR_SIGN(s_e) ||
                VECTOR_SIGN(first)) ? 5 : 6;

    VECTOR_DIFF(gb, vertex3, plane);
    if (!vector_cross(c3, da, gb) || !vector_cross(c4, ab, fb))
        return -1;
    if (!vector_dot(fb, c3, &s_f) || !vector_dot(ab, c3, &s_g) ||
        !vector_dot(da, c4, &s_x))
        return -1;
    eps = vector_relative(s_f, s_f) - epsilon.f;
    first = vector_relative(s_f, s_f) - vector_relative(s_g, s_f);
    second = first - vector_relative(s_x, s_f);
    if (!vector_float(first) || !vector_float(second) ||
        !vector_float(eps))
        return -1;
    if (VECTOR_SIGN(s_g) != VECTOR_SIGN(s_f))
        return 7;
    if (VECTOR_SIGN(eps))
        return 2;
    if (VECTOR_SIGN(s_x) != VECTOR_SIGN(s_f))
        return 8;
    if (VECTOR_SIGN(first))
        return 7;
    if (VECTOR_SIGN(second))
        return 8;
    *scalar = s_a;
    *plane_distance = s_d;
    *fraction = q;
    return 0;
}

int geometry_triangle_test(void *state, const float start[3],
                           const float end[3], const float normal[3],
                           const float vertices[3][3], float *scalar,
                           float *fraction) {
    (void)state;
    float plane_distance = 0.0f;
    return geometry_vector_triangle(start, end, normal, vertices[0],
                                    vertices[1], vertices[2], scalar,
                                    &plane_distance, fraction);
}

static int indexed_vector_triangle(void *state, const float start[3],
                                   const float end[3], const float normal[3],
                                   const float vertices[3][3], float *scalar,
                                   float *fraction) {
    (void)state;
    /* 001A28E8 reads sp+64 (second distance) before negating it. */
    float start_distance;
    return triangle_kernel(1,start,end,normal,vertices[0],vertices[1],vertices[2],
                           &start_distance,scalar,fraction);
}

/*
 * Convenience boundary for the proven 001A2720 face layout. Keep the
 * selector itself in geometry.c so callers can still supply a scripted
 * narrow phase for differential replay.
 */
int geometry_indexed_face_vector(const UpdateBus *bus, uint32_t face,
                                 uint32_t vertices, uint32_t vertex_count,
                                 const float start[3], const float end[3],
                                 float limit, GeometryResult *out) {
    return geometry_indexed_face(bus, face, vertices, vertex_count,
                                  start, end, limit, indexed_vector_triangle,
                                  out);
}

/* 002ACDA0..C8: the face index selects a 32-byte record; its halfwords
   address packed XYZ triples through a separate vertex base. */
int geometry_mesh_face(const UpdateBus *bus, uint32_t receiver, uint32_t index,
                       uint32_t face_count, uint32_t vertex_count,
                       const float start[3], const float end[3], float limit,
                       GeometryResult *out) {
    uint32_t faces, vertices;
    if (!bus || !bus->load || !receiver || (receiver&3) || receiver>UINT32_MAX-0x6f ||
        index>=face_count || face_count>65536 || !vertex_count || vertex_count>65536 ||
        !bus->load(bus->state,receiver+0x6c,4,&faces) || !faces || (faces&3) ||
        faces>UINT32_MAX-(32*face_count-1) ||
        !bus->load(bus->state,receiver+0x68,4,&vertices)) return -1;
    return geometry_indexed_face_vector(bus,faces+32*index,vertices,vertex_count,
                                        start,end,limit,out);
}

/* A known leaf has no children. Its inclusion test is separate from descent. */
static int leaf_contains(const UpdateBus *bus,uint32_t leaf,const float point[3]) {
    uint32_t one=1,found;
    return geometry_start_leaf(bus,leaf,point,&one,&found);
}

/* 002ACA90: private equivalent of the cleared receiver +80 bitmap. */
static int mesh_candidate(const UpdateBus *bus, MeshWalk *p, MeshTrace *trace,
                          uint32_t counts[3], int strict) {
    uint32_t root,leaf,previous=0;
    if (!p->receiver || (p->receiver&3) || p->receiver>0x2000000-128 ||
        !p->faces || p->faces>65536 || !p->vertices || p->vertices>65536 ||
        !p->budget || p->budget>4096 || !vector_float(p->bias) ||
        !vector_float(p->limit) || p->limit<0 ||
        !bus->load(bus->state,p->receiver+0x7c,4,&root)) return -1;
    float walk[10];
    for (unsigned i=0;i<3;i++) {
        walk[i]=p->end[i]-p->start[i];
        if (!vector_float(walk[i])) return -1;
        walk[3+i]=walk[i]==0 ? 0 : 1.0f/walk[i];
    }
    walk[9]=p->bias;
    int status=geometry_segment_leaf(bus,root,p->start,p->end,p->bias,
                                     &p->budget,&leaf,walk+6);
    if (status!=1) return status;
    volatile uint8_t seen[8192];
    for (unsigned i=0;i<(p->faces+7)/8;i++) seen[i]=0;
    trace->index=UINT32_MAX;
    trace->leaves=trace->tests=trace->duplicates=0;
    float limit=p->limit;
    for (;;) {
        uint16_t ids[128],count=0;
        int local_hit=0;
        ++trace->leaves;
        if (geometry_leaf_entries(bus,leaf,p->start,p->end,ids,128,&count)<0 ||
            count>p->budget) return -1;
        p->budget-=count;
        counts[1]+=count;
        for (unsigned i=0;i<count;i++) {
            unsigned id=ids[i],mask=1u<<(id&7);
            if (id>=p->faces) return -1;
            unsigned old=seen[id>>3];
            seen[id>>3]=(uint8_t)(old|mask);
            if (old&mask) {
                ++trace->duplicates;
                if (trace->index==id && limit<=1) local_hit=1;
                continue;
            }
            ++trace->tests;
            int hit=geometry_mesh_face(bus,p->receiver,id,p->faces,p->vertices,
                                       p->start,p->end,limit,&trace->hit);
            if (hit<0) return -1;
            if (hit) {
                ++counts[2];
                trace->index=id;
                limit=trace->hit.fraction;
                local_hit=1;
            }
        }
        if (local_hit) {
            int inside=leaf_contains(bus,leaf,trace->hit.point);
            if (inside<0) return -1;
            if (inside) break;
        }
        int end=leaf_contains(bus,leaf,p->end);
        if (end<0) return -1;
        if (end) break;
        uint32_t next[4];
        int moved=geometry_advance_leaf(bus,root,leaf,walk,&p->budget,next);
        if (moved<0) return -1;
        if (!moved) {
            if (strict && trace->index!=UINT32_MAX) return -1;
            break;
        }
        if (next[3]==leaf || next[3]==previous) {
            if (strict) return -1;
            trace->index=UINT32_MAX;
            break;
        }
        previous=leaf;
        leaf=next[3];
    }
    counts[0]=trace->leaves;
    return trace->index==UINT32_MAX ? 0 : 1;
}

static int overlaps(const void *a, uintptr_t n, const void *b, uintptr_t m) {
    uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
    return x<=y ? y-x<n : x-y<m;
}

int geometry_walk_mesh(const UpdateBus *bus, MeshWalk *request, MeshTrace *out,
                       uint32_t counts[3]) {
    if (!bus || !bus->load || !request || !out ||
        (((uintptr_t)request|(uintptr_t)out|(uintptr_t)counts)&3) ||
        overlaps(request,sizeof(*request),out,sizeof(*out)) ||
        (counts && (overlaps(counts,12,request,sizeof(*request)) ||
                    overlaps(counts,12,out,sizeof(*out))))) return -1;
    uint32_t totals[3]={0,0,0};
    MeshTrace trace;
    int status=mesh_candidate(bus,request,&trace,totals,0);
    if (status==1) *out=trace;
    if (status>=0 && counts)
        for (unsigned i=0;i<3;i++) counts[i]=totals[i];
    return status;
}

int geometry_query_receiver(const UpdateBus *bus, uint32_t receiver,
                            const float start[3], const float end[3], float limit,
                            uint32_t *budget, MeshTrace *out, uint32_t counts[3]) {
    uint32_t table,method,vertices,faces,after;
    VectorScalar bias;
    MeshWalk request;
    if (!bus || !bus->load || !receiver || (receiver&3) || receiver>0x2000000-144 ||
        !start || !end || !budget || !out ||
        (((uintptr_t)start|(uintptr_t)end|(uintptr_t)budget|(uintptr_t)out|(uintptr_t)counts)&3) ||
        overlaps(budget,4,out,sizeof(*out)) ||
        (counts && (overlaps(budget,4,counts,12) || overlaps(counts,12,out,sizeof *out))) ||
        !*budget || *budget>4096 || !vector_float(limit) || limit<0) return -1;
    for (unsigned i=0;i<2;i++) {
        const float *point=i ? end : start;
        if (!vector_finite3(point) || overlaps(point,12,budget,4) ||
            overlaps(point,12,out,sizeof(*out)) ||
            (counts && overlaps(point,12,counts,12))) return -1;
    }
    if (!bus->load(bus->state,receiver,4,&table) || !table || (table&3) ||
        table>0x2000000-92 ||
        !bus->load(bus->state,table+0x58,4,&method) || method!=0x2aca90 ||
        !bus->load(bus->state,receiver+0x4c,4,&request.vertices) ||
        !bus->load(bus->state,receiver+0x50,4,&request.faces) ||
        !bus->load(bus->state,receiver+0x68,4,&vertices) ||
        !bus->load(bus->state,receiver+0x6c,4,&faces) ||
        !bus->load(bus->state,receiver+0x70,4,&after) ||
        !vertices || (vertices&3) || after>0x2000000 ||
        (((uint64_t)vertices+12ull*request.vertices+15)&~15ull)!=faces ||
        (uint64_t)faces+32ull*request.faces!=after ||
        !bus->load(bus->state,0x4f7ee0,4,&bias.u)) return -1;
    request.receiver=receiver;
    request.limit=limit;
    request.bias=bias.f;
    request.budget=*budget;
    for (unsigned i=0;i<3;i++) {
        request.start[i]=start[i];
        request.end[i]=end[i];
    }
    /* The generic walk models the EE exit branches for isolated tests.
       Do not publish unconfirmed repeat/retained-one outcomes in a scene. */
    MeshTrace trace;
    uint32_t totals[3]={0,0,0};
    int status=mesh_candidate(bus,&request,&trace,totals,1);
    *budget=request.budget;
    if (status==1) *out=trace;
    if (status>=0 && counts)
        for (unsigned i=0;i<3;i++) counts[i]=totals[i];
    return status;
}
