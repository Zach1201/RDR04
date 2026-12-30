/*
 * Fixtures for scene_query (002BF168).
 *
 * Default mode runs hand-derived cases from the listing and exits nonzero
 * on the first mismatch. --differential reads scenario lines on stdin, runs
 * each through scene_query with the same scripted services, and prints one
 * result line per scenario for check_scene_query.py to compare against the
 * MIPS interpreter. Nothing here needs the ISO or the stage 2 image.
 */
#ifndef ARM_PROBE
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#endif
#include "../native/update.h"

#define RAM 0x10000u
#ifdef ARM_PROBE
static uint8_t *ram;
#else
static uint8_t ram[RAM];
#endif
static uint32_t fail_store; /* word store that must fail ... */
static unsigned fail_after;  /* ... after this many stores to that address */
static unsigned stores;

static int bus_load(void *state, uint32_t p, unsigned n, uint32_t *v) {
    (void)state;
    if ((n!=1 && n!=2 && n!=4) || (p&(n-1)) || p>RAM-n) return 0;
    *v=0;
    for (unsigned i=0; i<n; i++) *v|=(uint32_t)ram[p+i]<<(8*i);
    return 1;
}
static int bus_store(void *state, uint32_t p, unsigned n, uint32_t v) {
    (void)state;
    if ((n!=1 && n!=2 && n!=4) || (p&(n-1)) || p>RAM-n) return 0;
    if (n==4) { stores++; if (p==fail_store && !fail_after--) return 0; }
    for (unsigned i=0; i<n; i++) ram[p+i]=(uint8_t)(v>>(8*i));
    return 1;
}
static int bus_word(void *state, uint32_t p, uint32_t v) { return bus_store(state,p,4,v); }
#ifdef ARM_PROBE
static UpdateBus bus;
#else
static UpdateBus bus={0,bus_load,0,bus_word,bus_store};

static void put(uint32_t p, uint32_t v) { bus_store(0,p,4,v); }
static void putf(uint32_t p, float f) { union {float f; uint32_t u;} x={f}; put(p,x.u); }
#endif
static uint32_t get(uint32_t p) { uint32_t v; bus_load(0,p,4,&v); return v; }

/* Scripted services. They mirror the models in check_scene_query.py. */
typedef struct { uint32_t accept, fraction; } Step;
typedef struct {
    uint32_t mask[4], count[4], object[4][16];
    Step step[64];
    unsigned steps, narrow, notify;
    uint32_t notified[64][2], limits[64];
    float local_start[64][3], local_end[64][3];
    int cycle, publish_fail, ignore_limit, list, index;
} Script;
#ifndef ARM_PROBE
static Script script;

static void reset(void) { memset(&script,0,sizeof script); bus.state=&script; fail_store=0; fail_after=0; stores=0; }
#endif
static int h_prepare(void *s, uint32_t m, const float a[3], const float b[3]) {
    (void)s;(void)m;(void)a;(void)b; return 1; }
static int h_enumerate(void *state, uint32_t m, uint32_t mask, uint32_t *budget, SceneCandidate *c) {
    Script *s=state; (void)m; (void)budget; /* scene_query charges the budget */
    if (s->cycle) { c->list=0; c->index=s->index++; c->object=s->object[0][0]; return 1; }
    for (;;) {
        if (s->list>3) return 0;
        if (!(s->mask[s->list]&mask) || s->count[s->list]<=0 || (unsigned)s->index>=s->count[s->list]) {
            s->list++; s->index=0; continue;
        }
        c->list=(uint32_t)s->list; c->index=(uint32_t)s->index;
        c->object=s->object[s->list][s->index++];
        return 1;
    }
}
static uint32_t bits_of(float f) { union {float f; uint32_t u;} x={f}; return x.u; }
static float float_of(uint32_t u) { union {uint32_t u; float f;} x={u}; return x.f; }
static int h_narrow(void *state, uint32_t object, uint32_t receiver, const float ls[3],
                    const float le[3], float limit, GeometryResult *r) {
    Script *s=state; (void)object; (void)receiver;
    Step step={0,0};
    if (s->narrow<64) {
        s->limits[s->narrow]=bits_of(limit);
        for (unsigned i=0; i<3; i++) { s->local_start[s->narrow][i]=ls[i]; s->local_end[s->narrow][i]=le[i]; }
    }
    if (s->narrow<s->steps) step=s->step[s->narrow];
    s->narrow++;
    /* 001A28A4: limit < t rejects; an accepted face stores t at +1C. */
    if (!step.accept || (!s->ignore_limit && limit<float_of(step.fraction))) return 0;
    r->fraction=float_of(step.fraction);
    r->scalar=-0.75f; r->flag=0x5a;
    for (unsigned i=0;i<3;i++) {
        r->point[i]=ls[i]+(le[i]-ls[i])*r->fraction;
        r->vector[i]=(float)(i+1);
    }
    return 1;
}
static int h_publish(void *state, uint32_t out, uint32_t object,
                     const GeometryResult *r) {
    Script *s=state;
    if (s->publish_fail==1) return 0;
    if (s->publish_fail==2) { bus_word(0,out,object); return 0; }
    return scene_publish(&bus,out,object,r);
}
static int h_notify(void *state, uint32_t m, uint32_t list, uint32_t index) {
    Script *s=state; (void)m;
    if (s->notify<64) { s->notified[s->notify][0]=list; s->notified[s->notify][1]=index; }
    s->notify++;
    return 1;
}
static int h_post(void *s, uint32_t out, uint32_t published) { (void)s;(void)out;(void)published; return 1; }
static int h_finish(void *s, uint32_t m) { (void)s;(void)m; return 1; }
#define MANAGER 0x1000u
#define OUT 0x2000u
#ifdef ARM_PROBE
/* The driver supplies zeroed Script storage, a 64 KiB bus and 581 output words. */
int probe_scene(Script *s, uint8_t *memory, const float segment[6],
                uint32_t mask, uint32_t budget, uint32_t *out) {
    SceneQueryHooks hooks;
    ram=memory;
    bus.state=s; bus.load=bus_load; bus.store_word=bus_word; bus.store_small=bus_store;
    hooks.prepare=h_prepare; hooks.enumerate=h_enumerate; hooks.narrow=h_narrow;
    hooks.publish=h_publish; hooks.notify=h_notify; hooks.post=h_post; hooks.finish=h_finish;
    for (unsigned i=0;i<4;i++) if (s->count[i]>16) return 0;
    if (s->steps>64) return 0;
    int status=scene_query(&bus,MANAGER,mask,segment,segment+3,OUT,&budget,&hooks);
    if (status<0 || s->narrow>64 || s->notify>64) return 0;
    *out++=status; *out++=get(OUT); *out++=get(OUT+0x1c);
    *out++=s->narrow; *out++=s->notify;
    for (unsigned i=0;i<s->notify;i++) {
        *out++=s->notified[i][0]; *out++=s->notified[i][1];
    }
    for (unsigned i=0;i<s->narrow;i++) {
        *out++=s->limits[i];
        for (unsigned j=0;j<3;j++) *out++=bits_of(s->local_start[i][j]);
        for (unsigned j=0;j<3;j++) *out++=bits_of(s->local_end[i][j]);
    }
    return 1;
}
#else
static SceneQueryHooks hooks={h_prepare,h_enumerate,h_narrow,h_publish,h_notify,h_post,h_finish};
#define PARENT 0x3000u
#define SHAPE 0x3100u
#define RECEIVER 0x3200u
#define OBJECT 0x4000u

static uint32_t object_at(uint32_t address, float rows[3][3], const float position[3]) {
    put(address+4,PARENT);
    for (unsigned i=0; i<3; i++)
        for (unsigned j=0; j<3; j++) putf(address+0x10+12*i+4*j,rows[i][j]);
    for (unsigned i=0; i<3; i++) putf(address+0x34+4*i,position[i]);
    return address;
}
static void identity(float rows[3][3], float position[3]) {
    for (unsigned i=0; i<3; i++) {
        for (unsigned j=0; j<3; j++) rows[i][j]=i==j;
        position[i]=0;
    }
}
static void setup(void) {
    float rows[3][3], position[3];
    memset(ram,0,sizeof ram);
    reset();
    put(PARENT+12,RECEIVER);
    identity(rows,position);
    object_at(OBJECT,rows,position);
    script.mask[0]=1; script.count[0]=1; script.object[0][0]=OBJECT;
    put(OUT,0xdeadbeefu); put(OUT+0x1c,0xdeadbeefu);
    stores=0;
}

static int failures;
static void expect(const char *name, int ok, const char *detail) {
    printf("%s %s: %s\n", ok ? "PASS" : "FAIL", name, detail);
    if (!ok) failures++;
}

static void run_cases(void) {
    float rows[3][3], position[3];
    uint32_t budget;
    int r;

    /* Valid hit: one candidate, accepted at 0.5. */
    setup();
    script.steps=1; script.step[0].accept=1; script.step[0].fraction=0x3f000000u;
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("valid hit", r==1 && get(OUT)==OBJECT && get(OUT+4)==0x3f000000u &&
           get(OUT+8)==0x3f000000u && get(OUT+0xc)==0x3f000000u &&
           get(OUT+0x10)==0x3f800000u && get(OUT+0x14)==0x40000000u &&
           get(OUT+0x18)==0x40400000u && get(OUT+0x1c)==0x3f000000u &&
           get(OUT+0x20)==0xbf400000u && get(OUT+0x28)==0x5au &&
           script.notify==1 && script.notified[0][0]==0 && script.notified[0][1]==0,
           "return 1, published point/vector/scalar/status and receiver");

    /* Valid miss: the only candidate is rejected. */
    setup();
    script.steps=1;
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("valid miss", r==0 && get(OUT)==0 && get(OUT+0x1c)==0x40000000u && script.notify==0,
           "return 0, cleared word, limit stays 2.0, no publication");

    /* Nearest of three in list order 0.8, 0.3, 0.5: all are tested, the
       limit handed to the third is 0.3 so it is rejected. */
    setup();
    identity(rows,position);
    object_at(OBJECT+0x100,rows,position); object_at(OBJECT+0x200,rows,position);
    script.count[0]=3; script.object[0][1]=OBJECT+0x100; script.object[0][2]=OBJECT+0x200;
    script.steps=3; script.step[0].accept=script.step[1].accept=script.step[2].accept=1;
    script.step[0].fraction=0x3f4ccccdu; script.step[1].fraction=0x3e99999au;
    script.step[2].fraction=0x3f000000u;
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("nearest of three", r==1 && script.narrow==3 && script.notify==2 &&
           script.limits[0]==0x40000000u && script.limits[1]==0x3f4ccccdu &&
           script.limits[2]==0x3e99999au && get(OUT+0x1c)==0x3e99999au &&
           script.notified[1][1]==1,
           "limits 2.0, 0.8, 0.3; second candidate published; third rejected");
    /* Same fractions in order 0.3, 0.8, 0.5: only the first publishes. */
    setup();
    object_at(OBJECT+0x100,rows,position); object_at(OBJECT+0x200,rows,position);
    script.count[0]=3; script.object[0][1]=OBJECT+0x100; script.object[0][2]=OBJECT+0x200;
    script.steps=3; script.step[0].accept=script.step[1].accept=script.step[2].accept=1;
    script.step[1].fraction=0x3f4ccccdu; script.step[0].fraction=0x3e99999au;
    script.step[2].fraction=0x3f000000u;
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("nearest first", r==1 && script.narrow==3 && script.notify==1 && get(OUT+0x1c)==0x3e99999au,
           "later candidates still receive the narrowed limit");

    /* Candidate rejection: a rejected candidate publishes nothing and the
       loop reaches the later hit. */
    setup();
    object_at(OBJECT+0x100,rows,position);
    script.count[0]=2; script.object[0][1]=OBJECT+0x100;
    script.steps=2; script.step[1].accept=1; script.step[1].fraction=0x3f000000u;
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("candidate rejection", r==1 && script.narrow==2 && script.notify==1 &&
           script.notified[0][1]==1 && get(OUT+0x1c)==0x3f000000u,
           "index 0 skipped, index 1 published");

    /* List masks combine with the caller mask by AND (002BF324). */
    setup();
    script.mask[0]=2; script.mask[1]=1; script.count[1]=1; script.object[1][0]=OBJECT;
    script.steps=1; script.step[0].accept=1; script.step[0].fraction=0x3f000000u;
    budget=16; r=scene_query(&bus,MANAGER,0x1,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("list mask", r==1 && script.narrow==1 && script.notified[0][0]==1,
           "list 0 is masked off, list 1 supplies the candidate");

    /* Invalid targets fail before any write. */
    setup();
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},0,&budget,&hooks);
    expect("invalid target: null output", r==-1 && stores==0, "no store");
    setup();
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT+2,&budget,&hooks);
    expect("invalid target: misaligned output", r==-1 && stores==0, "no store");
    setup();
    budget=16; r=scene_query(&bus,0,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("invalid target: null manager", r==-1 && stores==0, "no store");
    setup();
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,0.0f/0.0f},OUT,&budget,&hooks);
    expect("invalid target: NaN endpoint", r==-1 && stores==0, "no store");
    setup();
    { SceneQueryHooks broken=hooks; broken.narrow=0;
      budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&broken); }
    expect("invalid target: missing hook", r==-1 && stores==0, "no store");

    /* Malformed candidates: object+4 and parent+0C are dereferenced by the
       original without checks; the native path fails closed. */
    setup();
    put(OBJECT+4,0);
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("malformed: null parent", r==-1 && script.narrow==0 && get(OUT)==0, "rejected before narrow phase");
    setup();
    put(PARENT+12,0);
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("malformed: null receiver", r==-1 && script.narrow==0, "rejected before narrow phase");
    setup();
    put(OBJECT+0x34,0x7fc00000u);
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("malformed: NaN position", r==-1 && script.narrow==0, "rejected before narrow phase");
    setup();
    script.steps=1; script.step[0].accept=1; script.step[0].fraction=0x40000000u; /* 2.0 > 1 */
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("malformed: fraction outside [0,1]", r==-1 && script.notify==0, "contract violation");
    setup();
    identity(rows,position); object_at(OBJECT+0x100,rows,position);
    script.count[0]=2; script.object[0][1]=OBJECT+0x100;
    script.steps=2; script.step[0].accept=1; script.step[0].fraction=0x3e99999au;
    script.step[1].accept=1; script.step[1].fraction=0x3f000000u;
    script.ignore_limit=1; /* a hook that breaks the +58 contract */
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("malformed: fraction above limit", r==-1 && script.notify==1, "second acceptance rejected");

    /* Cyclic enumeration: bounded only by the budget. */
    setup();
    script.cycle=1;
    budget=50; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("cyclic candidates", r==-1 && script.narrow==50 && budget==0 && get(OUT)==0,
           "50 candidates, then budget exhaustion");

    /* Budget exhaustion before and after a publication. */
    setup();
    budget=0; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("budget: exhausted at entry", r==-1 && stores==0 && get(OUT)==0xdeadbeefu, "no write");
    setup();
    script.steps=1; script.step[0].accept=1; script.step[0].fraction=0x3f000000u;
    budget=1; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("budget: exhausted after publication", r==-1 && budget==0 && get(OUT)==OBJECT,
           "the published word is not reported as a hit");

    /* Publication failure is distinct from a miss and from a hit. */
    setup();
    script.steps=1; script.step[0].accept=1; script.step[0].fraction=0x3f000000u;
    script.publish_fail=1;
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("publication: hook fails", r==-1 && get(OUT)==0 && script.notify==0, "no notification");
    setup();
    script.steps=1; script.step[0].accept=1; script.step[0].fraction=0x3f000000u;
    script.publish_fail=2;
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("publication: partial write", r==-1 && get(OUT)==OBJECT && script.notify==0,
           "partial output is discarded through the return value");
    setup();
    script.steps=1; script.step[0].accept=1; script.step[0].fraction=0x3f000000u;
    fail_store=OUT+0x1c; fail_after=1; /* the reset store succeeds, the result copy fails */
    budget=16; r=scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    expect("publication: bus store fails", r==-1 && get(OUT)==0 && script.notify==0,
           "scene_publish reports the failed result copy");
    /* The default publication validates the fraction. */
    setup();
    { GeometryResult bad={{0,0,0},{0,0,0},2.0f,0,0};
      r=scene_publish(&bus,OUT,OBJECT,&bad); }
    expect("publication: rejects fraction 2.0", r==0 && get(OUT)==0xdeadbeefu, "no store");

    /* Object frame: rows at +10/+1C/+28, position at +34, MULA/MADDA/MADD. */
    setup();
    { float rot[3][3]={{0,0,-1},{0,1,0},{1,0,0}}, pos[3]={10,20,30};
      object_at(OBJECT,rot,pos); }
    script.steps=1;
    budget=16; scene_query(&bus,MANAGER,0xf,(float[]){11,21,31},(float[]){13,18,34},OUT,&budget,&hooks);
    expect("object frame", script.narrow==1 && script.local_start[0][0]==-1 &&
           script.local_start[0][1]==1 && script.local_start[0][2]==1 &&
           script.local_end[0][0]==-4 && script.local_end[0][1]==-2 && script.local_end[0][2]==3,
           "start (-1,1,1), end (-4,-2,3) for a 90 degree row basis and (10,20,30)");
    setup();
    { float m[3][3]={{0.5f,0.25f,0.125f},{0.5f,0.25f,0.125f},{0.5f,0.25f,0.125f}}, pos[3]={0,0,0};
      object_at(OBJECT,m,pos); }
    script.steps=1;
    budget=16; scene_query(&bus,MANAGER,0xf,(float[]){1,1,1},(float[]){2,2,2},OUT,&budget,&hooks);
    expect("object frame rounding", script.local_start[0][0]==0.875f && script.local_end[0][0]==1.75f,
           "0.5+0.25+0.125 = 0.875 exactly");

    /* 002BF1F4..2A0: end components within 1e-5 of start become start. */
    setup();
    script.steps=1;
    budget=16; scene_query(&bus,MANAGER,0xf,(float[]){1,2,3},(float[]){1.000001f,7,8},OUT,&budget,&hooks);
    expect("end snap", script.local_end[0][0]==1 && script.local_end[0][1]==7 && script.local_end[0][2]==8,
           "x snapped, y and z kept");

    /* 002B82D8 clears four manager halfwords; 002BF2C0/2C4 reset the output. */
    setup();
    memset(ram+MANAGER,0xa5,0x80);
    budget=16; scene_query(&bus,MANAGER,0xf,(float[]){0,0,0},(float[]){1,1,1},OUT,&budget,&hooks);
    uint8_t expected[0x80];
    memset(expected,0xa5,sizeof expected);
    expected[78]=expected[79]=expected[62]=expected[63]=0;
    expected[44]=expected[45]=expected[24]=expected[25]=0;
    expect("state clears", !memcmp(expected,ram+MANAGER,sizeof expected),
           "only manager +4E +3E +2C +18 cleared");

    printf("%s: %u checks, %u failures\n", failures ? "FAIL" : "PASS", 27u, failures);
}

/* --differential: name qmask start(3) end(3) budget nmem (addr:word)* nsteps (accept:frac)*
   then four lists of "mask count object..." (see check_scene_query.py) */
static char *token(char **p) { /* NUL-terminates one token and advances past it */
    while (**p==' ' || **p=='\t' || **p=='\n') (*p)++;
    if (!**p) return 0;
    char *t=*p;
    while (**p && **p!=' ' && **p!='\t' && **p!='\n') (*p)++;
    if (**p) *(*p)++=0;
    return t;
}
static uint32_t number(char **p, unsigned base) {
    char *t=token(p);
    if (!t) exit(2);
    return (uint32_t)strtoul(t,0,base);
}
static void differential(void) {
    static char line[65536];
    while (fgets(line,sizeof line,stdin)) {
        char *p=line, *t;
        uint32_t qmask, budget, start[3], end[3], nmem, nsteps, i, k;
        float s[3], e[3];
        int r;
        memset(ram,0,sizeof ram);
        reset();
        if (!(t=token(&p)) || !*t) continue;
        qmask=number(&p,16);
        for (i=0; i<3; i++) start[i]=number(&p,16);
        for (i=0; i<3; i++) end[i]=number(&p,16);
        budget=number(&p,10);
        nmem=number(&p,10);
        for (i=0; i<nmem; i++) {
            char *pair=token(&p), *colon=pair ? strchr(pair,':') : NULL;
            if (!colon) exit(2);
            *colon=0;
            put((uint32_t)strtoul(pair,0,16),(uint32_t)strtoul(colon+1,0,16));
        }
        nsteps=number(&p,10);
        if (nsteps>64) exit(2);
        for (i=0; i<nsteps; i++) {
            char *pair=token(&p), *colon=pair ? strchr(pair,':') : NULL;
            if (!colon) exit(2);
            *colon=0;
            script.step[i].accept=(uint32_t)strtoul(pair,0,10);
            script.step[i].fraction=(uint32_t)strtoul(colon+1,0,16);
        }
        script.steps=nsteps;
        for (i=0; i<4; i++) { /* four lists: mask, count, object addresses */
            uint32_t k, n;
            script.mask[i]=number(&p,16);
            n=script.count[i]=number(&p,10);
            if (n>16) exit(2);
            for (k=0; k<n && k<16; k++) script.object[i][k]=number(&p,16);
        }
        for (i=0; i<3; i++) { s[i]=float_of(start[i]); e[i]=float_of(end[i]); }
        r=scene_query(&bus,MANAGER,qmask,s,e,OUT,&budget,&hooks);
        printf("%d %x %x %u %u",r,get(OUT),get(OUT+0x1c),script.narrow,script.notify);
        for (i=0; i<script.notify && i<64; i++)
            printf(" %x:%x",script.notified[i][0],script.notified[i][1]);
        for (i=0; i<script.narrow && i<64; i++) { /* limit, then the object-frame segment words */
            printf(" %x",script.limits[i]);
            for (k=0; k<3; k++) printf(".%x",bits_of(script.local_start[i][k]));
            for (k=0; k<3; k++) printf(".%x",bits_of(script.local_end[i][k]));
        }
        printf("\n");
    }
}

int main(int argc, char **argv) {
    if (argc>1 && !strcmp(argv[1],"--differential")) { differential(); return 0; }
    run_cases();
    return failures!=0;
}
#endif
