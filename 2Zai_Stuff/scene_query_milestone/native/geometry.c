#include "update.h"
#include <float.h>

typedef union { uint32_t u; float f; } Scalar;

static int valid_float(float x) {
    return x >= -FLT_MAX && x <= FLT_MAX;
}

/* 002B1438 followed, only for an inside start, by 002B1CE0.
   The caller still needs the separate outside-start path at 002ACBA4. */
int geometry_start_leaf(const UpdateBus *bus, uint32_t node, const float point[3],
                        uint32_t *budget, uint32_t *leaf) {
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
        if (outside) return root ? 0 : -1;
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
        float delta = end[i] - start[i];
        result.point[i] = start[i] + delta*t;
        if (!valid_float(result.point[i])) return -1;
        result.vector[i] = face[i];
    }
    result.fraction = t;
    result.scalar = -scalar;
    result.flag = 1;
    *out = result;
    return 1;
}

/* ---- 002BF168 ---------------------------------------------------------- */

#define SQ_READ(p, n, var) do { if (!bus->load(bus->state,(p),(n),&(var))) return -1; } while (0)
#define SQ_FLOAT(p, var) do { Scalar s_; \
    if (!bus->load(bus->state,(p),4,&s_.u)) return -1; \
    if (!valid_float(s_.f)) return -1; \
    (var)=s_.f; } while (0)
#define SQ_STORE(p, v) do { if (!bus->store_word(bus->state,(p),(v))) return -1; } while (0)

static int scene_span(uint32_t p, uint32_t size) {
    return p && !(p & 3) && p <= UINT32_MAX-(size-1);
}

/* MULA, MADDA, MADD at 002BF3F4/3F8/3FC: three single-precision roundings. */
static float scene_local(const float row[3], const float rel[3]) {
    float acc = row[0]*rel[0];
    acc = acc + row[1]*rel[1];
    return acc + row[2]*rel[2];
}

int scene_publish(const UpdateBus *bus, uint32_t out, uint32_t object,
                  const GeometryResult *result) {
    Scalar fraction;
    if (!bus || !bus->store_word || !result || !scene_span(out,0x20) || !object ||
        !valid_float(result->fraction) || result->fraction < 0 || result->fraction > 1)
        return 0;
    fraction.f = result->fraction;
    return bus->store_word(bus->state,out,object) &&
           bus->store_word(bus->state,out+0x1c,fraction.u);
}

int scene_query(const UpdateBus *bus, uint32_t manager, uint32_t mask,
                const float start[3], const float end[3], uint32_t out,
                uint32_t *budget, const SceneQueryHooks *hooks) {
    /* 002B82D8 clears these manager halfwords in this order. */
    static const uint32_t clears[4] = { 0x78, 0x62, 0x44, 0x18 };
    const Scalar epsilon = { 0x3727c5acu }; /* 002BF210 */
    float snapped[3], local_start[3], local_end[3];
    uint32_t published = 0;
    if (!bus || !bus->load || !bus->store_word || !bus->store_small || !hooks || !budget ||
        !start || !end || !hooks->prepare || !hooks->enumerate || !hooks->narrow ||
        !hooks->publish || !hooks->notify || !hooks->post || !hooks->finish) return -1;
    if (!scene_span(manager,0x7a) || !scene_span(out,0x20)) return -1;
    for (unsigned i=0; i<3; ++i)
        if (!valid_float(start[i]) || !valid_float(end[i])) return -1;
    if (!*budget) return -1;
    /* 002BF1F4..002BF2A0: an end component within 1e-5 of start is start. */
    for (unsigned i=0; i<3; ++i) {
        Scalar delta = { .f = end[i]-start[i] };
        if (!valid_float(delta.f)) return -1;
        delta.u &= 0x7fffffffu;
        snapped[i] = (end[i] == start[i] || delta.f < epsilon.f) ? start[i] : end[i];
    }
    for (unsigned i=0; i<4; ++i)
        if (!bus->store_small(bus->state,manager+clears[i],2,0)) return -1;
    /* 002BF2C0/2C4: the result word is cleared before any candidate. */
    SQ_STORE(out,0);
    SQ_STORE(out+0x1c,0x40000000u);
    if (!hooks->prepare(bus->state,manager,start,snapped)) return -1;
    for (;;) {
        /* 002BF378/37C/380: three basis rows at +10 and the position at +34. */
        float rows[3][3], position[3], limit;
        SceneCandidate candidate;
        GeometryResult result = {{0,0,0},{0,0,0},0,0,0};
        uint32_t parent, receiver;
        int status;
        if (!*budget) return -1;
        --*budget;
        status = hooks->enumerate(bus->state,manager,mask,budget,&candidate);
        if (status < 0 || status > 1) return -1;
        if (!status) break;
        /* 002BF374/384: object+4, then +0C of that, is the receiver. */
        if (!scene_span(candidate.object,0x40)) return -1;
        SQ_READ(candidate.object+4,4,parent);
        if (!scene_span(parent,16)) return -1;
        SQ_READ(parent+12,4,receiver);
        if (!receiver || (receiver & 3)) return -1;
        for (unsigned i=0; i<3; ++i)
            for (unsigned j=0; j<3; ++j)
                SQ_FLOAT(candidate.object+0x10+12*i+4*j,rows[i][j]);
        for (unsigned i=0; i<3; ++i)
            SQ_FLOAT(candidate.object+0x34+4*i,position[i]);
        for (unsigned i=0; i<3; ++i) {
            float rel_start[3], rel_end[3];
            for (unsigned j=0; j<3; ++j) {
                rel_start[j] = start[j]-position[j];
                rel_end[j] = snapped[j]-position[j];
            }
            local_start[i] = scene_local(rows[i],rel_start);
            local_end[i] = scene_local(rows[i],rel_end);
            if (!valid_float(local_start[i]) || !valid_float(local_end[i])) return -1;
        }
        /* 002BF508: the limit is reloaded from out+1C for every candidate. */
        SQ_FLOAT(out+0x1c,limit);
        if (limit < 0) return -1;
        result.fraction = limit;
        status = hooks->narrow(bus->state,candidate.object,receiver,
                               local_start,local_end,limit,&result);
        if (status < 0) return -1;
        if (!status) continue; /* 002BF52C: a rejected candidate publishes nothing */
        if (!valid_float(result.fraction) || result.fraction < 0 || result.fraction > 1 ||
            result.fraction > limit) return -1;
        /* 002BF538: 00472A70(out, result, object). */
        if (!hooks->publish(bus->state,out,candidate.object,&result)) return -1;
        if (!hooks->notify(bus->state,manager,candidate.list,candidate.index)) return -1;
        /* 002BF568: the loop continues after a publication. */
    }
    SQ_READ(out,4,published);
    if (published && !hooks->post(bus->state,out,published)) return -1;
    if (!hooks->finish(bus->state,manager)) return -1;
    /* 002BF5B0/5BC: the result is whether the published word is nonzero. */
    SQ_READ(out,4,published);
    return published != 0;
}
