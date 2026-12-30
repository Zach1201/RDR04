#include "../native/runtime.h"
#include <stdio.h>
#include <string.h>

static uint8_t memory[GUEST_BYTES];

static uint32_t bits(float value) {
    union { float f; uint32_t u; } word={value};
    return word.u;
}

static int image(const char *path) {
    FILE *file=fopen(path,"rb");
    if (!file || fread(memory+GUEST_IMAGE,1,IMAGE_BYTES,file)!=IMAGE_BYTES) {
        if (file) fclose(file);
        return 0;
    }
    return !fclose(file);
}

static int load_word(Runtime *rt, uint32_t address, uint32_t *value) {
    return rt->bus.load(rt,address,4,value);
}

int main(int argc, char **argv) {
    Runtime rt;
    uint32_t holder, object, parent, shape;
    float center[3], start[3], end[3], hit[3];
    int result;
    if (argc!=2 || !image(argv[1]) ||
        !runtime_init(&rt,memory,sizeof memory,1))
        return 1;
    rt.budget=5+rt.count*30;
    if (!load_word(&rt,rt.records+0x14,&holder) || !holder ||
        !load_word(&rt,holder,&object) || !object ||
        !load_word(&rt,object+4,&parent) || !parent ||
        !load_word(&rt,parent+12,&shape) || !shape ||
        !transform_point(&rt.bus,shape,object+16,center) ||
        !rt.bus.store_word(&rt,shape+0x38,bits(0.5f)))
        return 2;
    for (unsigned i=0; i<3; i++) {
        start[i]=center[i];
        end[i]=center[i];
    }
    start[0]-=1.0f;
    end[0]+=1.0f;
    result=rt.hooks.query(&rt,rt.manager,0x2bf168,start,end,hit);
    if (result!=1 || hit[0]!=center[0] || hit[1]!=center[1] ||
        hit[2]!=center[2]) {
        return 3;
    }
    start[1]+=2.0f;
    end[1]+=2.0f;
    if (rt.hooks.query(&rt,rt.manager,0x2bf168,start,end,hit)!=0 ||
        rt.hooks.query(&rt,rt.manager,0x2bf169,start,end,hit)!=-1 ||
        rt.queries!=2)
        return 4;
    uint32_t heads, group;
    if (!load_word(&rt,rt.manager+0xe0,&heads) ||
        !rt.bus.load(&rt,rt.records+16,2,&group) || group<2 || group>=12) return 5;
    start[1]=end[1]=center[1];
    hit[0]=-123;
    if (!rt.bus.store_small(&rt,heads+10*group,2,65535)) return 6;
    for (unsigned g=0;g<2;g++) {
        if (!rt.bus.store_small(&rt,heads+10*g,2,0) ||
            !rt.bus.store_small(&rt,rt.records+16,2,g) ||
            rt.hooks.query(&rt,rt.manager,0x2bf168,start,end,hit)!=0 ||
            hit[0]!=-123 || !rt.bus.store_small(&rt,heads+10*g,2,65535)) return 7;
    }
    if (!rt.bus.store_small(&rt,rt.records+16,2,group) ||
        !rt.bus.store_small(&rt,heads+10*group+6,2,0) ||
        rt.hooks.query(&rt,rt.manager,0x2bf168,start,end,hit)!=1) return 8;
    hit[0]=-123;
    if (!rt.bus.store_small(&rt,rt.records,2,0) ||
        rt.hooks.query(&rt,rt.manager,0x2bf168,start,end,hit)!=-1 ||
        hit[0]!=-123) return 9;
    if (!runtime_init(&rt,memory,sizeof memory,2)) return 10;
    rt.budget=16;
    /* A duplicate can fit within the pool count when another record is detached. */
    if (!load_word(&rt,rt.manager+0xe0,&heads) ||
        !rt.bus.load(&rt,rt.records+16,2,&group) ||
        !rt.bus.store_small(&rt,heads+10*group,2,0) ||
        !rt.bus.store_small(&rt,heads+10*group+6,2,0) ||
        !rt.bus.store_small(&rt,rt.records,2,65535) ||
        rt.hooks.query(&rt,rt.manager,0x2bf168,start,end,hit)!=-1 ||
        hit[0]!=-123) return 11;
    puts("PASS query hit/miss, invalid target, free/parked exclusion, secondary chain, cycle and duplicate");
    return 0;
}
