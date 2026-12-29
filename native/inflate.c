#include "assets.h"

/* RFC 1951, one exact-sized raw stream per compressed entry. No dictionary. */
typedef struct {
    const uint8_t *data;
    uint32_t length, pos, bits;
    unsigned available;
    int error;
} Input;

static unsigned take(Input *in, unsigned n) {
    while (in->available<n) {
        if (in->pos==in->length) { in->error=1; return 0; }
        in->bits|=(uint32_t)in->data[in->pos++]<<in->available;
        in->available+=8;
    }
    unsigned value=in->bits&((1u<<n)-1);
    in->bits>>=n; in->available-=n;
    return value;
}

typedef struct { uint16_t count[16], symbol[288]; } Codes;
static int build(Codes *c, const uint8_t *lengths, unsigned n, int allow_single) {
    uint16_t start[16];
    for (unsigned i=0; i<=15; i++) c->count[i]=0;
    for (unsigned i=0; i<n; i++) c->count[lengths[i]]++;
    int free_codes=1;
    unsigned total=0;
    for (unsigned i=1; i<=15; i++) {
        free_codes=2*free_codes-c->count[i];
        if (free_codes<0) return 0;
        start[i]=(uint16_t)total;
        total+=c->count[i];
    }
    if (free_codes && !(allow_single && total<=1 && total==c->count[1])) return 0;
    for (unsigned i=0; i<n; i++)
        if (lengths[i]) c->symbol[start[lengths[i]]++]=(uint16_t)i;
    return 1;
}
static unsigned decode(Input *in, const Codes *c) {
    unsigned code=0, first=0, index=0;
    for (unsigned len=1; len<=15; len++) {
        code=2*code+take(in,1);
        if (code-first<c->count[len]) return c->symbol[index+(code-first)];
        index+=c->count[len];
        first=2*(first+c->count[len]);
    }
    in->error=1;
    return 0;
}
static int tables(Input *in, unsigned type, Codes *lit, Codes *dist) {
    uint8_t lengths[320];
    if (type==1) {
        for (unsigned i=0; i<288; i++)
            lengths[i]=i<144 ? 8 : i<256 ? 9 : i<280 ? 7 : 8;
        for (unsigned i=288; i<320; i++) lengths[i]=5;
        return build(lit,lengths,288,0) && build(dist,lengths+288,32,0);
    }
    static const uint8_t order[]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    unsigned nl=257+take(in,5);
    unsigned nd=1+take(in,5);
    unsigned nc=4+take(in,4);
    if (nl>286 || nd>30) return 0;
    for (unsigned i=0; i<19; i++) lengths[i]=0;
    for (unsigned i=0; i<nc; i++) lengths[order[i]]=(uint8_t)take(in,3);
    if (in->error || !build(lit,lengths,19,0)) return 0;
    for (unsigned i=0; i<nl+nd;) {
        unsigned code=decode(in,lit), repeat=1;
        if (code==16) {
            if (!i) return 0;
            repeat=3+take(in,2); code=lengths[i-1];
        } else if (code>=17) {
            repeat=code==17 ? 3+take(in,3) : 11+take(in,7);
            code=0;
        }
        if (in->error || repeat>nl+nd-i) return 0;
        while (repeat--) lengths[i++]=(uint8_t)code;
    }
    return lengths[256] && build(lit,lengths,nl,1) && build(dist,lengths+nl,nd,1);
}

int inflate_raw(const uint8_t *data, uint32_t length, uint8_t *out, uint32_t size) {
    if (!data || !out) return 0;
    Input in={data,length,0,0,0,0};
    uint32_t used=0;
    unsigned last;
    do {
        last=take(&in,1);
        unsigned type=take(&in,2);
        if (in.error || type==3) return 0;
        if (!type) {
            in.available=in.bits=0;
            unsigned n=take(&in,16);
            if (take(&in,16)!=(n^65535) || in.error || n>size-used || n>length-in.pos) return 0;
            while (n--) out[used++]=data[in.pos++];
            continue;
        }
        Codes lit, dist;
        if (!tables(&in,type,&lit,&dist)) return 0;
        for (;;) {
            unsigned code=decode(&in,&lit);
            if (in.error || code>285) return 0;
            if (code==256) break;
            if (code<256) {
                if (used==size) return 0;
                out[used++]=(uint8_t)code;
                continue;
            }
            static const uint16_t base[]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,
                                         31,35,43,51,59,67,83,99,115,131,163,195,227,258};
            unsigned n=base[code-257]+take(&in,code<265 || code==285 ? 0 : (code-261)/4);
            unsigned d=decode(&in,&dist);
            if (d>=30 || in.error || n>size-used) return 0;
            unsigned back=d+1;
            if (d>=4) {
                unsigned extra=d/2-1;
                back=1+((2+(d&1))<<extra)+take(&in,extra);
            }
            if (in.error || back>used) return 0;
            while (n--) { out[used]=out[used-back]; used++; }
        }
    } while (!last);
    return used==size && in.pos==length && !in.error;
}
