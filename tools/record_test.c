#include "../native/update.h"

/* Restrict writes to the synthetic 64 KiB fixture. Read table words directly
   from the caller's checked stage 2 image; never link them into the test. */
typedef struct {
    uint8_t *ram;
    const uint8_t *image;
    unsigned writes, restores;
} Fixture;

static int load(void *state, uint32_t p, unsigned width, uint32_t *value) {
    Fixture *f=state;
    const uint8_t *src;
    if ((width!=1 && width!=2 && width!=4) || (p&(width-1))) return 0;
    if (width==4 && p==0x4f7d34) src=f->ram+0x110;
    else if (width==4 && p==0x4f7e0c) src=f->ram+0x114;
    else if (width==4 && p==0x4f80ac) src=f->ram+0x118;
    else if (width==4 && p==0x4f7df0) src=f->ram+0x120;
    else if (width==4 && p==0x79eea4) src=f->ram+0x124;
    else if (width==4 && p==0x79eea8) src=f->ram+0x128;
    else if (p<=65536-width) src=f->ram+p;
    else if (p>=0x100000 && p-0x100000<=4497384-width) src=f->image+(p-0x100000);
    else return 0;
    *value=0;
    for (unsigned i=0; i<width; ++i) *value|=(uint32_t)src[i]<<(8*i);
    return 1;
}

static int store(void *state, uint32_t p, unsigned width, uint32_t value) {
    Fixture *f=state;
    if ((width!=1 && width!=2 && width!=4) || (p&(width-1)) || p>65536-width) return 0;
    ++f->writes;
    if (p==0x8448 && width==1 && !value) ++f->restores;
    for (unsigned i=0; i<width; ++i) f->ram[p+i]=(uint8_t)(value>>(8*i));
    return 1;
}

static int word(void *state, uint32_t p, uint32_t value) {
    return store(state,p,4,value);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int probe_record(uint8_t *ram, const uint8_t *image) {
    Fixture f={ram,image,0,0};
    UpdateBus bus={&f,load,0,word,store};
    RecordLimits lim={6,4,10,8};
    if (ram[0x100]==6) lim.groups=84;
    if (ram[0x103]) {
        EntryLimits limits={lim,2,3,2,2};
        int ok=0, state;
        switch (ram[0x103]) {
            case 1: ok=place_record(&bus,0x8000,7,RECORD_GROUP_ONE,&lim); break;
            case 2: ok=place_record(&bus,0x8000,7,RECORD_GRID,&lim); break;
            case 3: ok=setup_record_owner(&bus,0x6000,0x6180,&limits); break;
            case 4: ok=restore_owner_record(&bus,0x6000,&lim); break;
            case 5: ok=activate_record_owner(&bus,0x6000,&lim); break;
            case 6: ok=setup_record_owner(&bus,0x6000,0x6180,&limits) &&
                       activate_record_owner(&bus,0x6000,&lim); break;
            case 7: ok=activate_record_owner(&bus,0x6000,&lim) &&
                       restore_owner_record(&bus,0x6000,&lim); break;
            case 10:
            case 11: {
                uint32_t callback;
                if (!load(&f,0x12c,4,&callback)) return -4;
                ok=link_entry_owner(&bus,0x4380,1,2,3,callback);
                if (!ok || ram[0x103]==10) break;
            }
            /* fall through */
            case 8: {
                OwnerActivation input={2,2,0x6000,0x5100,0x5200,0};
                if (!load(&f,0x11c,4,&input.fresh)) return -4;
                ok=activate_entry_owner(&bus,0x3000,1,1,&input,&lim);
                if (ok && f.restores!=2) return -6;
                if (ok && ram[0x103]==11) ok=update_record_owner(&bus,0x6000);
                break;
            }
            case 9: ok=update_record_owner(&bus,0x6000); break;
            case 12: {
                OwnerMotion request={0,0,0};
                ok=record_owner_motion(&bus,0x4380,1,2,&request);
                if (f.writes || (!ok && (request.target || request.block || request.argument))) return -7;
                if (ok) {
                    word(&f,0x130,request.target);
                    word(&f,0x134,request.block);
                    word(&f,0x138,request.argument);
                }
                break;
            }
        }
        if (!ok) return f.writes ? -1 : 0;
        if (!object_state_test(&bus,0x8400,&state)) return -5;
        ram[0x104]=(uint8_t)state;
        return 1;
    }
    if (ram[0x102]) {
        EntryLimits limits={lim,2,3,2,2};
        uint32_t fresh;
        if (!load(&f,0x11c,4,&fresh)) return -4;
        EntryResult result=update_holder_entry(&bus,0x6000,1,fresh,&limits);
        return result==ENTRY_ERROR && f.writes ? -1 : (int)result;
    }
    if (!ram[0x101] && !release_record(&bus,0x8000,7,&lim)) return f.writes ? -1 : 0;
    if (ram[0x100]==1) {
        uint32_t record;
        if (!take_record(&bus,0x8000,6,&record) || record!=0xa2c0) return -2;
    } else if (ram[0x100]>=2) {
        uint32_t key=0;
        if (!register_holder(&bus,0x8000,0x8600,ram[0x100]==3,&lim,&key))
            return f.writes ? -1 : 0;
        if (key==UINT16_MAX) return 2;
        if (key!=7) return -3;
    }
    return 1;
}
