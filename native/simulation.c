#include "update.h"
#include <float.h>

typedef union { float f; uint32_t u; } Word;

/* All offsets below are inside the aligned, non-wrapping body checked at entry. */
static int get(const UpdateBus *b, uint32_t p, float *v, unsigned n) {
    for (unsigned i=0; i<n; i++) {
        Word w;
        if (!b->load(b->state,p+4*i,4,&w.u) ||
            !(w.f >= -FLT_MAX && w.f <= FLT_MAX)) return 0;
        v[i] = w.f;
    }
    return 1;
}

static int put(const UpdateBus *b, uint32_t p, const float *v, unsigned n) {
    for (unsigned i=0; i<n; i++) {
        Word w = {.f=v[i]};
        if (!(w.f >= -FLT_MAX && w.f <= FLT_MAX) ||
            !b->store_word(b->state,p+4*i,w.u)) return 0;
    }
    return 1;
}

static float dot(const float *a, const float *b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}

static void world(const float *m, const float *v, float *out) {
    for (unsigned i=0; i<3; i++)
        out[i] = v[0]*m[i]+v[1]*m[i+3]+v[2]*m[i+6];
}

static void local_speed(const float *m, const float *momentum, const float *inv, float *out) {
    for (unsigned i=0; i<3; i++) out[i] = dot(m+3*i,momentum)*inv[i];
}

static float cap_scale(float limit, float squared) {
    return limit * (squared <= 1e-6f ? 0.0f : 1.0f/__builtin_sqrtf(squared));
}

/* 00143AD8 and 00143BF8 share reduction by the nearest multiple of pi.
   The caller supplies a nonnegative angle. Preserve single-precision steps. */
static int rotation_terms(float angle, float *c, float *s) {
    const float pi = 0x1.921fb6p1f;
    float turns = angle/pi + 0.5f;
    if (!(turns >= 0 && turns < 0x1p31f)) return 0;
    int32_t n = (int32_t)turns;
    float x = angle - (float)n*pi, z = x*x;
    static const Word even[] = {
        {.u=0x29573f9f}, {.u=0xad49cba5}, {.u=0x310f76c7}, {.u=0xb493f27e},
        {.u=0x37d00d01}, {.u=0xbab60b61}, {.u=0x3d2aaaab}
    };
    static const Word odd[] = {
        {.u=0x274a963c}, {.u=0xab573f9f}, {.u=0x2f309231}, {.u=0xb2d7322b},
        {.u=0x3638ef1d}, {.u=0xb9500d01}, {.u=0x3c088889}, {.u=0xbe2aaaab}
    };
    float a = even[0].f, b = odd[0].f;
    for (unsigned i=1; i<7; i++) a = z*a + even[i].f;
    for (unsigned i=1; i<8; i++) b = z*b + odd[i].f;
    a = (1-0.5f*z) + (z*z)*a;
    b = __builtin_fabsf(x)>0x1p-23f ? x+x*(z*b) : x;
    *c = n&1 ? -a : a;
    *s = n&1 ? -b : b;
    return 1;
}

/* 003EE8E8 / 003EEB30. Reload after the virtual call: other tables may mutate
   the basis, momentum or inverse inertia. */
static int rotate(const UpdateBus *b, uint32_t p, float *m, float *delta) {
    float squared = dot(delta,delta);
    if (squared <= 1e-6f) return 1;
    float angle = __builtin_sqrtf(squared), c, s;
    if (!rotation_terms(angle,&c,&s)) return 0;
    float inv = 1.0f/angle, rot[9], result[9];
    for (unsigned i=0; i<3; i++) delta[i] *= inv;
    for (unsigned i=0; i<3; i++) {
        rot[4*i] = (1-c)*delta[i]*delta[i]+c;
        for (unsigned j=i+1; j<3; j++) {
            float cross = s*delta[3-i-j], product = (1-c)*delta[i]*delta[j];
            rot[3*i+j] = j==i+1 ? product+cross : product-cross;
            rot[3*j+i] = j==i+1 ? product-cross : product+cross;
        }
    }
    for (unsigned i=0; i<9; i+=3) world(rot,m+i,result+i);
    uint32_t table, target;
    float h[3], inertia_inv[3], local[3], omega[3];
    if (!put(b,p+0x60,result,9) || !b->load(b->state,p+0x1ac,4,&table) ||
        !table || (table&3) || table>UINT32_MAX-0x53 ||
        !b->load(b->state,table+0x50,4,&target) || !target || (target&3) ||
        !b->dispatch || !b->dispatch(b->state,target,p,0) ||
        !get(b,p+0x60,m,9) || !get(b,p+0x34,h,3) || !get(b,p+0x14,inertia_inv,3)) return 0;
    local_speed(m,h,inertia_inv,local);
    world(m,local,omega);
    return put(b,p+0x4c,omega,3);
}

/* 003EFD88. Limit angular momentum in local coordinates, then publish the
   corresponding world angular velocity. */
int service_angular_cap(const UpdateBus *b, uint32_t p) {
    float m[9], momentum[3], inv[3], inertia[3], local[3], omega[3], h[3];
    float limit, squared;
    if (!b || !b->load || !b->store_word || !p || (p&3) ||
        p > UINT32_MAX-0x80 ||
        !get(b,p+0x60,m,9) || !get(b,p+0x34,momentum,3) ||
        !get(b,p+0x14,inv,3) || !get(b,p+0x24,&limit,1))
        return 0;
    local_speed(m,momentum,inv,local);
    squared=dot(local,local);
    if (limit*limit < squared) {
        if (!get(b,p+8,inertia,3)) return 0;
        float scale=cap_scale(limit,squared);
        for (unsigned i=0; i<3; i++) {
            local[i]*=scale;
            h[i]=local[i]*inertia[i];
        }
        world(m,h,momentum);
    }
    world(m,local,omega);
    return put(b,p+0x34,momentum,3) && put(b,p+0x4c,omega,3);
}

/* 003F0048. Limit linear velocity and the matching linear momentum. */
int service_linear_cap(const UpdateBus *b, uint32_t p) {
    float velocity[3], momentum[3], limit, squared;
    if (!b || !b->load || !b->store_word || !p || (p&3) ||
        p > UINT32_MAX-0x4b ||
        !get(b,p+0x20,&limit,1) || !get(b,p+0x40,velocity,3) ||
        !get(b,p+0x28,momentum,3))
        return 0;
    squared=dot(velocity,velocity);
    if (limit*limit < squared) {
        float scale=cap_scale(limit,squared);
        for (unsigned i=0; i<3; i++) {
            velocity[i]*=scale;
            momentum[i]*=scale;
        }
    }
    return put(b,p+0x40,velocity,3) && put(b,p+0x28,momentum,3);
}

/* 003EE8E8. The caller supplies the already selected angular displacement. */
int service_rotation(const UpdateBus *b, uint32_t p, const float delta[3]) {
    float m[9], d[3];
    if (!b || !b->load || !b->store_word || !b->dispatch ||
        !delta || !p || (p&3) || p > UINT32_MAX-0x1ac ||
        !(delta[0] >= -FLT_MAX && delta[0] <= FLT_MAX) ||
        !(delta[1] >= -FLT_MAX && delta[1] <= FLT_MAX) ||
        !(delta[2] >= -FLT_MAX && delta[2] <= FLT_MAX) ||
        !get(b,p+0x60,m,9))
        return 0;
    for (unsigned i=0; i<3; i++) d[i]=delta[i];
    return rotate(b,p,m,d);
}

static void cross(const float *a, const float *b, float *out) {
    out[0] = a[1]*b[2]-a[2]*b[1];
    out[1] = a[2]*b[0]-a[0]*b[2];
    out[2] = a[0]*b[1]-a[1]*b[0];
}

static void normalize(float *v) {
    float squared = dot(v,v);
    float scale = squared <= 1e-6f ? 0 : 1.0f/__builtin_sqrtf(squared);
    for (unsigned i=0; i<3; i++) v[i] *= scale;
}

/* 003ED778: rebuild the basis and stagger the next maintenance pass. */
static int maintain(const UpdateBus *b, uint32_t p, float *m) {
    for (unsigned i=0; i<9; i+=3) {
        if (!m[i] && !m[i+1] && !m[i+2]) {
            for (unsigned j=0; j<9; j++) m[j] = j%4==0;
            goto schedule;
        }
    }
    normalize(m+3);
    cross(m,m+3,m+6);
    normalize(m+6);
    cross(m+3,m+6,m);
schedule:;
    uint32_t seed;
    if (!put(b,p+0x60,m,9) || !b->load(b->state,0x770d30,4,&seed)) return 0;
    seed = seed*214013u + 2531011u;
    return b->store_word(b->state,0x770d30,seed) &&
           b->store_word(b->state,p+0x1a8,(seed>>23)&255);
}

/* Packed columns, first maximum wins on ties. */
static unsigned largest(const float *v, unsigned n) {
    unsigned best = 0;
    for (unsigned i=1; i<n; i++)
        if (__builtin_fabsf(v[i]) > __builtin_fabsf(v[best])) best = i;
    return best;
}

static void cofactors(const float *m, float *c) {
    cross(m+3,m+6,c);
    cross(m+6,m,c+3);
    cross(m,m+3,c+6);
}

/* 00147468 leaves its destination intact if inversion fails. */
static void invert(float *m) {
    float c[9];
    cofactors(m,c);
    float det = dot(m,c);
    const Word eps = {.u=0x34c14606};
    if (!(eps.f*__builtin_fabsf(m[largest(m,9)]) < __builtin_fabsf(det))) return;
    float reciprocal = 1.0f/det;
    for (unsigned i=0; i<9; i++) m[i] = c[3*(i%3)+i/3]*reciprocal;
}

static void project_out(float *v, const float *normal) {
    float factor = dot(v,normal)/dot(normal,normal);
    for (unsigned i=0; i<3; i++) v[i] -= factor*normal[i];
}

/* 001483A8: choose a solution using the largest entry and minor. */
static int solve(const UpdateBus *b, const float *m, const float *rhs, float *out) {
    unsigned pivot = largest(m,9), col = pivot/3, row = pivot%3;
    float max = __builtin_fabsf(m[pivot]);
    if (!max) return get(b,0x73bf58,out,3);
    float c[9];
    cofactors(m,c);
    unsigned minor = largest(c,9);
    const Word eps = {.u=0x3a1d4952};
    float t = max*eps.f, t2 = t*t, det = dot(m,c);
    float area = __builtin_fabsf(c[minor]);
    int full = __builtin_fabsf(det)>t*t2 && __builtin_fabsf(det)>area*t;
    for (unsigned i=0; i<3; i++)
        if (i!=col && __builtin_fabsf(c[3*i+largest(c+3*i,3)])<=t2) full = 0;
    if (full) {
        float reciprocal = 1.0f/det;
        for (unsigned i=0; i<3; i++) out[i] = dot(c+3*i,rhs)*reciprocal;
    } else if (area>t2) {
        /* Remove the left null component, solve the surviving 2x2 system,
           then remove the right null component from the solution. */
        unsigned skip = minor/3, omit = minor%3;
        unsigned i = skip==0, j = skip==2 ? 1 : 2;
        unsigned u = omit==0, v = omit==2 ? 1 : 2;
        float r[3] = {rhs[0],rhs[1],rhs[2]};
        project_out(r,c+3*skip);
        float a=m[3*i+u], d=m[3*j+v], e=m[3*i+v], f=m[3*j+u];
        float reciprocal = 1.0f/(a*d-e*f);
        out[skip] = 0;
        out[i] = (d*r[u]-f*r[v])*reciprocal;
        out[j] = ((-e)*r[u]+a*r[v])*reciprocal;
        float first[3]={m[u],m[3+u],m[6+u]}, second[3]={m[v],m[3+v],m[6+v]}, normal[3];
        cross(first,second,normal);
        project_out(out,normal);
    } else {
        const float *axis = m+3*col;
        float projected = axis[row]*(dot(rhs,axis)/dot(axis,axis));
        float line[3] = {m[row],m[3+row],m[6+row]};
        float scale = projected/dot(line,line);
        for (unsigned i=0; i<3; i++) out[i] = line[i]*scale;
    }
    return 1;
}

/* 003EE3E0: eliminate linear motion before solving for the angular change.
   The fourth vector in each 48-byte block does not enter the 3x3 products. */
static int body_terms(const UpdateBus *b, uint32_t p, float dt, float *dv, float *dw, float *tensor) {
    float a[9], coupling[9], angular[9], basis[9], inertia[3], inv_mass;
    float force[6], impulse[6], system[9], tmp[3], rhs[3], linear[3];
    if (!get(b,p+0x110,a,9) || !get(b,p+0x140,coupling,9) ||
        !get(b,p+0x170,angular,9) || !get(b,p+0x60,basis,9) ||
        !get(b,p+8,inertia,3) || !get(b,p+4,&inv_mass,1) ||
        !get(b,p+0x90,force,6) || !get(b,p+0xa8,impulse,6)) return 0;
    float h = dt*inv_mass;
    for (unsigned i=0; i<9; i++) a[i] *= h;
    for (unsigned i=0; i<9; i+=4) a[i] += 1;
    invert(a);
    for (unsigned i=0; i<3; i++) {
        for (unsigned j=0; j<3; j++) tmp[j] = basis[3*j+i]*inertia[j];
        world(basis,tmp,tensor+3*i);
        world(a,coupling+3*i,tmp);
        for (unsigned j=0; j<3; j++)
            system[3*i+j] = (dot(tmp,coupling+3*j)*(-dt*h)+dt*angular[3*i+j])+tensor[3*i+j];
        linear[i] = impulse[i]+dt*force[i];
        rhs[i] = linear[i]*(-h);
    }
    world(a,rhs,tmp);
    for (unsigned i=0; i<3; i++)
        rhs[i] = (dot(tmp,coupling+3*i)+impulse[3+i])+dt*force[3+i];
    if (!solve(b,system,rhs,dw)) return 0;
    for (unsigned i=0; i<3; i++) tmp[i] = dw[i]*dt;
    world(coupling,tmp,rhs);
    for (unsigned i=0; i<3; i++) rhs[i] = (rhs[i]+linear[i])*inv_mass;
    world(a,rhs,dv);
    return 1;
}

static int constraint_delta(const float *delta, const float *axis,
                            int mode, float *out) {
    if (mode == 0) return 0;
    if (mode == 1 || mode == 2) {
        float scalar = delta[0]*axis[0];
        scalar += delta[1]*axis[1];
        scalar += delta[2]*axis[2];
        out[0] = scalar*axis[0];
        out[1] = scalar*axis[1];
        out[2] = scalar*axis[2];
        if (mode == 2) {
            out[0] = delta[0]-out[0];
            out[1] = delta[1]-out[1];
            out[2] = delta[2]-out[2];
        }
    } else {
        for (unsigned i=0; i<3; i++) out[i] = delta[i];
    }
    return 1;
}

/* 003EF138 scales the basis before multiplying by its transpose.
   003EF050 scales the transposed basis instead. Preserve multiplication
   order: the two symmetric tensors need not be bitwise symmetric. */
static void inertia_tensor(const float *basis, const float *diagonal, int inverse, float *tensor) {
    for (unsigned i=0; i<3; i++)
        for (unsigned j=0; j<3; j++) {
            unsigned x = inverse ? j : i, y = inverse ? i : j;
            tensor[3*i+j] = (basis[x]*diagonal[0])*basis[y] +
                            (basis[3+x]*diagonal[1])*basis[3+y] +
                            (basis[6+x]*diagonal[2])*basis[6+y];
        }
}

/* 0049BE80..0049C2A8: update momentum directly. For one or two angular
   constraints the projection occurs in angular velocity space. The cap
   service recomputes omega later. */
static int derived_momentum(const UpdateBus *b, uint32_t p, float dt, int linear, int angular) {
    for (unsigned k=0; k<2; k++) {
        int mode = k ? angular : linear;
        if (!mode) continue;
        unsigned off = 12*k;
        float impulse[3], force[3], momentum[3], delta[3], axis[3], selected[3];
        if (!get(b,p+0xa8+off,impulse,3) || !get(b,p+0x90+off,force,3) ||
            !get(b,p+0x28+off,momentum,3)) return 0;
        for (unsigned i=0; i<3; i++) delta[i] = impulse[i]+dt*force[i];
        if (mode < 3) {
            if (!get(b,p+0x1b0+off,axis,3)) return 0;
            if (k) {
                float basis[9], inertia[3], inv[3], tensor[9], omega[3];
                if (!get(b,p+0x60,basis,9) || !get(b,p+8,inertia,3) ||
                    !get(b,p+0x14,inv,3)) return 0;
                inertia_tensor(basis,inv,1,tensor);
                world(tensor,delta,omega);
                constraint_delta(omega,axis,mode,selected);
                inertia_tensor(basis,inertia,0,tensor);
                world(tensor,selected,delta);
            } else {
                constraint_delta(delta,axis,mode,selected);
                for (unsigned i=0; i<3; i++) delta[i] = selected[i];
            }
        }
        for (unsigned i=0; i<3; i++) momentum[i] += delta[i];
        if (!put(b,p+0x28+off,momentum,3)) return 0;
        if (!k) {
            float inv_mass, v[3];
            if (!get(b,p+4,&inv_mass,1)) return 0;
            for (unsigned i=0; i<3; i++) v[i] = momentum[i]*inv_mass;
            if (!put(b,p+0x40,v,3)) return 0;
        }
    }
    return 1;
}

/* 0049BB30 through the first cap or reset. Byte +1A0 selects the solver;
   signed counts select which updates run on either branch. */
int step_derived_pre_service(const UpdateBus *b, uint32_t p, float dt,
                             uint32_t *next_service) {
    uint32_t mode, linear_count, angular_count;
    int linear_mode, angular_mode;
    float dv[3], dw[3], tensor[9], axis[3], selected[3];
    float velocity[3], omega[3], mass, momentum[3], angular_momentum[3];

    if (next_service) *next_service = 0;
    if (!b || !b->load || !b->store_word || !p || (p&3) ||
        p > UINT32_MAX-0x1cf || !(dt >= -FLT_MAX && dt <= FLT_MAX))
        return 0;
    if (!b->load(b->state,p+0x1a0,1,&mode)) return 0;
    if ((mode && !body_terms(b,p,dt,dv,dw,tensor)) ||
        !b->load(b->state,p+0x1c8,4,&linear_count) ||
        !b->load(b->state,p+0x1cc,4,&angular_count))
        return 0;
    linear_mode = (int32_t)linear_count <= 0 ? 0 :
                  linear_count == 1 ? 1 : linear_count == 2 ? 2 : 3;
    angular_mode = (int32_t)angular_count <= 0 ? 0 :
                   angular_count == 1 ? 1 : angular_count == 2 ? 2 : 3;
    if (!mode && !derived_momentum(b,p,dt,linear_mode,angular_mode)) return 0;
    if (mode && linear_mode) {
        if ((linear_mode == 1 || linear_mode == 2) &&
            !get(b,p+0x1b0,axis,3))
            return 0;
        constraint_delta(dv,axis,linear_mode,selected);
        if (!get(b,p+0x40,velocity,3) || !get(b,p,&mass,1)) return 0;
        for (unsigned i=0; i<3; i++) velocity[i] += selected[i];
        for (unsigned i=0; i<3; i++) momentum[i] = mass*velocity[i];
        if (!put(b,p+0x40,velocity,3) || !put(b,p+0x28,momentum,3))
            return 0;
    }
    if (mode && angular_mode) {
        if ((angular_mode == 1 || angular_mode == 2) &&
            !get(b,p+0x1bc,axis,3))
            return 0;
        constraint_delta(dw,axis,angular_mode,selected);
        if (!get(b,p+0x4c,omega,3)) return 0;
        for (unsigned i=0; i<3; i++) omega[i] += selected[i];
        world(tensor,omega,angular_momentum);
        if (!put(b,p+0x4c,omega,3) || !put(b,p+0x34,angular_momentum,3))
            return 0;
    }

    if (next_service) {
        if (angular_mode) *next_service = 0x003efd88;
        else if (linear_mode) *next_service = 0x003f0048;
        else *next_service = 0x003f0120;
    }
    return 1;
}

/* 0049C2AC..0049C5A8 for nonpositive linear count. Positive linear
   counts require 0049B6C8. The 003EEB30 small-angle exit skips the
   table callback entirely; larger rotations need additional body state. */
int step_derived_angular(const UpdateBus *b, uint32_t p, float dt, float displacement[3]) {
    uint32_t table, linear, angular, first;
    float selected[3] = {0};
    if (!b || !b->load || !b->store_small || !displacement || !p || (p&3) ||
        p > UINT32_MAX-0x1cf ||
        !b->load(b->state,p+0x1ac,4,&table) || table != 0x513d10 ||
        !b->load(b->state,p+0x1c8,4,&linear) || (int32_t)linear > 0 ||
        !b->load(b->state,p+0x1cc,4,&angular) ||
        !step_derived_pre_service(b,p,dt,&first)) return 0;
    if ((int32_t)angular > 0) {
        float delta[3], omega[3], axis[3];
        int mode = angular < 3 ? (int)angular : 3;
        if (first != 0x3efd88 || !service_angular_cap(b,p) ||
            !get(b,p+0xcc,delta,3) || !get(b,p+0x4c,omega,3) ||
            (mode < 3 && !get(b,p+0x1bc,axis,3))) return 0;
        for (unsigned i=0; i<3; i++) delta[i] += dt*omega[i];
        constraint_delta(delta,axis,mode,selected);
        if (!(dot(selected,selected) <= 1e-6f)) return 0;
    } else if (first != 0x3f0120) return 0;
    if (!service_reset(b,p)) return 0;
    for (unsigned i=0; i<3; i++) displacement[i] = selected[i];
    return 1;
}

int integrate_body(const UpdateBus *b, uint32_t p, float dt) {
    if (!b || !b->load || !b->store_word || !b->store_small || !p || (p&3) ||
        p>UINT32_MAX-0x1af || !(dt>=-FLT_MAX && dt<=FLT_MAX)) return 0;
    uint32_t mode, count;
    float momentum[6], v[3], omega[3], m[9], mass, limit;
    if (!b->load(b->state,p+0x1a0,1,&mode)) return 0;
    if (mode) {
        float dv[3], dw[3], tensor[9];
        if (!body_terms(b,p,dt,dv,dw,tensor) ||
            !get(b,p,&mass,1) || !get(b,p+0x40,v,3) || !get(b,p+0x4c,omega,3)) return 0;
        for (unsigned i=0; i<3; i++) {
            v[i] += dv[i];
            momentum[i] = mass*v[i];
            omega[i] += dw[i];
        }
        world(tensor,omega,momentum+3);
    } else {
        float force[6], impulse[6];
        if (!get(b,p+4,&mass,1) || !get(b,p+0x20,&limit,1) ||
            !get(b,p+0x28,momentum,6) || !get(b,p+0x90,force,6) ||
            !get(b,p+0xa8,impulse,6)) return 0;
        for (unsigned i=0; i<6; i++) momentum[i] = (momentum[i]+impulse[i])+dt*force[i];
        for (unsigned i=0; i<3; i++) v[i] = momentum[i]*mass;
        float squared = dot(v,v);
        if (limit*limit < squared) {
            float scale = cap_scale(limit,squared);
            for (unsigned i=0; i<3; i++) { v[i] *= scale; momentum[i] *= scale; }
        }
    }
    float pos[3], shift[3], delta[3], local[3], inv[3], total[3];
    if (!get(b,p+0x84,pos,3) || !get(b,p+0xc0,shift,3) || !get(b,p+0xcc,delta,3) ||
        !get(b,p+0x60,m,9) || !get(b,p+0x14,inv,3) || !get(b,p+0x24,&limit,1)) return 0;
    local_speed(m,momentum+3,inv,local);
    float squared = dot(local,local);
    if (limit*limit < squared) {
        float inertia[3], h[3], scale = cap_scale(limit,squared);
        if (!get(b,p+8,inertia,3)) return 0;
        for (unsigned i=0; i<3; i++) {
            local[i] *= scale;
            h[i] = local[i]*inertia[i];
        }
        world(m,h,momentum+3);
    }
    world(m,local,omega);
    for (unsigned i=0; i<3; i++) {
        pos[i] = (pos[i]+dt*v[i])+shift[i];
        delta[i] += dt*omega[i];
    }
    if (!put(b,p+0x28,momentum,6) || !put(b,p+0x40,v,3) || !put(b,p+0x4c,omega,3) ||
        !put(b,p+0x84,pos,3) || !rotate(b,p,m,delta)) return 0;

    /* 003F0120: the callback above can change the pending displacement. */
    if (!get(b,p+0xd8,total,3) || !get(b,p+0xc0,shift,3)) return 0;
    for (unsigned i=0; i<3; i++) total[i] += shift[i];
    if (!put(b,p+0xd8,total,3)) return 0;
    for (unsigned i=0x90; i<0xd8; i+=4) if (!b->store_word(b->state,p+i,0)) return 0;
    if (!b->store_small(b->state,p+0x1a0,1,0)) return 0;
    for (unsigned i=0x110; i<0x1a0; i+=4) if (!b->store_word(b->state,p+i,0)) return 0;
    if (!b->load(b->state,p+0x1a8,4,&count) || !b->store_word(b->state,p+0x1a8,count+1)) return 0;
    return (int32_t)(count+1)<=512 || maintain(b,p,m);
}

/* 003F0120. Publish pending linear displacement, clear transient solver
   storage, increment the maintenance counter and periodically rebuild the
   basis. */
int service_reset(const UpdateBus *b, uint32_t p) {
    float total[3], shift[3], m[9];
    uint32_t count;
    if (!b || !b->load || !b->store_word || !b->store_small ||
        !p || (p&3) || p > UINT32_MAX-0x1a8 ||
        !get(b,p+0xd8,total,3) || !get(b,p+0xc0,shift,3))
        return 0;
    for (unsigned i=0; i<3; i++) total[i]+=shift[i];
    if (!put(b,p+0xd8,total,3)) return 0;
    for (unsigned i=0x90; i<0xd8; i+=4)
        if (!b->store_word(b->state,p+i,0)) return 0;
    if (!b->store_small(b->state,p+0x1a0,1,0)) return 0;
    for (unsigned i=0x110; i<0x1a0; i+=4)
        if (!b->store_word(b->state,p+i,0)) return 0;
    if (!b->load(b->state,p+0x1a8,4,&count) ||
        !b->store_word(b->state,p+0x1a8,count+1))
        return 0;
    if ((int32_t)(count+1)>512) {
        if (!get(b,p+0x60,m,9)) return 0;
        if (!maintain(b,p,m)) return 0;
    }
    return 1;
}
