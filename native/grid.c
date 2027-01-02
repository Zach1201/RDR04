#include "grid_internal.h"
#include <float.h>

/* The bus bounds-checks the mapped guest memory. Keep address arithmetic
   wide until the final access, including for indexed halfword arrays. */
static int read_at(const UpdateBus *bus, uint32_t p, uint64_t off, unsigned n, uint32_t *v) {
    uint64_t address = p + off;
    return p && address + n <= (1ull << 32) && !(address & (n-1)) &&
           bus->load(bus->state, (uint32_t)address, n, v);
}
static int write_at(const UpdateBus *bus, uint32_t p, uint64_t off, unsigned n, uint32_t v) {
    uint64_t address = p + off;
    return p && address + n <= (1ull << 32) && !(address & (n-1)) &&
           bus->store_small(bus->state, (uint32_t)address, n, v & (n == 1 ? 255u : 65535u));
}
static int number(const UpdateBus *bus, uint32_t p, unsigned off, float *v) {
    union { uint32_t u; float f; } value;
    if (!read_at(bus,p,off,4,&value.u)) return 0;
    *v = value.f;
    return *v >= -FLT_MAX && *v <= FLT_MAX;
}

static uint32_t float_bits(float v) {
    union { float f; uint32_t u; } value = {v};
    return value.u;
}

/* 003EDD08 and 003EE270 both expose force + pending to slot +24.
   The partial wrapper restores the original forces after the callee resets
   them. A failed bus write or dispatch invalidates the working snapshot. */
static int body_interval(const UpdateBus *bus, uint32_t body, float seconds, int partial) {
    float offset;
    if (!bus || !bus->load || !bus->store_word || !bus->store_small || !bus->dispatch ||
        body > UINT32_MAX-0x1af || !number(bus,body,0x1a4,&offset)) return 0;
    float remaining = partial ? seconds : seconds-offset;
    if (!(remaining >= -FLT_MAX && remaining <= FLT_MAX)) return 0;
    if (partial || remaining > 0) {
        uint32_t table, target, original[6], combined[6];
        if (!read_at(bus,body,0x1ac,4,&table) || !read_at(bus,table,0x24,4,&target) ||
            !target || (target & 3) || (partial && target != 0x3ede40)) return 0;
        for (unsigned i=0; i<6; i++) {
            float value, pending;
            if (!number(bus,body,0x90+4*i,&value) || !number(bus,body,0xf0+4*i,&pending)) return 0;
            float sum = value+pending;
            if (!(sum >= -FLT_MAX && sum <= FLT_MAX)) return 0;
            original[i] = float_bits(value);
            combined[i] = float_bits(sum);
        }
        for (unsigned i=0; i<6; i++)
            if (!bus->store_word(bus->state,body+0x90+4*i,combined[i])) return 0;
        if (!bus->dispatch(bus->state,target,body,float_bits(remaining))) return 0;
        if (partial) {
            for (unsigned i=0; i<6; i++)
                if (!bus->store_word(bus->state,body+0x90+4*i,original[i])) return 0;
            /* 003EE3B0 reads the accumulator after the integration callback. */
            if (!number(bus,body,0x1a4,&offset)) return 0;
            offset += seconds;
            if (!(offset >= -FLT_MAX && offset <= FLT_MAX)) return 0;
        }
    }
    for (unsigned i=0; i<24; i+=4)
        if (!bus->store_word(bus->state,body+0xf0+i,0)) return 0;
    if (partial)
        return bus->store_small(bus->state,body+0x108,1,0) &&
               bus->store_word(bus->state,body+0x1a4,float_bits(offset));
    if (!bus->store_word(bus->state,body+0x1a4,0) ||
        !bus->store_small(bus->state,body+0x108,1,0)) return 0;
    for (unsigned i=0; i<12; i+=4) {
        uint32_t bits;
        if (!read_at(bus,body,0xd8+i,4,&bits) ||
            !bus->store_word(bus->state,body+0xe4+i,bits) ||
            !bus->store_word(bus->state,body+0xd8+i,0)) return 0;
    }
    return 1;
}

int step_body(const UpdateBus *bus, uint32_t body, float seconds) {
    return body_interval(bus,body,seconds,0);
}

int step_body_partial(const UpdateBus *bus, uint32_t body, float seconds) {
    return body_interval(bus,body,seconds,1);
}

#define READ(p,o,n,v) do { if (!read_at(bus,p,o,n,&(v))) return 0; } while (0)
#define WRITE(p,o,n,v) do { if (!write_at(bus,p,o,n,v)) return 0; } while (0)
#define NONE UINT16_MAX

/* 002B2EC0: preserve all twelve words, including signed zero. */
int snapshot_transform(const UpdateBus *bus, uint32_t object) {
    if (!bus || !bus->load || !bus->store_small || !bus->store_word ||
        !object || object > UINT32_MAX-0x7f) return 0;
    WRITE(object,0x4a,1,0);
    for (unsigned i=0; i<48; i+=4) {
        uint32_t bits;
        READ(object,0x10+i,4,bits);
        if (!bus->store_word(bus->state,object+0x50+i,bits)) return 0;
    }
    return 1;
}

/* 00283E28 accumulates translation first, then three scaled basis vectors. */
int transform_point(const UpdateBus *bus, uint32_t shape, uint32_t matrix, float out[3]) {
    float p[3], v;
    if (!bus || !bus->load || !out) return 0;
    for (unsigned i=0; i<3; ++i)
        if (!number(bus,shape,0x20+i*4,&p[i]) || !number(bus,matrix,36+i*4,out+i))
            return 0;
    for (unsigned j=0; j<3; ++j)
        for (unsigned i=0; i<3; ++i) {
            if (!number(bus,matrix,12*j+4*i,&v)) return 0;
            out[i] += v*p[j];
        }
    return 1;
}

/* 002B84A0 uses floor on nonnegative cell coordinates. Bounds expanded
   by a shape radius select the edge cells outside the original rectangle. */
int grid_destination(const UpdateBus *bus, uint32_t m, uint32_t obj, uint32_t *id) {
    uint32_t parent, shape = 0, x0, x1, z0, z1;
    float x, z, radius = 0, left, right, near_z, far_z, scale;
    if (!bus || !bus->load || !id) return 0;
    READ(obj,4,4,parent);
    if (parent) READ(parent,12,4,shape);
    if (shape) {
        float point[3];
        if (obj > UINT32_MAX-16 ||
            !transform_point(bus,shape,obj+16,point) ||
            !number(bus,shape,0x38,&radius)) return 0;
        x = point[0]; z = point[2];
    } else if (!number(bus,obj,0x34,&x) || !number(bus,obj,0x3c,&z)) return 0;
    if (!number(bus,m,0xb0,&left) || !number(bus,m,0xb8,&near_z) ||
        !number(bus,m,0xbc,&right) || !number(bus,m,0xc4,&far_z)) return 0;
    if (!(x <= right+radius && z <= far_z+radius && x >= left-radius && z >= near_z-radius)) {
        *id = 1;
        return 1;
    }
    READ(m,0xc8,2,x0); READ(m,0xca,2,x1);
    READ(m,0xcc,2,z0); READ(m,0xce,2,z1);
    int dx = (int16_t)x1 - (int16_t)x0, dz = (int16_t)z1 - (int16_t)z0;
    if (dx < 0 || dz < 0 || !number(bus,m,0xd4,&scale) || scale <= 0) return 0;
    float fx = x < left ? 0 : x > right ? (float)dx : (x-left)*scale;
    float fz = z < near_z ? 0 : z > far_z ? (float)dz : (z-near_z)*scale;
    if (!(fx >= 0 && fx < NONE && fz >= 0 && fz < NONE)) return 0;
    uint64_t result = 3 + (uint64_t)(unsigned)fx * (dz+1) + (unsigned)fz;
    if (result >= NONE) return 0;
    *id = (uint32_t)result;
    return 1;
}

static int absolute_read(const UpdateBus *bus, uint32_t address, unsigned width,
                         uint32_t *value) {
    return read_at(bus,address,0,width,value);
}

static int record_number(uint32_t records, uint32_t r, uint32_t *index) {
    uint32_t delta;
    if (!records || r<records || (r-records)%704) return 0;
    delta=(r-records)/704;
    if (delta>=UINT16_MAX || records>UINT32_MAX-704*delta) return 0;
    *index=delta;
    return 1;
}

/* Validate the whole old chain before changing either link. A local
   predecessor/successor check is insufficient when the head points at a
   different malformed chain. The record count bounds every step. */
static int record_chain_contains(const UpdateBus *bus, uint32_t records,
                                 uint32_t count, uint32_t head,
                                 uint32_t wanted) {
    uint32_t previous=UINT16_MAX, current=head;
    for (uint32_t steps=0; current!=UINT16_MAX; ++steps) {
        uint32_t address, back, next;
        if (steps>=count || current>=count ||
            records>UINT32_MAX-704*current) return 0;
        address=records+704*current;
        if (!absolute_read(bus,address+2,2,&back) || back!=previous ||
            !absolute_read(bus,address,2,&next)) return 0;
        if (current==wanted) return 1;
        previous=current;
        current=next;
    }
    return 0;
}

static int grid_insert_validate(const UpdateBus *bus, uint32_t m, uint32_t r,
                                uint32_t holder, uint32_t records,
                                uint32_t heads, uint32_t record_count,
                                uint32_t group_count,
                                uint32_t dest) {
    uint32_t self, alternate, first, previous;
    uint32_t key = 0, keys = 0, tags = 0, indices = 0;
    uint32_t counter, n, flags, byte, list;
    unsigned counter_offset;
    if (!record_number(records,r,&self) || dest>=group_count) return 0;
    if (!absolute_read(bus,m+1,1,&alternate)) return 0;
    if (!absolute_read(bus,heads+10*dest+(dest!=1 && alternate ? 6u : 0u),2,&first)) return 0;
    if (!absolute_read(bus,holder+4,2,&key) || !absolute_read(bus,m+4,2,&keys) || key>=keys)
        return 0;
    if (!absolute_read(bus,m+8,4,&tags) || !absolute_read(bus,m+12,4,&indices) ||
        !absolute_read(bus,tags+key,1,&byte) || !absolute_read(bus,indices+2*key,2,&previous)) {
        return 0;
    }
    (void)previous;
    if (first!=UINT16_MAX) {
        if (first>=record_count || records>UINT32_MAX-704*first ||
            !absolute_read(bus,records+704*first+2,2,&previous) ||
            (previous!=UINT16_MAX &&
             (previous>=record_count || records>UINT32_MAX-704*previous ||
              !absolute_read(bus,records+704*previous,2,&counter) || counter!=first))) {
            return 0;
        }
    }
    counter_offset=dest==1 ? 0x98 : (dest!=1 && alternate ? 0x8c : 0x26);
    if (!absolute_read(bus,m+counter_offset,2,&n) || n==UINT16_MAX) return 0;
    if (dest!=1) {
        if (!absolute_read(bus,m+0x94,4,&flags) || !absolute_read(bus,flags+self/8,1,&byte) ||
            !absolute_read(bus,m+0x8e,2,&n) || n==UINT16_MAX ||
            !absolute_read(bus,m+0x90,4,&list) || !absolute_read(bus,list+2*n,2,&counter)) {
            return 0;
        }
    }
    return 1;
}

/* 002BC400, 002BA3E0 and 002BA4D8, specialized to the observed manager
   table. The holder and object are required by the guest lookup path. */
int update_record(const UpdateBus *bus, uint32_t m, uint32_t r) {
    uint32_t table, lookup, header, holder, obj, old, dest, groups, records, heads;
    uint32_t self, next, prev, first, n, record_count;
    if (!bus || !bus->load || !bus->store_small) return 0;
    READ(m,0x84,4,table);
    READ(table,0x134,4,lookup); READ(table,0x120,4,header);
    if (lookup != 0x2b84a0 || header != 0x4c2178) return 0;
    READ(r,0x14,4,holder); READ(holder,0,4,obj);
    READ(r,0x10,2,old);
    if (!grid_destination(bus,m,obj,&dest)) return 0;
    if (dest == old) return 1;
    READ(m,0xdc,2,groups); READ(m,0x24,2,record_count);
    READ(m,0x34,4,records); READ(m,0xe0,4,heads);
    if (!heads || !record_number(records,r,&self) ||
        dest >= groups || old >= groups ||
        !absolute_read(bus,heads+10*old,2,&first) ||
        (!record_chain_contains(bus,records,record_count,first,self) &&
         (!absolute_read(bus,r,2,&next) || next!=UINT16_MAX ||
          !absolute_read(bus,r+2,2,&prev) || prev!=UINT16_MAX)))
        return 0;
    READ(r,0,2,next); READ(r,2,2,prev);
    if (next!=UINT16_MAX &&
        (next>=UINT16_MAX || records>UINT32_MAX-704*next ||
         !absolute_read(bus,records+704*next+2,2,&n) || n!=self))
        return 0;
    if (prev!=UINT16_MAX &&
        (prev>=UINT16_MAX || records>UINT32_MAX-704*prev ||
         !absolute_read(bus,records+704*prev,2,&n) || n!=self))
        return 0;
    if (!grid_insert_validate(bus,m,r,holder,records,heads,record_count,
                              groups,dest))
        return 0;
    if (old) {
        unsigned off = old == 1 ? 0x98 : 0x26;
        READ(m,off,2,n);
        if (!n) return 0;
        WRITE(m,off,2,n-1);
    }
    if (first == self) WRITE(heads,10*old,2,next);
    if (next != NONE) WRITE(records,704*next+2,2,prev);
    if (prev != NONE) WRITE(records,704*prev,2,next);
    WRITE(r,0x10,2,NONE); WRITE(r,0,2,NONE); WRITE(r,2,2,NONE);

    return grid_insert_detached(bus,m,r,holder,records,heads,dest);
}

int grid_insert_detached(const UpdateBus *bus, uint32_t m, uint32_t r, uint32_t holder,
                         uint32_t records, uint32_t heads, uint32_t dest) {
    uint32_t self=(r-records)/704, first, prev, n;
    uint32_t alternate, tags, indices, key;
    uint32_t record_count, group_count;
    READ(m,0x24,2,record_count); READ(m,0xdc,2,group_count);
    if (!grid_insert_validate(bus,m,r,holder,records,heads,record_count,
                              group_count,dest))
        return 0;
    READ(m,1,1,alternate);
    int secondary = dest != 1 && alternate;
    unsigned head = 10*dest + (secondary ? 6 : 0);
    READ(heads,head,2,first);
    if (first != NONE) {
        READ(records,704*first+2,2,prev);
        WRITE(r,0,2,first); WRITE(r,2,2,prev);
        if (prev != NONE) WRITE(records,704*prev,2,self);
        WRITE(records,704*first+2,2,self);
    }
    WRITE(r,0x10,2,dest); WRITE(heads,head,2,self);
    READ(holder,4,2,key); READ(m,8,4,tags); READ(m,12,4,indices);
    WRITE(tags,key,1,secondary ? 5 : 1);
    WRITE(indices,2*key,2,self);
    unsigned counter = dest == 1 ? 0x98 : secondary ? 0x8c : 0x26;
    READ(m,counter,2,n); WRITE(m,counter,2,n+1);
    if (dest != 1) {
        uint32_t flags, byte, list;
        READ(m,0x94,4,flags); READ(flags,self/8,1,byte);
        unsigned mask = 1u << (self%8);
        if (!(byte & mask)) {
            READ(m,0x8e,2,n); READ(m,0x90,4,list);
            WRITE(m,0x8e,2,n+1); WRITE(list,2*n,2,self);
            WRITE(flags,self/8,1,byte|mask);
        }
    }
    return 1;
}
