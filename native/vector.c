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
