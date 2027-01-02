#include "schedule.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr,"line %d: %s\n",__LINE__,#expr); return 1; } } while (0)

enum { H1=0x1000, H2=0x1100, P1=0x2000, P2=0x2200,
       FRAME=0x4f7e0c, DELTA=0x4f7df0, DT=0x3d800000 }; /* 1/16 */
static unsigned char memory[0x510000];
static UpdateBus bus;
static uint32_t holders[4], bodies[4], times[4], calls, steps, writes;
static uint32_t reject, corrupt;

static int load(void *state, uint32_t p, unsigned n, uint32_t *value) {
    (void)state;
    if ((n!=1 && n!=2 && n!=4) || (p&(n-1)) || p>sizeof memory-n) return 0;
    *value=0;
    for (unsigned i=0; i<n; ++i) *value|=(uint32_t)memory[p+i]<<(8*i);
    return 1;
}

static int store(void *state, uint32_t p, unsigned n, uint32_t value) {
    uint32_t old;
    if (!load(state,p,n,&old)) return 0;
    ++writes;
    for (unsigned i=0; i<n; ++i) memory[p+i]=(unsigned char)(value>>(8*i));
    return 1;
}

static int word(void *state, uint32_t p, uint32_t value) {
    return store(state,p,4,value);
}

static int dispatch(void *state, uint32_t target, uint32_t p, uint32_t arg) {
    if (target==0x2b7030 && calls<4 && !arg) {
        holders[calls++]=p;
        if (p==reject || !step_holder(&bus,p)) return 0;
        if (corrupt) return word(state,corrupt,0);
        return 1;
    }
    if (target==0x3ede40 && steps<4) {
        float seconds;
        memcpy(&seconds,&arg,sizeof seconds);
        bodies[steps]=p;
        times[steps++]=arg;
        return integrate_body(&bus,p,seconds);
    }
    return 0;
}

static void reset(void) {
    memset(memory+H1,0,0x1400);
    word(NULL,FRAME,7);
    word(NULL,DELTA,DT);
    word(NULL,0x507514,0x2b7030);
    word(NULL,0x5071a4,0x2b7030);
    word(NULL,0x50c888,0x3edd08);
    word(NULL,0x50c88c,0x3ede40);
    word(NULL,0x50c890,0x3eea88);
    for (unsigned i=0; i<2; ++i) {
        uint32_t h=i ? H2 : H1, p=i ? P2 : P1;
        word(NULL,h+0x8c,i ? 0x507198 : 0x507508);
        word(NULL,h+12,p);
        word(NULL,h+16,p+0x60);
        word(NULL,p+0x1ac,0x50c868);
        word(NULL,p+4,0x3f800000); /* inverse mass 1 */
        word(NULL,p+0x20,0x41200000);
        word(NULL,p+0x28,0x3f800000); /* unit X momentum */
    }
    word(NULL,P2+0x1a4,DT-0x800000); /* consume half the delta */
    calls=steps=writes=reject=corrupt=0;
}

int main(void) {
    bus=(UpdateBus){NULL,load,dispatch,word,store};
    PhysicsEvent events[]={{0,H2,P2},{1,H1,P1},{2,H2,P2}};
    PhysicsSchedule s={7,DT,events,3};
    uint32_t budget=3;
    reset();
    CHECK(replay_physics(&bus,&s,&budget) && !budget);
    CHECK(calls==3 && holders[0]==H2 && holders[1]==H1 && holders[2]==H2);
    CHECK(steps==3 && bodies[0]==P2 && bodies[1]==P1 && bodies[2]==P2);
    CHECK(times[0]==DT-0x800000 && times[1]==DT && times[2]==DT);
    CHECK(physics_word(&bus,P1+0x84,DT) && physics_word(&bus,P2+0x84,0x3dc00000));

    reset();
    budget=2;
    CHECK(!replay_physics(&bus,&s,&budget) && budget==2);
    budget=3;
    CHECK(!replay_physics(NULL,&s,&budget) && !replay_physics(&bus,NULL,&budget));
    CHECK(!replay_physics(&bus,&s,NULL));
    s.events=NULL;
    CHECK(!replay_physics(&bus,&s,&budget));
    s.count=0;
    CHECK(replay_physics(&bus,&s,&budget) && budget==3 && !calls && !writes);
    s.events=events;
    s.count=PHYSICS_MAX_EVENTS+1;
    budget=UINT32_MAX;
    CHECK(!replay_physics(&bus,&s,&budget));
    budget=s.count=3;
    s.frame=8;
    CHECK(!replay_physics(&bus,&s,&budget));
    s.frame=7;
    s.delta_bits=DT+1;
    CHECK(!replay_physics(&bus,&s,&budget));
    s.delta_bits=DT;
    events[2].ordinal=1;
    CHECK(!replay_physics(&bus,&s,&budget));
    events[2]=(PhysicsEvent){2,H2,P1};
    CHECK(!replay_physics(&bus,&s,&budget));
    events[2]=(PhysicsEvent){2,UINT32_MAX-3,P2};
    CHECK(!replay_physics(&bus,&s,&budget));
    events[2]=(PhysicsEvent){2,H2,P2};
    CHECK(!calls && !writes && budget==3);

    const uint32_t invalid[]={0,0x80000000,0xbf800000,0x7f800000,0x7fc00000};
    for (unsigned i=0; i<sizeof invalid/sizeof *invalid; ++i) {
        s.delta_bits=invalid[i];
        word(NULL,DELTA,s.delta_bits);
        CHECK(!replay_physics(&bus,&s,&budget) && !calls && budget==3);
    }
    s.delta_bits=DT;
    const uint32_t bad[]={H1+0x8c,0x507514,P1+0x1ac,0x50c888,0x50c88c,0x50c890};
    for (unsigned i=0; i<sizeof bad/sizeof *bad; ++i) {
        reset();
        word(NULL,bad[i],0x468b18);
        CHECK(!replay_physics(&bus,&s,&budget) && !calls && writes==1 && budget==3);
    }
    reset();
    reject=H1;
    CHECK(!replay_physics(&bus,&s,&budget) && calls==2 && steps==1 && budget==1);
    reset();
    corrupt=H1+12;
    budget=3;
    CHECK(!replay_physics(&bus,&s,&budget) && calls==1 && budget==2);
    reset();
    corrupt=DELTA;
    budget=3;
    CHECK(!replay_physics(&bus,&s,&budget) && calls==1 && budget==2);
    reset();
    word(NULL,FRAME,0);
    word(NULL,H2+12,0);
    events[0].body=s.frame=0;
    s.count=1;
    CHECK(replay_physics(&bus,&s,&budget) && calls==1 && !steps && budget==1);
    puts("physics schedule: passed");
    return 0;
}
