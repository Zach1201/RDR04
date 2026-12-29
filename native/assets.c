#include "assets.h"

enum { SECTOR=2048 };
static uint32_t le(const uint8_t *p) {
    return p[0] | p[1]<<8 | p[2]<<16 | (uint32_t)p[3]<<24;
}
static uint32_t be(const uint8_t *p) {
    return p[3] | p[2]<<8 | p[1]<<16 | (uint32_t)p[0]<<24;
}
static int range(const Disc *d, uint64_t off, uint32_t n) {
    return d && d->read && off<=d->size && n<=d->size-off;
}
static int read_at(const Disc *d, uint64_t off, uint8_t *dest, uint32_t n) {
    return range(d,off,n) && d->read(d->state,off,dest,n);
}
static int extent(const Disc *d, const uint8_t *r, Extent *e) {
    if (r[1] || r[26] || r[27] || (r[25]&0x80) ||
        le(r+2)!=be(r+6) || le(r+10)!=be(r+14)) return 0;
    e->start=(uint64_t)le(r+2)*SECTOR;
    e->size=le(r+10);
    return range(d,e->start,e->size);
}
static unsigned upper(unsigned c) {
    return c>='a' && c<='z' ? c-32 : c;
}
static int matches(const uint8_t *name, unsigned n, const char *want, unsigned length) {
    if (n>=2 && name[n-2]==';' && name[n-1]=='1') n-=2;
    if (n!=length) return 0;
    for (unsigned i=0; i<n; i++) if (upper(name[i])!=upper((uint8_t)want[i])) return 0;
    return 1;
}
int iso_find(const Disc *d, const char *path, Extent *file) {
    uint8_t block[SECTOR];
    Extent dir;
    if (!path || !file || !read_at(d,16*SECTOR,block,SECTOR) ||
        block[0]!=1 || le(block+1)!=0x30304443 || block[5]!='1' || block[6]!=1 ||
        le(block+128)!=0x00080800 || block[156]<34 || !(block[181]&2) ||
        !extent(d,block+156,&dir)) return 0;
    for (unsigned depth=0; depth<8; depth++) {
        unsigned length=0;
        while (path[length] && path[length]!='/') {
            if (length==221 || (uint8_t)path[length]<32 || (uint8_t)path[length]>126 ||
                path[length]=='\\' || path[length]==';') return 0;
            length++;
        }
        if (!length || (path[0]=='.' && (length==1 || (length==2 && path[1]=='.'))) ||
            dir.size>16*1024*1024) return 0;
        int found=0;
        for (uint32_t off=0; off<dir.size && !found; off+=SECTOR) {
            unsigned n=dir.size-off;
            if (n>SECTOR) n=SECTOR;
            if (!read_at(d,dir.start+off,block,n)) return 0;
            for (unsigned i=0; i<n && block[i]; i+=block[i]) {
                const uint8_t *r=block+i;
                if (r[0]<34 || r[0]>n-i || !r[32] || r[32]+33>r[0]) return 0;
                if (!matches(r+33,r[32],path,length)) continue;
                if (!path[length]) return !(r[25]&2) && extent(d,r,file);
                if (!(r[25]&2) || !extent(d,r,&dir)) return 0;
                found=1;
                break;
            }
        }
        if (!found) return 0;
        path+=length+1;
    }
    return 0;
}

static int valid(const Disc *d, const Archive *a) {
    return a && range(d,a->file.start,a->file.size) && a->count && a->names_bytes &&
        a->count<=a->directory_bytes/16 && !(a->directory_bytes%SECTOR) &&
        !(a->names_bytes%SECTOR) &&
        (uint64_t)SECTOR+a->directory_bytes+a->names_bytes<=a->file.size;
}

/* 002CB440: the first sector precedes two separately padded tables.
   Keep names as opaque offsets; only handle plain directory fields. */
int archive_open(const Disc *d, const char *path, Archive *a) {
    uint8_t h[16];
    if (!a || !iso_find(d,path,&a->file) || a->file.size<SECTOR ||
        !read_at(d,a->file.start,h,sizeof h) ||
        (le(h)!=0x65766144 && le(h)!=0x45564144)) return 0;
    a->count=le(h+4); a->directory_bytes=le(h+8); a->names_bytes=le(h+12);
    return valid(d,a);
}
int archive_entry(const Disc *d, const Archive *a, uint32_t index, Asset *e) {
    uint8_t row[16];
    if (!e || !valid(d,a) || index>=a->count ||
        !read_at(d,a->file.start+SECTOR+16ull*index,row,sizeof row)) return 0;
    e->name_offset=le(row); e->offset=le(row+4); e->size=le(row+8); e->stored=le(row+12);
    return e->name_offset<a->names_bytes && e->offset>=SECTOR+a->directory_bytes+a->names_bytes &&
        e->offset<=a->file.size && e->stored<=a->file.size-e->offset && e->stored<=e->size;
}
int archive_load(const Disc *d, const Archive *a, uint32_t index,
                 uint8_t *scratch, uint32_t capacity, uint8_t *out, uint32_t size) {
    Asset e;
    if (!out || !archive_entry(d,a,index,&e) || e.size>size) return 0;
    uint64_t pos=a->file.start+e.offset;
    if (e.size==e.stored) return !e.size || read_at(d,pos,out,e.size);
    if (!scratch || e.stored>capacity || scratch==out) return 0;
    return read_at(d,pos,scratch,e.stored) && inflate_raw(scratch,e.stored,out,e.size);
}
