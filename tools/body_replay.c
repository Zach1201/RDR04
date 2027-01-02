/* Private offline adapter. One input line per invocation, hexadecimal words:
   pc body dt slot24 slot50 seed_present seed, followed by 108 body words.
   Output: status then, on success, the post-call body. */
#include "update.h"
#if __STDC_HOSTED__
#include <inttypes.h>
#include <stdio.h>
#endif

enum { SIZE = 0x1b0, WORDS = SIZE/4 };
/* Private --motion packet: object, dt, child dt, reserved, 12 parameters,
   then working body, recorded child return, producer output and dispatch
   input. The child implementation is intentionally outside this probe. */
enum { WORK = 16, CHILD = WORK+WORDS, PRODUCED = CHILD+WORDS,
       DISPATCHED = PRODUCED+WORDS, MOTION_PACKET = DISPATCHED+WORDS,
       INTEGRATED_PACKET = MOTION_PACKET+8 };
typedef struct {
    uint32_t base, slot24, slot50, has_seed, seed, missing;
    uint32_t *words;
    UpdateBus bus;
    uint32_t *motion;
    const uint32_t *constraints;
    unsigned phase;
} Replay;

static int mapped(Replay *r, uint32_t a, unsigned n) {
    return (n==1 || n==2 || n==4) && !(a&(n-1)) && a-r->base<=SIZE-n;
}

static int load(void *state, uint32_t a, unsigned n, uint32_t *v) {
    Replay *r = state;
    uint32_t table = r->words[0x1ac/4];
    if (mapped(r, a, n))
        *v = (r->words[(a-r->base)/4] >> (8*(a&3))) & (UINT32_MAX >> (32-8*n));
    else if (r->constraints && n == 4 && !(a&3) && a-r->base >= SIZE && a-r->base < 0x1d0)
        *v = r->constraints[(a-r->base-SIZE)/4];
    else if (r->motion && n == 4 && a == 0x4f7df0 && r->phase == 0) {
        /* Last load before embedded_motion calls step_body. */
        for (unsigned i=0; i<WORDS; ++i) r->motion[PRODUCED+i] = r->words[i];
        r->phase = 1;
        *v = r->motion[1];
    }
    else if (r->motion && n == 1 && a == r->motion[0]+0x37c)
        *v = r->motion[15] & 255;
    else if (r->motion && n == 4 && !(a&3) && a-r->motion[0] >= 0x350 &&
             a-r->motion[0] <= 0x37c)
        *v = r->motion[4+(a-r->motion[0]-0x350)/4];
    else if (n == 4 && a == 0x770d30 && r->has_seed) *v = r->seed;
    else if (n == 4 && a == table + 0x24 && r->slot24) *v = r->slot24;
    else if (n == 4 && a == table + 0x50 && r->slot50) *v = r->slot50;
    else {
        r->missing = a;
        return 0;
    }
    return 1;
}

static int store(void *state, uint32_t a, unsigned n, uint32_t v) {
    Replay *r = state;
    if (mapped(r, a, n)) {
        uint32_t *dest = &r->words[(a-r->base)/4], shift=8*(a&3);
        uint32_t mask = (UINT32_MAX >> (32-8*n)) << shift;
        *dest = (*dest & ~mask) | ((v << shift) & mask);
    }
    else if (n == 4 && a == 0x770d30 && r->has_seed) r->seed = v;
    else return 0;
    return 1;
}

static int word(void *state, uint32_t a, uint32_t v) {
    return store(state, a, 4, v);
}

static float seconds(uint32_t bits) {
    union { uint32_t u; float f; } value={bits};
    return value.f;
}

static int dispatch(void *state, uint32_t target, uint32_t body, uint32_t arg) {
    Replay *r = state;
    if (body != r->base) return 0;
    if (r->motion) {
        if (target != 0x49bb30 || r->phase != 1 || arg != r->motion[2]) return 0;
        for (unsigned i=0; i<WORDS; ++i) r->motion[DISPATCHED+i] = r->words[i];
        r->phase = 2;
        if (r->constraints) {
            float delta[3];
            if (!step_derived_angular(&r->bus,body,seconds(arg),delta)) return 0;
            for (unsigned i=0; i<WORDS; ++i) r->motion[CHILD+i] = r->words[i];
        } else {
            for (unsigned i=0; i<WORDS; ++i) r->words[i] = r->motion[CHILD+i];
        }
        return 1;
    }
    /* Only these two targets are mapped by the driver, each in its own slot. */
    if (target == 0x4bda70) return 1;
    if (target == 0x3ede40) return integrate_body(&r->bus, body, seconds(arg));
    return 0;
}

enum { PACKET = 7+SIZE/4 };

/* --derived adds the two axes and signed counts to a body snapshot.
   The fourth header word is the observed first service PC. */
int probe_derived(uint32_t packet[PACKET+8]) {
    uint32_t next;
    Replay r = {.base=packet[1], .words=packet+7, .constraints=packet+PACKET};
    r.bus = (UpdateBus){&r, load, dispatch, word, store};
    return packet[0] == 0x49bb30 && r.base >= 0x800000 && r.base <= 0x2000000-0x1d0 &&
           packet[PACKET-1] == 0x513d10 &&
           step_derived_pre_service(&r.bus,r.base,seconds(packet[2]),&next) && next == packet[3];
}

static int motion_call(uint32_t *packet, const uint32_t *constraints) {
    uint32_t o = packet[0], budget = 1;
    if (o < 0x800000 || o > 0x2000000-0x398 || (o&3) ||
        !packet[4] || !(packet[15]&255) ||
        packet[WORK+WORDS-1] != 0x513d10 || (!constraints && packet[CHILD+WORDS-1] != 0x513d10))
        return 0;
    Replay r = {.base=o+0x130, .slot24=0x49bb30, .words=packet+WORK, .motion=packet,
                .constraints=constraints, .has_seed=constraints != 0, .seed=packet[3]};
    r.bus = (UpdateBus){&r, load, dispatch, word, store};
    return schedule_motion(&r.bus, o, &budget, 0) && !budget && r.phase == 2;
}

int probe_motion(uint32_t packet[MOTION_PACKET]) {
    return motion_call(packet,0);
}

/* --integrated: seed in header word 3, child is output only, and the
   final eight words are the input axes and signed counts. */
int probe_integrated(uint32_t packet[INTEGRATED_PACKET]) {
    return motion_call(packet,packet+MOTION_PACKET);
}

/* Same in-place packet for the host adapter and freestanding ARM64 probe.
   On failure word zero reports the first unsupported address. */
int probe_body(uint32_t packet[PACKET]) {
    Replay r = {.base=packet[1], .slot24=packet[3], .slot50=packet[4],
                .has_seed=packet[5], .seed=packet[6], .words=packet+7};
    r.bus = (UpdateBus){&r, load, dispatch, word, store};
    int ok;
    switch (packet[0]) {
    case 0x3ed3b8: ok = init_body(&r.bus, r.base); break;
    case 0x3edd08: ok = step_body(&r.bus, r.base, seconds(packet[2])); break;
    case 0x3ee270: ok = step_body_partial(&r.bus, r.base, seconds(packet[2])); break;
    case 0x3ede40: ok = integrate_body(&r.bus, r.base, seconds(packet[2])); break;
    case 0x3efd88: ok = service_angular_cap(&r.bus, r.base); break;
    case 0x3f0048: ok = service_linear_cap(&r.bus, r.base); break;
    case 0x3f0120: ok = service_reset(&r.bus, r.base); break;
    default: ok = 0;
    }
    if (!ok) packet[0] = r.missing;
    return ok;
}

#if __STDC_HOSTED__
#include <string.h>
int main(int argc, char **argv) {
    int motion = argc == 2 && !strcmp(argv[1], "--motion");
    int integrated = argc == 2 && !strcmp(argv[1], "--integrated");
    int derived = argc == 2 && !strcmp(argv[1], "--derived");
    if (argc != 1 && !motion && !integrated && !derived) return 2;
    uint32_t packet[INTEGRATED_PACKET];
    unsigned count = integrated ? INTEGRATED_PACKET : motion ? MOTION_PACKET : derived ? PACKET+8 : PACKET;
    int (*probe)(uint32_t *) = integrated ? probe_integrated : motion ? probe_motion :
                              derived ? probe_derived : probe_body;
    while (scanf("%" SCNx32, packet) == 1) {
        for (unsigned i = 1; i < count; ++i)
            if (scanf("%" SCNx32, packet+i) != 1) return 2;
        if (!probe(packet)) printf("rejected %08" PRIX32, packet[0]);
        else {
            printf("ok");
            for (unsigned i = (motion || integrated) ? WORK : 7; i < count; ++i) printf(" %08" PRIX32, packet[i]);
        }
        putchar('\n');
    }
    return ferror(stdin) || ferror(stdout);
}
#endif
