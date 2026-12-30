#include "grid_internal.h"
#include <float.h>

/* Restrict these translations to the observed tables and ordinary, non-overlapping
   objects. Guest pointers always go through the checked bus. */
static int span(uint32_t p, uint32_t size) {
    return p && !(p&3) && p <= UINT32_MAX-(size-1);
}
static int valid(const UpdateBus *b) {
    return b && b->load && b->store_word && b->store_small;
}
#define R(p,n,v) do { if (!b->load(b->state,(p),(n),&(v))) return 0; } while (0)
#define W(p,v) do { if (!b->store_word(b->state,(p),(v))) return 0; } while (0)
#define S(p,n,v) do { if (!b->store_small(b->state,(p),(n),(v))) return 0; } while (0)
typedef union { float f; uint32_t u; } Number;

static int transfer(const UpdateBus *b, uint32_t dest, uint32_t src, unsigned bytes) {
    for (unsigned i=0; i<bytes; i+=4) {
        uint32_t value=0;
        if (src) R(src+i,4,value);
        W(dest+i,value);
    }
    return 1;
}

/* 001827C8. Reject cycles and duplicate insertion before changing links. */
int attach_child(const UpdateBus *b, uint32_t owner, uint32_t node, uint32_t budget) {
    if (!valid(b) || !span(owner,20)) return 0;
    if (!node) return 1;
    if (!span(node,12) || owner==node) return 0;
    uint32_t link=owner+16, current;
    for (;;) {
        R(link,4,current);
        if (!current) break;
        if (!budget-- || !span(current,12) || current==node) return 0;
        link=current+8;
    }
    W(node+4,owner); W(node+8,0); W(link,node);
    return 1;
}

/* 002B9B08, with the allocated capacity supplied separately by the host. */
int take_record(const UpdateBus *b, uint32_t manager, uint32_t capacity, uint32_t *record) {
    uint32_t heads, pool, index, next, prev;
    if (!valid(b) || !record || !span(manager,0xe4) || !capacity || capacity>65535) return 0;
    R(manager+0xe0,4,heads); R(manager+0x34,4,pool);
    if (!span(heads,2) || !span(pool,704*capacity)) return 0;
    R(heads,2,index);
    if (index==65535) { *record=0; return 1; }
    if (index>=capacity) return 0;
    uint32_t p=pool+704*index;
    R(p,2,next); R(p+2,2,prev);
    if ((next!=65535 && (next>=capacity || next==index)) ||
        (prev!=65535 && (prev>=capacity || prev==index))) return 0;
    S(heads,2,next);
    if (next!=65535) S(pool+704*next+2,2,prev);
    if (prev!=65535) S(pool+704*prev,2,next);
    S(p,2,65535); S(p+2,2,65535);
    *record=p;
    return 1;
}

/* Validate linear doubly linked chains before changing either pool. A chain
   must terminate within its host-verified capacity. The 12-byte pool stores
   its group at +4, the 704-byte pool at +10 (hex). */
static int record_chain(const UpdateBus *b, uint32_t base, uint32_t count,
                        uint32_t stride, uint32_t first, uint32_t group,
                        uint32_t wanted, uint32_t forbidden) {
    uint32_t prev=UINT16_MAX, n=first;
    int found=wanted==UINT16_MAX;
    for (uint32_t i=0; n!=UINT16_MAX; i++) {
        if (i>=count || n>=count || n==forbidden) return 0;
        uint32_t p=base+n*stride, back, cell;
        R(p+2,2,back); R(p+(stride==12 ? 4 : 16),2,cell);
        if (back!=prev || cell!=group) return 0;
        if (n==wanted) found=1;
        prev=n;
        R(p,2,n);
    }
    return found;
}

typedef struct {
    uint32_t count, links, keys, groups, used, tags, indices, stack, heads, pool, aux;
} Pools;

static int pools(const UpdateBus *b, uint32_t m, const RecordLimits *lim, Pools *p) {
    uint32_t table, target;
    if (!valid(b) || !lim || !span(m,0xe4)) return 0;
    R(m+0x24,2,p->count); R(m+0x38,2,p->links); R(m+4,2,p->keys);
    R(m+0xdc,2,p->groups); R(m+2,2,p->used);
    if (!p->count || p->count>lim->records || p->links>lim->links || !p->keys ||
        p->keys>lim->keys || p->groups>lim->groups || p->groups<2 || p->used>p->keys) return 0;
    R(m+8,4,p->tags); R(m+12,4,p->indices); R(m+0x88,4,p->stack);
    R(m+0xe0,4,p->heads); R(m+0x34,4,p->pool); R(m+0x44,4,p->aux);
    if (!span(p->tags,p->keys) || !span(p->indices,2*p->keys) || !span(p->stack,2*p->keys) ||
        !span(p->heads,10*p->groups) || !span(p->pool,704*p->count) ||
        (p->links && !span(p->aux,12*p->links))) return 0;
    R(m+0x84,4,table);
    if (table!=0x5071c8) return 0;
    R(table+0x120,4,target);
    return target==0x4c2178;
}

/* 002B9DC8, restricted to live regular and secondary records with a known
   object slot +20 (004BDA20 always returns zero). No scheduling implied. */
int release_record(const UpdateBus *b, uint32_t m, uint32_t key, const RecordLimits *lim) {
    const uint32_t none=UINT16_MAX;
    Pools p;
    uint32_t table, target, tag, index, cursor_tag, cursor, vacant;
    if (!pools(b,m,lim,&p) || !p.used || key>=p.keys) return 0;
    R(p.tags+key,1,tag); R(p.indices+2*key,2,index);
    if ((tag!=1 && tag!=5) || index>=p.count) return 0;
    R(0x5237d0+4*tag,4,target);
    if (target!=(tag==1 ? 0x2b9e28u : 0x2b9e64u)) return 0;
    R(m+0x70,4,cursor_tag); R(m+0x74,4,cursor);
    if (cursor_tag==tag) {
        R(0x523890+4*tag,4,target);
        if (target!=0x2bdf94) return 0;
    }
    uint32_t free_key=p.stack+2*(p.keys-p.used);
    R(free_key,2,vacant);
    if (vacant!=none) return 0;
    for (uint32_t i=0; i<p.keys-p.used; i++) {
        uint32_t other;
        R(p.stack+2*i,2,other);
        if (other>=p.keys || other==key) return 0;
    }

    uint32_t pool=p.pool, r=pool+704*index, h, obj, link, group, next, prev, first, free_head;
    R(r+0x14,4,h); R(r+0xb0,4,link); R(r+16,2,group);
    if (!span(h,0x90) || !group || group>=p.groups || (tag==5 && group==1)) return 0;
    R(h,4,obj); R(h+4,2,target);
    if (target!=key || !span(obj,0x84)) return 0;
    R(obj,4,table); R(obj+8,2,target);
    if (table!=0x507150 || target!=key) return 0;
    R(table+0x20,4,target);
    if (target!=0x4bda20) return 0;
    uint32_t head=p.heads+10*group+(tag==5 ? 6 : 0);
    uint32_t counter=m+(group==1 ? 0x98 : tag==5 ? 0x8c : 0x26), active;
    R(counter,2,active); R(head,2,first); R(p.heads,2,free_head);
    R(r,2,next); R(r+2,2,prev);
    if (!active || active>p.count ||
        !record_chain(b,pool,p.count,704,first,group,index,none) ||
        !record_chain(b,pool,p.count,704,free_head,0,none,index)) return 0;

    uint32_t link_id=0, free_link=none;
    if (link) {
        if (!p.links || link<p.aux || (link-p.aux)%12) return 0;
        link_id=(link-p.aux)/12;
        if (link_id>=p.links) return 0;
        uint32_t fwd, back, owner;
        R(link,2,fwd); R(link+2,2,back); R(link+8,4,owner);
        R(p.heads+2,2,free_link);
        if (fwd!=none || back!=none || owner!=obj ||
            !record_chain(b,p.aux,p.links,12,free_link,0,none,link_id)) return 0;
    }

    /* 002BDF58 adjusts the active iterator before the unlink clears prev. */
    if (cursor_tag==tag && cursor==r) W(m+0x74,prev==none ? 0 : pool+704*prev);
    S(counter,2,active-1);
    if (first==index) S(head,2,next);
    if (next!=none) S(pool+704*next+2,2,prev);
    if (prev!=none) S(pool+704*prev,2,next);
    S(r+16,2,none); S(r,2,none); S(r+2,2,none);

    /* 002BA0F0 and 002BA000 push onto the two group-zero lists. */
    if (link) {
        W(link+8,0); S(link+4,2,none);
        if (free_link!=none) {
            S(link,2,free_link); S(link+2,2,none); S(p.aux+12*free_link+2,2,link_id);
        }
        S(link+4,2,0); S(p.heads+2,2,link_id);
    }
    W(r+0x14,r+0x20); W(r+0xb0,0); S(r+0x12,1,0); S(r+0x13,1,0); S(r+16,2,none);
    if (free_head!=none) {
        S(r,2,free_head); S(r+2,2,none); S(pool+704*free_head+2,2,index);
    }
    S(r+16,2,0); S(p.heads,2,index);

    /* Invalidate the original holder, even when it was external. */
    S(p.indices+2*key,2,none); S(p.tags+key,1,6); S(h+4,2,none); S(obj+8,2,none);
    S(free_key,2,key); S(m+2,2,p.used-1);
    return 1;
}

static int changed_record_space(const UpdateBus *b, uint32_t m, uint32_t count,
                                uint32_t index) {
    uint32_t flags, byte, list, length;
    R(m+0x94,4,flags);
    if (!span(flags,(count+7)/8)) return 0;
    R(flags+index/8,1,byte);
    if (byte & (1u<<(index%8))) return 1;
    R(m+0x8e,2,length); R(m+0x90,4,list);
    return length<count && span(list,2*count);
}

static int prepend_group_one(const UpdateBus *b, const Pools *p, uint32_t index,
                             uint32_t first, uint32_t counter, uint32_t active) {
    uint32_t r=p->pool+704*index;
    if (first!=UINT16_MAX) {
        S(r,2,first); S(r+2,2,UINT16_MAX); S(p->pool+704*first+2,2,index);
    }
    S(r+16,2,1); S(p->heads+10,2,index); S(counter,2,active+1);
    return 1;
}

/* 002BB738. Only accept detached external holders, with the original
   object, manager and grid slots. Validate both pools before taking either. */
int register_holder(const UpdateBus *b, uint32_t m, uint32_t h, int force_group_one,
                    const RecordLimits *lim, uint32_t *out) {
    const uint32_t none=UINT16_MAX;
    Pools p;
    uint32_t index, obj, value, key, link_id, link_next, dest=1, alternate=0;
    if (!out || !pools(b,m,lim,&p) || !span(h,0x90) ||
        ((uint64_t)h+0x90>p.pool && h<(uint64_t)p.pool+704*p.count)) return 0;
    R(p.heads,2,index);
    if (index==none) {
        S(h+4,2,none);
        *out=none;
        return 1;
    }
    if (p.used==p.keys || !record_chain(b,p.pool,p.count,704,index,0,none,none)) return 0;
    R(h+0x8c,4,value);
    if (value!=0x507198 && value!=0x507508) return 0;
    R(h,4,obj); R(h+4,2,value);
    if (value!=none || !span(obj,0x84)) return 0;
    R(obj,4,value);
    if (value!=0x507150) return 0;
    R(obj+8,2,value);
    if (value!=none) return 0;
    uint32_t slot=p.stack+2*(p.keys-p.used-1);
    R(slot,2,key);
    if (key>=p.keys) return 0;
    for (uint32_t i=0; i<p.keys-p.used-1; i++) {
        R(p.stack+2*i,2,value);
        if (value>=p.keys || value==key) return 0;
    }
    R(p.tags+key,1,value);
    if (value!=6) return 0;
    R(p.indices+2*key,2,value);
    if (value!=none) return 0;
    R(p.heads+2,2,link_id);
    if (link_id==none || !record_chain(b,p.aux,p.links,12,link_id,0,none,none)) return 0;
    uint32_t link=p.aux+12*link_id;
    R(link,2,link_next); R(link+8,4,value);
    if (value) return 0;

    Number radius={0}, previous={0}, width={0};
    if (!force_group_one) {
        /* 002BB100 with f12=-1 takes the radius from the object's shape. */
        uint32_t parent, shape;
        R(0x5071c8+0x128,4,value);
        if (value!=0x2bb100) return 0;
        R(0x5071c8+0x134,4,value);
        if (value!=0x2b84a0) return 0;
        R(obj+4,4,parent);
        if (!span(parent,16)) return 0;
        R(parent+12,4,shape);
        if (!span(shape,0x3c)) return 0;
        R(shape+0x38,4,radius.u); R(m+0xd8,4,previous.u); R(m+0xd0,4,width.u);
        if (!(radius.f>=0 && radius.f<=FLT_MAX && previous.f>=0 && previous.f<=FLT_MAX &&
              width.f>0 && width.f<=FLT_MAX) ||
            !grid_destination(b,m,obj,&dest) || dest>=p.groups) return 0;
        if (dest!=1) {
            R(m+1,1,alternate);
            if (!changed_record_space(b,m,p.count,index)) return 0;
        }
    }
    uint32_t head=p.heads+10*dest+(alternate ? 6 : 0), first, active;
    uint32_t counter=m+(dest==1 ? 0x98 : alternate ? 0x8c : 0x26);
    R(head,2,first); R(counter,2,active);
    if (active>=p.count || !record_chain(b,p.pool,p.count,704,first,dest,none,index)) return 0;

    uint32_t r;
    if (!take_record(b,m,p.count,&r) || r!=p.pool+704*index) return 0;
    S(slot,2,none); S(m+2,2,p.used+1);
    S(h+4,2,key); S(obj+8,2,key); W(r+0x14,h); S(r+0x12,1,1); S(r+0x13,1,0);
    S(p.heads+2,2,link_next);
    if (link_next!=none) S(p.aux+12*link_next+2,2,none);
    S(link+2,2,none); S(link,2,none); W(link+8,obj); W(r+0xb0,link);
    if (force_group_one) {
        /* 002BBA40: take_record already detached the group-zero head. */
        S(r+16,2,none); S(r,2,none); S(r+2,2,none);
        if (!prepend_group_one(b,&p,index,first,counter,active)) return 0;
        S(p.tags+key,1,1); S(p.indices+2*key,2,index);
    } else {
        if (previous.f<radius.f) {
            W(m+0xd8,radius.u);
            width.f*=0.5f;
            if (width.f<radius.f) W(m+0xd8,width.u);
        }
        if (!grid_insert_detached(b,m,r,h,p.pool,p.heads,dest)) return 0;
    }
    *out=key;
    return 1;
}

/* 002B2DB0 including the 002B7B28 base constructor. */
int init_object(const UpdateBus *b, uint32_t o) {
    if (!valid(b) || !span(o,0x84)) return 0;
    W(o,0x507150); W(o+4,0); S(o+8,2,65535); S(o+10,2,0);
    S(o+0x40,2,0); W(o+0x44,0);
    S(o+0x48,1,1); S(o+0x49,1,0); S(o+0x4a,1,1);
    return transfer(b,o+0x4c,0,0x38);
}

/* 003ED3B8, unit mass and inertia. Preserve padding in reused storage. */
int init_body(const UpdateBus *b, uint32_t p) {
    if (!valid(b) || !span(p,0x1b0)) return 0;
    for (unsigned i=0; i<32; i+=4) W(p+i,0x3f800000);
    W(p+0x20,0x43fa0000); W(p+0x24,0x40a00000);
    if (!transfer(b,p+0x28,0,48) || !transfer(b,p+0x60,0,0xa8) ||
        !transfer(b,p+0x110,0,0x90)) return 0;
    for (unsigned i=0; i<3; i++) W(p+0x60+i*16,0x3f800000);
    S(p+0x108,1,0); S(p+0x1a0,1,0);
    W(p+0x1a4,0); W(p+0x1a8,0); W(p+0x1ac,0x50c868);
    return 1;
}

static int adjust_origin(const UpdateBus *b, uint32_t matrix, uint32_t shape, int inverse) {
    Number offset[3], basis, pos;
    for (unsigned i=0; i<3; i++) R(shape+0x2c+4*i,4,offset[i].u);
    for (unsigned i=0; i<12; i+=4) {
        R(matrix+i,4,basis.u);
        float sum=offset[0].f*basis.f;
        for (unsigned j=1; j<3; j++) {
            R(matrix+12*j+i,4,basis.u);
            sum+=offset[j].f*basis.f;
        }
        R(matrix+36+i,4,pos.u); pos.f+=inverse ? -sum : sum; W(matrix+36+i,pos.u);
    }
    return 1;
}

/* 002B6A40 can run with or without the preceding 002B69D8 constructor.
   Rebinding preserves the existing holder key and table. */
static int bind_component(const UpdateBus *b, uint32_t h, uint32_t o, uint32_t p, int fresh) {
    uint32_t parent, limit, shape=0, enabled=0, table=0x507508;
    if (!valid(b) || !span(h,0x90) || !span(o,0x84) || (p && !span(p,0x1b0))) return 0;
    R(o+4,4,parent);
    if (parent) {
        if (!span(parent,16)) return 0;
        R(parent+12,4,shape);
        if (shape) {
            if (!span(shape,0x38)) return 0;
            R(shape+7,1,enabled);
        }
    }
    if (!fresh) {
        R(h+0x8c,4,table);
        if (table!=0x507508 && table!=0x507198) return 0;
    }
    R(table+0x18,4,limit);
    if (limit!=0x2b6e28) return 0;
    R(0x5236e0,4,limit);
    if (fresh) { W(h+0x8c,0x507508); S(h+4,2,65535); }
    W(h,o); W(h+8,shape); W(h+12,p); W(h+16,!p || enabled ? o+16 : p+0x60); W(h+0x6c,0);
    if ((p && !transfer(b,p+0x60,o+16,48)) || !transfer(b,h+0x20,o+16,48) ||
        !transfer(b,h+0x50,p ? p+0x40 : 0,24) || !transfer(b,h+0x78,0,16)) return 0;
    W(h+0x68,limit); W(h+0x70,0);
    S(h+0x88,1,1); S(h+0x89,1,0); S(h+0x8a,1,0);
    return !p || !enabled || adjust_origin(b,p+0x60,shape,0);
}

int bind_holder(const UpdateBus *b, uint32_t h, uint32_t o, uint32_t p) {
    return bind_component(b,h,o,p,1);
}

/* The release, bind and registration share state. Stage this bounded sequence
   so rejection in the last operation cannot leave a released record behind.
   The supported fields are always reread at the width at which they were
   written. Reject other overlapping access patterns. */
typedef struct {
    uint32_t address, value;
    uint8_t width, previous;
} EntryWrite;
typedef struct {
    const UpdateBus *bus;
    unsigned count;
    uint8_t latest[64]; /* one-based chains, indexed by aligned word */
    EntryWrite writes[128];
} EntryChanges;

static int overlaps(uint32_t a, uint32_t n, uint32_t b, uint32_t size) {
    return (uint64_t)a+n>b && (uint64_t)b+size>a;
}

static int entry_read(void *state, uint32_t address, unsigned width, uint32_t *value) {
    EntryChanges *c=state;
    if ((width!=1 && width!=2 && width!=4) || (address&(width-1))) return 0;
    for (unsigned i=c->latest[(address>>2)&63]; i; i=c->writes[i-1].previous) {
        const EntryWrite *w=&c->writes[i-1];
        if (!overlaps(w->address,w->width,address,width)) continue;
        if (w->address!=address || w->width!=width) return 0;
        *value=w->value;
        return 1;
    }
    return c->bus->load(c->bus->state,address,width,value);
}

static int entry_store(void *state, uint32_t address, unsigned width, uint32_t value) {
    EntryChanges *c=state;
    uint32_t old;
    if (c->count>=sizeof c->writes/sizeof c->writes[0] ||
        !entry_read(c,address,width,&old)) return 0;
    unsigned bucket=(address>>2)&63;
    c->writes[c->count++]=(EntryWrite){address,value,(uint8_t)width,c->latest[bucket]};
    c->latest[bucket]=(uint8_t)c->count;
    return 1;
}

static int entry_word(void *state, uint32_t address, uint32_t value) {
    return entry_store(state,address,4,value);
}

static UpdateBus stage_changes(EntryChanges *c, const UpdateBus *b) {
    c->bus=b; c->count=0;
    for (unsigned i=0; i<64; i++) c->latest[i]=0;
    return (UpdateBus){c,entry_read,0,entry_word,entry_store};
}

static int commit_changes(const EntryChanges *c) {
    const UpdateBus *b=c->bus;
    for (unsigned i=0; i<c->count; ++i) {
        EntryWrite w=c->writes[i];
        if (w.width==4) W(w.address,w.value);
        else S(w.address,w.width,w.value);
    }
    return 1;
}

/* Equality subset of 0025F768 for the two 32-byte entry name fields. */
static int entry_name(const UpdateBus *b, uint32_t field, uint32_t name, int *equal) {
    if (!name || name>UINT32_MAX-31) return 0;
    *equal=1;
    for (unsigned j=0; j<32; j++) {
        uint32_t a, other;
        R(field+j,1,a);
        if (*equal) {
            R(name+j,1,other);
            if (a!=other) *equal=0;
        }
        if (!a) return 1;
    }
    return 0;
}

/* 00248980 and 002488F0 both use the first equal name. */
static int entry_definition(const UpdateBus *b, uint32_t field, uint32_t bound,
                            uint32_t *definition) {
    uint32_t registry, list, count;
    R(0x4f7d34,4,registry);
    if (!span(registry,0x3a)) return 0;
    R(registry+0x38,2,count); R(registry+0x34,4,list);
    if (count>bound || (count && !span(list,4*count))) return 0;
    *definition=0;
    for (uint32_t i=0; i<count; i++) {
        uint32_t d, name;
        R(list+4*i,4,d);
        if (!span(d,0xc9)) return 0;
        R(d+4,4,name);
        int equal;
        if (!entry_name(b,field,name,&equal)) return 0;
        if (equal) { *definition=d; return 1; }
    }
    return 1;
}

/* 0046EA20..64 invokes 00140370 with a2=a3=0. Both selector paths copy
   the unmodified name, then search 0xB0-byte nodes by exact equality. */
static int entry_pose(const UpdateBus *b, uint32_t owner, uint32_t entry,
                      const EntryLimits *lim, uint32_t *matrix) {
    uint32_t parent, node=0;
    *matrix=owner+0x60;
    R(owner+0xb0,4,parent);
    if (!parent) {
        R(entry+12,4,node);
        return node==0;
    }
    uint32_t names, count, base;
    if (!span(parent,0x18)) return 0;
    R(parent+16,4,names);
    if (!span(names,12)) return 0;
    R(names,1,count);
    if (count>lim->nodes) return 0;
    if (count) {
        R(names+8,4,base);
        if (!span(base,0xb0*count)) return 0;
        for (uint32_t i=0; i<count; i++) {
            int equal;
            if (!entry_name(b,entry+0x10,base+0xb0*i,&equal)) return 0;
            if (equal) { node=base+0xb0*i; break; }
        }
    }
    W(entry+12,node);
    if (node) {
        uint32_t id, poses;
        R(node+0x6c,2,id); R(parent+20,4,poses);
        if (id>=lim->poses || !span(poses,12)) return 0;
        R(poses+8,4,base);
        if (!span(base,48*(id+1))) return 0;
        *matrix=base+48*id;
    }
    return 1;
}

/* 002B7F20 and 002B7E10 resolve the same record for tags 1 and 5. */
typedef struct {
    uint32_t tag, index, record, holder, object;
} LiveRecord;

static int live_record(const UpdateBus *b, const Pools *p, uint32_t key, LiveRecord *v) {
    uint32_t value;
    if (!p->used || key>=p->keys) return 0;
    R(p->tags+key,1,v->tag); R(p->indices+2*key,2,v->index);
    if ((v->tag!=1 && v->tag!=5) || v->index>=p->count) return 0;
    R(0x5237a0+4*v->tag,4,value);
    if (value!=0x2b7fa4) return 0;
    v->record=p->pool+704*v->index;
    R(v->record+0x14,4,v->holder);
    if (!span(v->holder,0x90) || (overlaps(v->holder,0x90,p->pool,704*p->count) &&
                                 v->holder!=v->record+0x20)) return 0;
    R(v->holder,4,v->object); R(v->holder+4,2,value);
    if (!span(v->object,0x84) || value!=key) return 0;
    R(v->object,4,value);
    if (value!=0x507150) return 0;
    R(v->object+8,2,value);
    return value==key;
}

static int mark_object(const UpdateBus *b, uint32_t obj) {
    uint32_t tick;
    S(obj+0x48,1,1); R(0x4f7e0c,4,tick); S(obj+0x4a,1,0); W(obj+0x44,tick+1);
    return 1;
}

int object_state_test(const UpdateBus *b, uint32_t obj, int *result) {
    uint32_t flag, stamp, tick;
    if (!b || !b->load || !result || !span(obj,0x49)) return 0;
    R(obj+0x48,1,flag);
    if (flag) { *result=1; return 1; }
    R(obj+0x44,4,stamp); R(0x4f7e0c,4,tick);
    *result=stamp>=tick;
    return 1;
}

/* 002B3150 / 002B3198. Both paths detach first, including same-cell
   reinsertion. Unlike release, neither advances the iterator or frees keys. */
static int stage_placement(const UpdateBus *b, uint32_t m, uint32_t key,
                           RecordPlacement placement, const RecordLimits *lim) {
    const uint32_t none=UINT16_MAX;
    Pools p;
    LiveRecord v;
    uint32_t value, group, first, active, next, prev, dest=1, alternate=0;
    int park=placement==RECORD_GROUP_ONE;
    if ((!park && placement!=RECORD_GRID) || !pools(b,m,lim,&p) ||
        !live_record(b,&p,key,&v)) return 0;
    R(0x5071c8+(park ? 0x40 : 0x3c),4,value);
    if (value!=(park ? 0x2b3150u : 0x2b3198u)) return 0;
    R((park ? 0x5237f0 : 0x523810)+4*v.tag,4,value);
    if (value!=(park ? 0x2bbe04u : v.tag==1 ? 0x2bbf64u : 0x2bbf98u)) return 0;
    uint32_t r=v.record;
    R(r+16,2,group);
    /* 002BBB18 puts a secondary record on the primary group-one head
       without clearing tag 5. Its subsequent unlink is not supported. */
    if (!group || group>=p.groups || (v.tag==5 && (park || group==1))) return 0;
    uint32_t head=p.heads+10*group+(v.tag==5 ? 6 : 0);
    uint32_t counter=m+(group==1 ? 0x98 : v.tag==5 ? 0x8c : 0x26);
    R(head,2,first); R(counter,2,active);
    if (!active || active>p.count ||
        !record_chain(b,p.pool,p.count,704,first,group,v.index,none)) return 0;
    R(r,2,next); R(r+2,2,prev);
    if (park) {
        if (!mark_object(b,v.object)) return 0;
    } else {
        S(v.object+0x48,1,0);
    }
    S(counter,2,active-1);
    if (first==v.index) S(head,2,next);
    if (next!=none) S(p.pool+704*next+2,2,prev);
    if (prev!=none) S(p.pool+704*prev,2,next);
    S(r+16,2,none); S(r,2,none); S(r+2,2,none);

    if (!park) {
        R(0x5071c8+0x134,4,value);
        if (value!=0x2b84a0 || !grid_destination(b,m,v.object,&dest) || dest>=p.groups)
            return 0;
        if (dest!=1) {
            R(m+1,1,alternate);
            if (!changed_record_space(b,m,p.count,v.index)) return 0;
        }
    }
    uint32_t target=p.heads+10*dest+(alternate ? 6 : 0);
    counter=m+(dest==1 ? 0x98 : alternate ? 0x8c : 0x26);
    R(target,2,first); R(counter,2,active);
    if (active>=p.count || !record_chain(b,p.pool,p.count,704,first,dest,none,v.index))
        return 0;
    if (park) return prepend_group_one(b,&p,v.index,first,counter,active);
    return grid_insert_detached(b,m,r,v.holder,p.pool,p.heads,dest);
}

int place_record(const UpdateBus *b, uint32_t m, uint32_t key,
                 RecordPlacement placement, const RecordLimits *lim) {
    if (!valid(b) || !lim) return 0;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    return stage_placement(&staged,m,key,placement,lim) && commit_changes(&changes);
}

/* 0046D69C..764: the caller has already prepared the lookup name. */
static int stage_setup_owner(const UpdateBus *b, uint32_t owner, uint32_t name,
                             const EntryLimits *lim) {
    uint32_t def, key=UINT16_MAX, m, value;
    if (!span(owner,0x164) || !name || name>UINT32_MAX-31) return 0;
    R(owner,4,value);
    if (value!=0x50ea80 || !entry_definition(b,name,lim->definitions,&def)) return 0;
    if (def) R(def+0xc4,4,key);
    W(owner+0xc4,key);
    if (key==UINT16_MAX) {
        W(owner+0xc8,0);
        return 1;
    }
    Pools p;
    LiveRecord v;
    R(0x4f80ac,4,m);
    if (!pools(b,m,&lim->pools,&p) || !live_record(b,&p,key,&v)) return 0;
    W(owner+0xc8,v.object);
    R(def+0xc8,1,value);
    if (value) {
        if (!bind_component(b,v.holder,v.object,0,0)) return 0;
        W(v.holder+16,owner+0x60);
    }
    if (!stage_placement(b,m,key,RECORD_GROUP_ONE,&lim->pools)) return 0;
    R(owner+0x160,4,value); W(v.object+0x80,value);
    return 1;
}

int setup_record_owner(const UpdateBus *b, uint32_t owner, uint32_t name,
                       const EntryLimits *lim) {
    if (!valid(b) || !lim) return 0;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    return stage_setup_owner(&staged,owner,name,lim) && commit_changes(&changes);
}

static int stage_restore_owner(const UpdateBus *b, uint32_t owner, const RecordLimits *lim) {
    uint32_t m, key, table;
    if (!span(owner,0xc8)) return 0;
    R(owner,4,table); R(owner+0xc4,4,key);
    if (table!=0x50ea80) return 0;
    if (key==UINT16_MAX) return 1;
    R(0x4f80ac,4,m);
    return stage_placement(b,m,key,RECORD_GRID,lim);
}

int restore_owner_record(const UpdateBus *b, uint32_t owner, const RecordLimits *lim) {
    if (!valid(b) || !lim) return 0;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    return stage_restore_owner(&staged,owner,lim) && commit_changes(&changes);
}

static int clear_of_records(const Pools *p, const LiveRecord *v, uint32_t m,
                            uint32_t addr, uint32_t size) {
    return !overlaps(addr,size,p->pool,704*p->count) && !overlaps(addr,size,v->holder,0x90) &&
           !overlaps(addr,size,v->object,0x84) && !overlaps(addr,size,m,0xe4) &&
           !overlaps(addr,size,p->heads,10*p->groups) && !overlaps(addr,size,p->stack,2*p->keys) &&
           !overlaps(addr,size,p->tags,p->keys) && !overlaps(addr,size,p->indices,2*p->keys) &&
           (!p->links || !overlaps(addr,size,p->aux,12*p->links));
}

/* 00191520. Only the binding established by 001909A0 at 0046D888 is
   supported. Preserve the remaining bytes, including padding after +58. */
static int reset_owner_pose(const UpdateBus *b, uint32_t owner, uint32_t block, uint32_t obj) {
    uint32_t dest, linked;
    if (!span(block,0x80) || (block&7) || overlaps(block,0x80,owner,0x184) ||
        !obj || overlaps(block,0x80,obj,0x84)) return 0;
    R(block,4,dest); R(block+0x5c,4,linked);
    if (dest!=owner+0x60 || linked!=obj || !transfer(b,dest,block+16,48)) return 0;
    W(block+0x44,0); W(block+0x48,0); W(block+0x40,0);
    W(block+0x50,0); W(block+0x54,0); W(block+0x6c,0); W(block+0x4c,0);
    S(block+0x58,1,0);
    return 1;
}

static int stage_activate_owner(const UpdateBus *b, uint32_t owner, const RecordLimits *lim) {
    uint32_t value, obj, block, key;
    if (!span(owner,0x180)) return 0;
    R(owner,4,value);
    if (value!=0x50ea80) return 0;
    R(0x50ea90,4,value);
    if (value!=0x46d5e0) return 0;
    R(owner+0xc0,4,block); R(owner+0xc8,4,obj); R(owner+0xc4,4,key);
    if (key==UINT16_MAX) {
        if (obj || block) return 0;
    } else {
        uint32_t m;
        Pools p;
        LiveRecord v;
        R(0x4f80ac,4,m);
        if (!pools(b,m,lim,&p) || !live_record(b,&p,key,&v) || v.object!=obj) return 0;
        if (block && (!clear_of_records(&p,&v,m,block,0x80) ||
                      !reset_owner_pose(b,owner,block,obj))) return 0;
    }
    S(owner+0xcc,1,1); S(owner+0x168,1,0);
    if (obj) {
        R(owner+0x160,4,value);
        if (value) W(obj+0x80,value);
    }
    if (!stage_restore_owner(b,owner,lim)) return 0;
    R(owner+0x178,4,value); W(owner+0x17c,value);
    return 1;
}

int activate_record_owner(const UpdateBus *b, uint32_t owner, const RecordLimits *lim) {
    if (!valid(b) || !lim) return 0;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    return stage_activate_owner(&staged,owner,lim) && commit_changes(&changes);
}

/* 002486D0 searches registry +4C by owner name, distinct from the
   definition lookup at +34. The original caller dereferences a miss. */
static int stage_owner_link(const UpdateBus *b, uint32_t entry, uint32_t slot,
                            uint32_t capacity, uint32_t bound, uint32_t callback) {
    uint32_t names, owners, length, count, name, registry, list, owner=0, value;
    if (!span(entry,0x380) || !span(callback,20) || overlaps(entry,0x380,callback,20)) return 0;
    R(entry+0x84,4,names); R(entry+0x88,2,length);
    R(entry+0x8c,4,owners); R(entry+0x90,2,count);
    if (slot>=length || length!=count || count>capacity || !span(names,4*length) ||
        !span(owners,4*count) || overlaps(names,4*length,owners,4*count) ||
        overlaps(callback,20,names,4*length) || overlaps(callback,20,owners,4*count)) return 0;
    R(owners+4*slot,4,value);
    if (value) return 0;
    R(names+4*slot,4,name); R(0x4f7d34,4,registry);
    if (!name || name>UINT32_MAX-31 || !span(registry,0x52) ||
        overlaps(callback,20,name,32) || overlaps(callback,20,registry,0x52)) return 0;
    R(registry+0x4c,4,list); R(registry+0x50,2,count);
    if (!count || count>bound || !span(list,4*count) || overlaps(callback,20,list,4*count)) return 0;
    for (uint32_t i=0; i<count; i++) {
        int equal;
        uint32_t candidate;
        R(list+4*i,4,candidate);
        if (!span(candidate,0x3c) || !entry_name(b,name,candidate+0x1c,&equal)) return 0;
        if (equal) { owner=candidate; break; }
    }
    if (!span(owner,0x184) || overlaps(callback,20,owner,0x184) ||
        overlaps(owner,0x184,entry,0x380) || overlaps(owners,4*length,owner,0x184) ||
        overlaps(owners,4*length,entry,0x380)) return 0;
    R(owner,4,value);
    if (value!=0x50ea80) return 0;
    R(0x50ead8,4,value);
    if (value!=0x4d8808) return 0;
    R(owner+0x160,4,value);
    if (value) return 0;
    R(owner+0x164,4,value);
    if (value && value!=entry) return 0;
    W(owners+4*slot,owner); W(owner+0x164,entry);
    /* 0025B078 leaves callback +08 untouched. */
    W(callback+4,0x46da00); W(callback+16,3); W(callback+12,owner); W(callback,0);
    W(owner+0x160,callback);
    return 1;
}

int link_entry_owner(const UpdateBus *b, uint32_t entry, uint32_t slot,
                     uint32_t capacity, uint32_t bound, uint32_t callback) {
    if (!valid(b)) return 0;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    return stage_owner_link(&staged,entry,slot,capacity,bound,callback) && commit_changes(&changes);
}

/* 0046D7B8, with the allocator and the two matrix routines supplied by
   the host. The original constructor leaves holes in the 0x80-byte block. */
static int prepare_entry_owner(const UpdateBus *b, const OwnerActivation *in,
                               const RecordLimits *lim) {
    uint32_t owner=in->owner, block=in->fresh, obj, m, key, parent, shape, value;
    Pools p;
    LiveRecord v;
    R(owner,4,value);
    if (value!=0x50ea80) return 0;
    R(0x50eae0,4,value);
    if (value!=0x46d7b8) return 0;
    R(owner+0xc0,4,value);
    if (value) return 0;
    R(owner+0xc4,4,key); R(owner+0xc8,4,obj); R(0x4f80ac,4,m);
    if (!pools(b,m,lim,&p) || !live_record(b,&p,key,&v) || v.object!=obj ||
        !clear_of_records(&p,&v,m,block,0x80)) return 0;
    R(obj+4,4,parent);
    if (!span(parent,16) || overlaps(block,0x80,parent,16)) return 0;
    R(parent+12,4,shape);
    if (!span(shape,0x3c) || overlaps(block,0x80,shape,0x3c)) return 0;

    /* 00190908, followed by publication at 0046D7EC. */
    W(block,0);
    if (!transfer(b,block+0x40,0,24)) return 0;
    for (unsigned i=0; i<12; ++i) W(block+16+4*i,i==0 || i==4 || i==8 ? 0x3f800000 : 0);
    W(block+0x68,0x3f800000); W(block+0x64,0x3e99999a);
    S(block+0x58,1,0); S(block+0x70,1,0); W(block+0x6c,0);
    W(owner+0xc0,block);
    for (unsigned i=0; i<48; i+=4) {
        Number src, local, result;
        R(in->entry_pose+i,4,src.u); R(owner+0x60+i,4,local.u); R(in->composed_pose+i,4,result.u);
        if (!(src.f>=-FLT_MAX && src.f<=FLT_MAX && local.f>=-FLT_MAX && local.f<=FLT_MAX &&
              result.f>=-FLT_MAX && result.f<=FLT_MAX)) return 0;
        W(owner+0x60+i,result.u);
    }
    if (!transfer(b,block+16,owner+0x60,48)) return 0;
    W(block,owner+0x60);

    /* 0039A158 receives owner+D0, with its last four inputs on the stack. */
    W(owner+0xe0,owner+0x84); W(owner+0x108,owner+0x150); W(owner+0x100,owner+0xcc);
    W(owner+0xe8,block+0x40); W(owner+0xfc,obj); W(owner+0xec,0); W(owner+0xe4,0);
    W(owner+0xf0,owner+0x60); W(owner+0xf4,0); W(owner+0xf8,0); W(owner+0x104,0);
    W(block+0x5c,obj);
    R(owner+0x174,4,value); W(block+0x60,value);
    R(shape+0x38,4,value); W(block+0x68,value);
    S(block+0x70,1,1);
    R(owner+0x180,4,value); W(block+0x64,value);
    return 1;
}

int activate_entry_owner(const UpdateBus *b, uint32_t gameplay, uint32_t index,
                         uint32_t slot, const OwnerActivation *in, const RecordLimits *lim) {
    uint32_t entries, count, owners, length, value;
    if (!valid(b) || !in || !lim || !span(gameplay,0x11c)) return 0;
    R(gameplay,4,value);
    if (value!=0x50e298) return 0;
    R(0x50e2e0,4,value);
    if (value!=0x454168) return 0;
    R(gameplay+0xd4,4,entries); R(gameplay+0x118,4,count);
    if (index>=count || count>in->entries || count>UINT32_MAX/0x380 ||
        !span(entries,count*0x380)) return 0;
    uint32_t entry=entries+index*0x380, block=in->fresh;
    R(entry+8,4,value); R(entry+0x8c,4,owners); R(entry+0x90,2,length);
    if (value!=in->entry_pose || !span(value,48) || !span(in->composed_pose,48) ||
        slot>=length || length>in->owners || !span(owners,4*length)) return 0;
    uint32_t owner;
    R(owners+4*slot,4,owner);
    if (owner!=in->owner || !span(owner,0x184) || !span(block,0x80) || (block&7) ||
        overlaps(block,0x80,owner,0x184) || overlaps(block,0x80,gameplay,0x11c) ||
        overlaps(block,0x80,entries,count*0x380) || overlaps(block,0x80,owners,4*length) ||
        overlaps(block,0x80,in->entry_pose,48) || overlaps(block,0x80,in->composed_pose,48) ||
        overlaps(owner,0x184,in->composed_pose,48) || overlaps(owner,0x184,entries,count*0x380) ||
        overlaps(owner,0x184,owners,4*length) || overlaps(owner,0x184,gameplay,0x11c)) return 0;
    R(owner+0x164,4,value);
    if (value && value!=entry) return 0;
    R(owner+0x160,4,value);
    if (value && (!span(value,20) || overlaps(block,0x80,value,20))) return 0;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    if (!prepare_entry_owner(&staged,in,lim) || !entry_store(&changes,owner+12,1,1)) return 0;
    /* 00454378 calls +10 (one restore); 00454390 restores again. */
    return stage_activate_owner(&staged,owner,lim) && stage_restore_owner(&staged,owner,lim) &&
           commit_changes(&changes);
}

/* 0046D958 and the parentless path through 00253F58. Pose publication
   precedes the base update even when the queue gate is clear. */
static int stage_owner_tick(const UpdateBus *b, uint32_t owner) {
    uint32_t value, obj, motion;
    if (!span(owner,0xcc)) return 0;
    R(owner,4,value);
    if (value!=0x50ea80) return 0;
    R(0x50ea8c,4,value);
    if (value!=0x46d958) return 0;
    R(owner+0xb0,4,value);
    if (value) return 0;
    R(owner+0xc8,4,obj);
    if (obj) {
        if (!span(obj,0x40) || overlaps(owner,0xcc,obj,0x40)) return 0;
        R(obj,4,value);
        if (value!=0x507150 || !transfer(b,obj+16,owner+0x60,48)) return 0;
    }
    R(owner+0xb8,4,motion);
    if (motion) {
        Number dt;
        if (!span(motion,16) || overlaps(motion,16,owner,0xcc) ||
            (obj && overlaps(motion,16,obj,0x84))) return 0;
        R(0x4f7df0,4,dt.u);
        for (unsigned i=0; i<8; i+=4) {
            Number rate, position;
            R(motion+i,4,rate.u); R(motion+8+i,4,position.u);
            position.f+=rate.f*dt.f;
            if (!(position.f>=-FLT_MAX && position.f<=FLT_MAX)) return 0;
            W(motion+8+i,position.u);
        }
    }
    R(owner+12,1,value);
    return !value || queue_update(b,owner);
}

int update_record_owner(const UpdateBus *b, uint32_t owner) {
    if (!valid(b)) return 0;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    return stage_owner_tick(&staged,owner) && commit_changes(&changes);
}

int record_owner_motion(const UpdateBus *b, uint32_t entry, uint32_t slot,
                        uint32_t capacity, OwnerMotion *request) {
    uint32_t count, owners, owner, value, mode, block, arg;
    if (!b || !b->load || !request || !span(entry,0x380)) return 0;
    R(entry+0x90,2,count); R(entry+0x8c,4,owners);
    if (slot>=count || count>capacity || !span(owners,4*count)) return 0;
    R(owners+4*slot,4,owner);
    if (!span(owner,0x169)) return 0;
    R(owner,4,value);
    if (value!=0x50ea80) return 0;
    R(0x50eadc,4,value);
    if (value!=0x4d8800) return 0;
    R(owner+0x164,4,value);
    if (value!=entry) return 0;
    R(owner+0x168,1,mode); R(owner+0xc0,4,block);
    if (!span(block,0x80) || (block&7)) return 0;
    R(block,4,value);
    if (value!=owner+0x60) return 0;
    if (mode) {
        Number dt;
        R(0x4f7df0,4,dt.u);
        if (!(dt.f>=-FLT_MAX && dt.f<=FLT_MAX)) return 0;
        arg=dt.u;
    } else {
        R(entry+8,4,arg);
        if (!span(arg,48)) return 0;
    }
    *request=(OwnerMotion){mode ? 0x190a28u : 0x191008u,block,arg};
    return 1;
}

static EntryResult stage_entry(const UpdateBus *b, uint32_t owner, uint32_t index,
                               uint32_t fresh, const EntryLimits *lim) {
    uint32_t entries, count, value, def, key=UINT16_MAX;
    if (!span(owner,0xc6)) return ENTRY_ERROR;
    R(owner+0xc0,4,entries); R(owner+0xc4,2,count);
    if (index>=count || count>lim->entries || !span(entries,0x50*count)) return ENTRY_ERROR;
    uint32_t entry=entries+0x50*index, matrix;
    if (!entry_definition(b,entry+0x30,lim->definitions,&def)) return ENTRY_ERROR;
    if (def) R(def+0xc4,4,key);
    /* 0046EA18 branches to the permanent loop at 0046EB88. */
    if (key==UINT16_MAX) return ENTRY_ERROR;
    W(entry,key);
    if (!entry_pose(b,owner,entry,lim,&matrix)) return ENTRY_ERROR;

    Pools p;
    LiveRecord v;
    uint32_t m;
    R(0x4f80ac,4,m);
    if (!pools(b,m,&lim->pools,&p) || !live_record(b,&p,key,&v)) return ENTRY_ERROR;
    uint32_t obj=v.object;
    W(entry+4,obj);
    for (unsigned i=0; i<48; i+=4) {
        Number part;
        R(matrix+i,4,part.u);
        if (!(part.f>=-FLT_MAX && part.f<=FLT_MAX)) return ENTRY_ERROR;
        W(obj+16+i,part.u);
    }
    R(def+0xc8,1,value);
    if (!value) return ENTRY_POSE_ONLY;

    /* 0046EB2C: manager +34 -> 002B3268. Mark the object via 002B2EA0
       before the lower-level release; +20 does not undo that mark. */
    if (!span(fresh,0x90) || (fresh&7) || !clear_of_records(&p,&v,m,fresh,0x90) ||
        overlaps(fresh,0x90,owner,0xc6) || overlaps(fresh,0x90,matrix,48) ||
        overlaps(fresh,0x90,entries,0x50*count)) return ENTRY_ERROR;
    R(0x5071c8+0x34,4,value);
    if (value!=0x2b3268) return ENTRY_ERROR;
    R(0x5071c8+0x20,4,value);
    if (value!=0x2b3110) return ENTRY_ERROR;
    if (!mark_object(b,obj) || !release_record(b,m,key,&lim->pools)) return ENTRY_ERROR;
    W(entry+8,fresh);
    if (!bind_holder(b,fresh,obj,0)) return ENTRY_ERROR;
    W(fresh+16,matrix);
    if (!register_holder(b,m,fresh,0,&lim->pools,&value) || value!=key) return ENTRY_ERROR;
    W(entry,value);
    return ENTRY_REPLACED;
}

EntryResult update_holder_entry(const UpdateBus *b, uint32_t owner, uint32_t index,
                                uint32_t fresh, const EntryLimits *lim) {
    if (!valid(b) || !lim) return ENTRY_ERROR;
    EntryChanges changes;
    UpdateBus staged=stage_changes(&changes,b);
    EntryResult result=stage_entry(&staged,owner,index,fresh,lim);
    if (result==ENTRY_ERROR) return result;
    return commit_changes(&changes) ? result : ENTRY_ERROR;
}

/* 002B7298 and body slot +28 (003EEA88). */
static int prepare(const UpdateBus *b, uint32_t h, uint32_t p, uint32_t matrix) {
    uint32_t target;
    if (p) {
        R(0x50c890,4,target);
        if (target!=0x3eea88 || !transfer(b,h+0x50,p+0x40,24)) return 0;
        for (unsigned i=0; i<12; i+=4) {
            Number shift, pos, total;
            R(p+0xc0+i,4,shift.u); R(p+0x84+i,4,pos.u); R(p+0xd8+i,4,total.u);
            pos.f+=shift.f; total.f+=shift.f;
            W(p+0x84+i,pos.u); W(p+0xd8+i,total.u); W(p+0xc0+i,0);
        }
    }
    if (!transfer(b,h+0x20,matrix,48) || !transfer(b,h+0x80,h+0x78,8) ||
        !transfer(b,h+0x78,0,8)) return 0;
    W(h+0x70,0); S(h+0x88,1,0);
    return 1;
}

/* 002B7030: prepare, dispatch the timed method and publish the body pose.
   The caller controls scheduling; this function never scans grid groups. */
int step_holder(const UpdateBus *b, uint32_t h) {
    uint32_t p, matrix, ready, table, target, shape;
    if (!valid(b) || !span(h,0x90)) return 0;
    R(h+12,4,p); R(h+16,4,matrix); R(h+0x8a,1,ready);
    if ((!ready || p) && !span(matrix,48)) return 0;
    if (p) {
        if (!span(p,0x1b0)) return 0;
        R(p+0x1ac,4,table);
        if (table!=0x50c868) return 0;
    }
    if (!ready && !prepare(b,h,p,matrix)) return 0;
    if (p) {
        Number dt;
        R(table+0x20,4,target); R(0x4f7df0,4,dt.u);
        if (target!=0x3edd08 || !step_body(b,p,dt.f)) return 0;
    }
    S(h+0x8a,1,0);
    if (!p || matrix==p+0x60) return 1;
    if (!transfer(b,matrix,p+0x60,48)) return 0;
    R(h+8,4,shape);
    if (shape) {
        uint32_t enabled;
        if (!span(shape,0x38)) return 0;
        R(shape+7,1,enabled);
        if (enabled) return adjust_origin(b,matrix,shape,1);
    }
    return 1;
}

unsigned pad_copy_size(const uint8_t *packet, unsigned size) {
    if (!packet || size<4) return 0;
    unsigned count=(packet[1]&0x79)==0x79 ? 20 : (packet[1]&0xf0)==0x40 ? 4 : 8;
    return size>=count ? count : 0;
}

/* 0014320C through 0014336C, excluding actuator handling. Zero size means
   the platform read failed. Short successful packets must not change state. */
int apply_pad(const UpdateBus *b, uint32_t p, const uint8_t *packet, unsigned size) {
    if (!valid(b) || !span(p,0x18c)) return 0;
    if (!size) {
        W(p+0x17c,0); W(p+0x188,0); S(p+0x142,2,65535);
        return 1;
    }
    unsigned count=pad_copy_size(packet,size);
    if (!count) return 0;
    uint32_t previous;
    R(p+0x17c,4,previous); W(p+0x188,previous);
    for (unsigned i=0; i<count; i++) S(p+0x140+i,1,packet[i]);
    S(p+0x178,1,count==20);
    W(p+0x17c,65535u^((unsigned)packet[2]<<8 | packet[3]));
    return 1;
}

static int vector(const UpdateBus *b, uint32_t p, float v[3], int write) {
    for (unsigned i=0; i<3; i++) {
        Number value;
        if (write) { value.f=v[i]; W(p+4*i,value.u); }
        else { R(p+4*i,4,value.u); v[i]=value.f; }
    }
    return 1;
}

/* 00468B84..00468D00: damping, then a vertical force one local unit
   below the center. The cross product adds a moment about the center. */
static int embedded_motion(const UpdateBus *b, uint32_t o) {
    uint32_t p=o+0x130;
    float axes[3][3], pos[3], force[3], torque[3], arm[3];
    Number linear, angular, down, dt;
    R(o+0x368,4,linear.u); R(o+0x36c,4,angular.u); R(o+0x374,4,down.u);
    W(p+0x84,0); W(p+0x88,0); W(p+0x8c,0);
    for (unsigned j=0; j<3; j++)
        if (!vector(b,p+0x60+12*j,axes[j],0)) return 0;
    if (!vector(b,p+0x84,pos,0) || !vector(b,p+0x90,force,0) ||
        !vector(b,p+0x9c,torque,0)) return 0;
    float applied[]={0,-down.f,0};
    for (unsigned i=0; i<3; i++) {
        Number v,w;
        R(p+0x40+4*i,4,v.u); R(p+0x4c+4*i,4,w.u);
        force[i]=(force[i]+(-linear.f)*v.f)+applied[i];
        torque[i]+=(-angular.f)*w.f;
        arm[i]=(((axes[0][i]*0.0f-axes[1][i])+axes[2][i]*0.0f)+pos[i])-pos[i];
    }
    for (unsigned i=0; i<3; i++) {
        unsigned j=(i+1)%3, k=(i+2)%3;
        torque[i]+=arm[j]*applied[k]-arm[k]*applied[j];
    }
    if (!vector(b,p+0x90,force,1) || !vector(b,p+0x9c,torque,1)) return 0;
    R(0x4f7df0,4,dt.u);
    return step_body(b,p,dt.f);
}

static int motion_item(const UpdateBus *b, uint32_t o, unsigned i, uint32_t *p) {
    uint32_t entries;
    R(o+0x120,4,entries);
    if (!span(entries,4*i+4)) return 0;
    R(entries+4*i,4,*p);
    return span(*p,0x281);
}

/* Only the physics region 00468B6C..00468F53. The caller handles the
   enclosing object's setup, post-update logic and other event services. */
int schedule_motion(const UpdateBus *b, uint32_t o, uint32_t *budget, const MotionHooks *hooks) {
    uint32_t active, single, count;
    if (!valid(b) || !span(o,0x398) || !budget) return 0;
    R(o+0x350,4,active);
    if (!active) return 1;
    R(o+0x37c,1,single);
    if (single) {
        if (!*budget) return 0;
        --*budget;
        return embedded_motion(b,o);
    }
    float sum[3]={0,0,0};
    unsigned stepped=0;
    for (unsigned i=0;; i++) {
        R(o+0x124,2,count);
        if (count>65535) return 0;
        if (i>=count) break;
        uint32_t p, enabled, manager, table, target;
        if (!*budget || !motion_item(b,o,i,&p)) return 0;
        --*budget;
        R(p+0x280,1,enabled);
        if (!enabled) continue;
        float force[3], start[3], end[3], hit[3];
        if (!hooks || !hooks->query || !hooks->center || !vector(b,p+0xd0,force,0)) return 0;
        force[0]+=0.0f; force[1]+=-9.8f; force[2]+=0.0f;
        if (!vector(b,p+0xd0,force,1)) return 0;
        Number dt;
        R(0x4f7df0,4,dt.u);
        if (!step_body(b,p+0x40,dt.f) || !motion_item(b,o,i,&p) ||
            !vector(b,p+0x24,start,0) || !vector(b,p+0xc4,end,0)) return 0;
        R(0x4f80ac,4,manager);
        if (!span(manager,0x88)) return 0;
        R(manager+0x84,4,table);
        if (!span(table,0xe8)) return 0;
        R(table+0xe4,4,target);
        if (!target || (target&3)) return 0;
        int result=hooks->query(b->state,manager,target,start,end,hit);
        if (result==1) {
            if (!hooks->impact || !motion_item(b,o,i,&p)) return 0;
            S(p+0x280,1,0);
            if (!hooks->impact(b->state,hit)) return 0;
        } else if (result!=0) return 0;
        if (!motion_item(b,o,i,&p) || !vector(b,p+0xc4,end,0) ||
            !vector(b,p+0x24,end,1)) return 0;
        for (unsigned j=0; j<3; j++) sum[j]+=end[j];
        stepped++;
    }
    if (!stepped) return 1;
    float scale=1.0f/stepped;
    for (unsigned j=0; j<3; j++) sum[j]*=scale;
    return hooks->center(b->state,o,sum);
}
