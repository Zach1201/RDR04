#include "loader.h"

enum { TEXT=0x800000, INPUT=TEXT+0x600, OUTPUT=0x100000,
       STACK=0x1f00000, FRAME=STACK-16, MAX_STEPS=500000000 };
typedef struct {
    LoaderScratch *work;
    uint32_t r[32], pc, next, source, dest, steps;
    uint8_t frame[16];
} Decoder;

static uint32_t word(const uint8_t *p) {
    return p[0] | p[1]<<8 | p[2]<<16 | (uint32_t)p[3]<<24;
}

/* The only legal reads are the private stack frame, the next compressed
   byte, or a byte already produced. There is no general guest address map. */
static int get_byte(Decoder *d,uint32_t addr,uint32_t *value) {
    if (addr>=FRAME && addr<STACK) *value=d->frame[addr-FRAME];
    else if (addr>=OUTPUT && addr<d->dest) *value=d->work->image[addr-OUTPUT];
    else if (addr==d->source && addr<TEXT+LOADER_SEGMENT)
        *value=d->work->segment[d->source++-TEXT];
    else return 0;
    return 1;
}

static int step(Decoder *d) {
    if (++d->steps>MAX_STEPS || d->pc<TEXT || d->pc>=TEXT+1496 || (d->pc&3)) return 0;
    uint32_t w=word(d->work->segment+(d->pc-TEXT)),op=w>>26;
    uint32_t *r=d->r,s=r[(w>>21)&31],t=(w>>16)&31,v=r[t],rd=(w>>11)&31;
    uint32_t imm=(uint32_t)(int16_t)w,addr=s+imm,shift=(w>>6)&31;
    uint32_t after=d->next+4;
    switch (op) {
    case 0:
        switch (w&63) {
        case 0: r[rd]=v<<shift; break;
        case 2: r[rd]=v>>shift; break;
        case 8: after=s; break;
        case 10: if (!v) r[rd]=s; break;
        case 11: if (v) r[rd]=s; break;
        case 33: case 45: r[rd]=s+v; break;
        case 35: r[rd]=s-v; break;
        case 38: r[rd]=s^v; break;
        case 43: r[rd]=s<v; break;
        default: return 0;
        }
        break;
    case 2: case 3:
        if (op==3) r[31]=d->pc+8;
        after=((d->pc+4)&0xf0000000u)|((w&0x3ffffff)<<2);
        break;
    case 4: case 5: case 21:
        if ((s==v)==(op==4)) after=d->pc+4+(imm<<2);
        else if (op==21) { d->next+=4; after+=4; } /* annul BNEL slot */
        break;
    case 9: r[t]=addr; break;
    case 11: r[t]=s<imm; break;
    case 12: r[t]=s&(w&65535); break;
    case 15: r[t]=w<<16; break;
    case 35:
        if (addr!=FRAME) return 0;
        r[t]=word(d->frame);
        break;
    case 36:
        if (!get_byte(d,addr,&r[t])) return 0;
        break;
    case 40:
        if (addr>=FRAME && addr<STACK) d->frame[addr-FRAME]=(uint8_t)v;
        else if (addr==d->dest && addr<OUTPUT+LOADER_IMAGE)
            d->work->image[d->dest++-OUTPUT]=(uint8_t)v;
        else return 0;
        break;
    case 43:
        if (addr!=FRAME) return 0;
        for (unsigned i=0;i<4;i++) d->frame[i]=(uint8_t)(v>>(8*i));
        break;
    default: return 0;
    }
    r[0]=0;
    d->pc=d->next;
    d->next=after;
    return 1;
}

static int overlaps(const void *p,uintptr_t n,const void *q,uintptr_t m) {
    uintptr_t a=(uintptr_t)p,b=(uintptr_t)q;
    return a<=b ? b-a<n : a-b<m;
}

int load_boot_image(const Disc *disc,LoaderScratch *scratch,BootImage *out) {
    Extent file;
    uint8_t h[84];
    if (!scratch || !out || overlaps(scratch,sizeof *scratch,out,sizeof *out) ||
        !iso_find(disc,"SLUS_205.00",&file) ||
        file.size<0x1000+LOADER_SEGMENT || file.start>disc->size ||
        file.size>disc->size-file.start ||
        !disc->read(disc->state,file.start,h,sizeof h) ||
        word(h)!=0x464c457f || h[4]!=1 || h[5]!=1 || h[6]!=1 ||
        word(h+16)!=0x80002 || word(h+20)!=1 || word(h+24)!=TEXT+8 ||
        word(h+28)!=52 || word(h+40)!=0x00200034 || (word(h+44)&65535)!=1 ||
        word(h+52)!=1 || word(h+56)!=0x1000 || word(h+60)!=TEXT ||
        word(h+68)!=LOADER_SEGMENT || word(h+72)!=LOADER_SEGMENT ||
        !disc->read(disc->state,file.start+0x1000,scratch->segment,LOADER_SEGMENT)) return 0;
    Decoder d;
    d.work=scratch;
    for (unsigned i=0;i<32;i++) d.r[i]=0;
    for (unsigned i=0;i<16;i++) d.frame[i]=0;
    d.pc=TEXT+8; d.next=TEXT+12; d.steps=0;
    d.source=INPUT; d.dest=OUTPUT;
    while (d.pc!=TEXT+0x28) if (!step(&d)) return 0;
    if (d.r[4]!=INPUT || d.r[5]!=OUTPUT || d.r[29]!=STACK) return 0;
    while (d.pc!=TEXT+0x20) if (!step(&d)) return 0;
    if (d.source!=TEXT+LOADER_SEGMENT || d.dest!=OUTPUT+LOADER_IMAGE ||
        d.r[29]!=STACK || d.r[31]!=d.pc || word(d.frame)!=d.source ||
        d.r[2]!=LOADER_IMAGE || d.r[8]!=d.dest || d.r[13]!=OUTPUT ||
        !step(&d) || d.pc!=TEXT+0x24 || d.next!=OUTPUT+8 ||
        !step(&d) || d.pc!=OUTPUT+8 || !word(scratch->image+8)) return 0;
    *out=(BootImage){scratch->image,LOADER_IMAGE,OUTPUT,d.pc,d.steps};
    return 1;
}

/* Each address pair is a LUI followed by ADDIU to the same register. */
static int address_pair(const uint8_t *code,unsigned high,unsigned low,unsigned reg,
                        uint32_t expected) {
    uint32_t a=word(code+high),b=word(code+low);
    return (a>>16)==(0x3c00u|reg) && (b>>16)==(0x2400u|(reg<<5)|reg) &&
           (a<<16)+(uint32_t)(int16_t)b==expected;
}

int prepare_boot_memory(const BootImage *image,uint8_t *guest,uint32_t bytes,
                        BootRequest *request) {
    /* The comparison follows the store and precedes the delay-slot
       increment. The first aligned address >= the bound is also cleared. */
    enum { GLOBAL=0x4f6d00, FIRST=0x54a000, LIMIT=0x7a26cc,
           END=((LIMIT+15)&~15)+16 };
    if (!image || !image->image || image->size!=LOADER_IMAGE ||
        image->address!=OUTPUT || image->entry!=OUTPUT+8 ||
        !guest || bytes<END || !request ||
        overlaps(guest,bytes,image,sizeof *image) || overlaps(guest,bytes,image->image,image->size) ||
        overlaps(guest,bytes,request,sizeof *request) ||
        overlaps(request,sizeof *request,image,sizeof *image) ||
        overlaps(request,sizeof *request,image->image,image->size)) return 0;
    const uint8_t *code=image->image;
    if (!address_pair(code,8,12,2,GLOBAL) || word(code+16)!=0xac400000 ||
        !address_pair(code,0x128,0x130,2,FIRST) || !address_pair(code,0x12c,0x134,3,LIMIT) ||
        word(code+0x138)!=0x7c400000 || word(code+0x13c) ||
        word(code+0x140)!=0x0043082b || word(code+0x144) || word(code+0x148) ||
        word(code+0x14c)!=0x1420fffa || word(code+0x150)!=0x24420010 ||
        word(code+0x17c)!=0x0080e02d || word(code+0x180)!=0x2403003c ||
        word(code+0x184)!=12) return 0;
    const uint32_t args[]={0x551ff0,0x1f60000,0x20000,FIRST,0x1001f8};
    for (unsigned i=0;i<5;i++)
        if (!address_pair(code,0x154+4*i,0x168+4*i,4+i,args[i])) return 0;
    for (unsigned i=0;i<LOADER_IMAGE;i++) guest[OUTPUT+i]=code[i];
    for (unsigned i=0;i<4;i++) guest[GLOBAL+i]=0;
    for (unsigned i=FIRST;i<END;i++) guest[i]=0;
    request->pc=OUTPUT+0x184;
    request->number=60;
    request->gp=args[0];
    for (unsigned i=0;i<5;i++) request->args[i]=args[i];
    return 1;
}

int boot_setupthread_request_valid(const BootRequest *request) {
    static const uint32_t args[5]={0x00551ff0,0x01f60000,0x00020000,
                                   0x0054a000,0x001001f8};
    if (!request || request->pc!=0x00100184 || request->number!=60 ||
        request->gp!=args[0]) return 0;
    for (unsigned i=0;i<5;i++) if (request->args[i]!=args[i]) return 0;
    return 1;
}
