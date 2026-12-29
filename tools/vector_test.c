#include "../native/update.h"

/* One reference case in EE argument order.  Vector words are raw float bits
   so the same fixture drives the Windows host and emulated AArch64 builds.
   kind 1 is 0014D6E0 (six vectors), kind 2 is 0014D8C0 (up to eight). */
typedef struct {
    uint32_t kind, g_null, in[8][4], code, out[3];
} VectorCase;

typedef struct {
    uint32_t code, out[3];
} VectorResult;

typedef union { uint32_t u; float f; } Bits;

/* Output sentinels: a rejected or missed call must leave all three intact. */
#define SENTINEL_S 0xC2FA0000u   /* -125.0f */
#define SENTINEL_D 0x437A0000u   /*  250.0f */
#define SENTINEL_T 0xC47A0000u   /* -1000.0f */

static void words(const uint32_t *bits, float *v) {
    Bits s;
    for (unsigned i=0; i<3; ++i) {
        s.u=bits[i];
        v[i]=s.f;
    }
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_vector(const VectorCase *in, VectorResult *out) {
    float v[8][3];
    float scalar=-125.0f, distance=250.0f, fraction=-1000.0f;
    Bits s, d, f;
    int code;
    if (!in || !out || (in->kind!=1 && in->kind!=2)) return -2;
    if (in->kind==1 && in->g_null) return -2;
    /* Argument 2 (index 1) is unused by both routines. */
    for (unsigned i=0; i<8; ++i)
        if (i!=1) words(in->in[i],v[i]);
    if (in->kind==1)
        code=geometry_vector_triangle(v[0],v[2],v[3],v[4],v[5],v[6],
                                      &scalar,&distance,&fraction);
    else
        code=geometry_vector_quad(v[0],v[2],v[3],v[4],v[5],v[6],
                                  in->g_null ? 0 : v[7],&scalar,&distance,&fraction);
    s.f=scalar; d.f=distance; f.f=fraction;
    if (code) {
        if (s.u!=SENTINEL_S || d.u!=SENTINEL_D || f.u!=SENTINEL_T) return -3;
    } else {
        out->out[0]=s.u; out->out[1]=d.u; out->out[2]=f.u;
    }
    out->code=(uint32_t)code;
    return 0;
}

/* Host-side rejection checks that do not depend on the guest reference.
   Returns the number of failed checks. */
#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_vector_malformed(void) {
    /* Triangle B=(0,0,0), E=(1,0,0), F=(0,0,-1); the segment runs from
       (0.2, 1, -0.2) to (0.2, -1, -0.2) and crosses the plane at half. */
    const float a[3]={0.2f,1,-0.2f}, d[3]={0.2f,-1,-0.2f}, n[3]={0,1,0}, b[3]={0,0,0};
    const float e[3]={1,0,0}, f[3]={0,0,-1}, g[3]={1,0,-1}, big[3]={3e38f,3e38f,3e38f};
    const float a2[3]={0.7f,1,-0.9f}, d2[3]={0.7f,-1,-0.9f};
    const float inf[3]={1.0f/0.0f,0,0}, tri[3][3]={{0,0,0},{1,0,0},{0,0,-1}};
    float s, p, t;
    int failures=0, code;
    code=geometry_vector_triangle(a,d,n,b,e,f,&s,&p,&t);
    failures+=code!=0 || s!=1.0f || p!=-1.0f || t!=0.5f;
    failures+=geometry_vector_triangle(0,d,n,b,e,f,&s,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,0,n,b,e,f,&s,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,0,b,e,f,&s,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,n,0,e,f,&s,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,n,b,0,f,&s,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,n,b,e,0,&s,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,n,b,e,f,0,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,n,b,e,f,&s,0,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,n,b,e,f,&s,&p,0)!=-1;
    failures+=geometry_vector_triangle(inf,d,n,b,e,f,&s,&p,&t)!=-1;
    failures+=geometry_vector_triangle(a,d,n,b,e,big,&s,&p,&t)!=-1;
    /* A product sum that overflows on the host rejects the input. */
    failures+=geometry_vector_triangle(a,d,big,b,e,f,&s,&p,&t)!=-1;
    /* The quad variant with no fourth vertex matches the triangle result. */
    code=geometry_vector_quad(a,d,n,b,e,f,0,&s,&p,&t);
    failures+=code!=0 || s!=1.0f || p!=-1.0f || t!=0.5f;
    failures+=geometry_vector_quad(a,d,n,b,e,f,inf,&s,&p,&t)!=-1;
    /* (0.7, 0, -0.9) lies in B,F,G only: the second triangle must hit. */
    code=geometry_vector_quad(a2,d2,n,b,e,f,g,&s,&p,&t);
    failures+=code!=0 || s!=1.0f || p!=-1.0f || t!=0.5f;
    failures+=geometry_triangle_test(0,a,d,n,tri,&s,&t)!=0 || s!=1.0f || t!=0.5f;
    return failures;
}
