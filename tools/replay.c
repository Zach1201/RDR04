#include "../native/runtime.h"

/* Same binary stream on Windows and Android. The ARM entry has no libc,
   filesystem or dynamic loader dependency. */
#ifdef __aarch64__
static long io(long call, long fd, void *p, unsigned n) {
    register long x0 __asm__("x0")=fd;
    register void *x1 __asm__("x1")=p;
    register long x2 __asm__("x2")=n;
    register long x8 __asm__("x8")=call;
    __asm__ volatile("svc 0" : "+r"(x0) : "r"(x1),"r"(x2),"r"(x8) : "memory","cc");
    return x0;
}
#else
#include <stdio.h>
#include <fcntl.h>
#include <io.h>
static long io(long call, long fd, void *p, unsigned n) {
    (void)fd;
    return (long)(call==63 ? fread(p,1,n,stdin) : fwrite(p,1,n,stdout));
}
#endif

static int exact(long call, void *p, unsigned n) {
    while (n) {
        long got=io(call,call-63,p,n);
        if (got==-4) continue;
        if (got<=0 || (unsigned long)got>n) return 0;
        p=(uint8_t *)p+got;
        n-=(unsigned)got;
    }
    return 1;
}

static uint8_t ram[GUEST_BYTES];
static Runtime rt;
typedef struct {
    float dt, impulse[3];
    uint32_t size;
    uint8_t packet[20];
} Frame;
_Static_assert(sizeof(Frame)==40,"frame layout");

static int run(void) {
    uint32_t header[3];
    if (!exact(63,header,12) || header[0]!=0x31524452 || !header[2] || header[2]>1000000) return 1;
    if (!exact(63,ram+GUEST_IMAGE,IMAGE_BYTES)) return 2;
    if (!runtime_init(&rt,ram,sizeof ram,header[1])) return 3;
    for (unsigned i=0; i<header[2]; i++) {
        Frame frame;
        if (!exact(63,&frame,sizeof frame) || frame.size>20) return 4;
        if (!runtime_tick(&rt,frame.dt,frame.packet,frame.size,frame.impulse)) return 5;
        uint32_t out[16]={rt.clock.iterations,rt.body_calls,rt.record_calls,rt.moves};
        const uint32_t fields[]={0x73b8fc,0x73b908,rt.records+0x144,rt.records+0x148,
                                 rt.records+0x14c,rt.records+0x268,0x770d30,0x4f7df0};
        for (unsigned j=0; j<8; j++)
            if (!rt.bus.load(&rt,fields[j],4,out+4+j)) return 6;
        out[12]=rt.queries;
        for (unsigned j=0; j<3; j++) {
            union {float f; uint32_t u;} value={rt.center[j]};
            out[13+j]=value.u;
        }
        if (!exact(64,out,sizeof out)) return 7;
    }
    return exact(64,ram+ARENA,rt.used-ARENA) ? 0 : 8;
}

#ifdef __aarch64__
__attribute__((noreturn)) void _start(void) {
    io(93,run(),0,0);
    __builtin_unreachable();
}
#else
int main(void) {
    if (_setmode(_fileno(stdin),_O_BINARY)<0 || _setmode(_fileno(stdout),_O_BINARY)<0) return 9;
    return run();
}
#endif
