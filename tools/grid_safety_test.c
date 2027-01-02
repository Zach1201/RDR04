#include "../native/update.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { RAM_BYTES=0x10000, MANAGER=0x1000, TABLE=0x2000,
       HEADS=0x3000, RECORDS=0x4000, HOLDER=0x6000, OBJECT=0x7000 };
static uint8_t ram[RAM_BYTES];

static void put(uint32_t address, unsigned width, uint32_t value) {
    for (unsigned i=0; i<width; ++i) ram[address+i]=(uint8_t)(value>>(8*i));
}
static int load(void *state, uint32_t address, unsigned width, uint32_t *value) {
    uint8_t *memory=state;
    if (!value || (width!=1 && width!=2 && width!=4) ||
        address>RAM_BYTES-width) return 0;
    *value=0;
    for (unsigned i=0; i<width; ++i) *value|=(uint32_t)memory[address+i]<<(8*i);
    return 1;
}
static int store_word(void *state, uint32_t address, uint32_t value) {
    if ((address&3) || address>RAM_BYTES-4) return 0;
    put(address,4,value);
    (void)state;
    return 1;
}
static int store_small(void *state, uint32_t address, unsigned width,
                       uint32_t value) {
    if ((width!=1 && width!=2) || address>RAM_BYTES-width) return 0;
    put(address,width,value);
    (void)state;
    return 1;
}
static uint32_t get16(uint32_t address) {
    return ram[address] | ((uint32_t)ram[address+1]<<8);
}

static void setup(UpdateBus *bus) {
    memset(ram,0,sizeof ram);
    *bus=(UpdateBus){ram,load,0,store_word,store_small};
    put(MANAGER+0x84,4,TABLE);
    put(TABLE+0x134,4,0x2b84a0);
    put(TABLE+0x120,4,0x4c2178);
    put(MANAGER+0x04,2,1);
    put(MANAGER+0x24,2,1);
    put(MANAGER+0x0dc,2,4);
    put(MANAGER+0x34,4,RECORDS);
    put(MANAGER+0x0e0,4,HEADS);
    put(MANAGER+0x0b0,4,0);
    put(MANAGER+0x0b8,4,0);
    put(MANAGER+0x0bc,4,10);
    put(MANAGER+0x0c4,4,10);
    put(MANAGER+0x0c8,2,0);
    put(MANAGER+0x0ca,2,1);
    put(MANAGER+0x0cc,2,0);
    put(MANAGER+0x0ce,2,0);
    put(MANAGER+0x0d4,4,1);
    put(MANAGER+0x01,1,0);
    put(MANAGER+0x08,4,0x8000);
    put(MANAGER+0x0c,4,0x8100);
    put(MANAGER+0x26,2,1);
    put(MANAGER+0x8e,2,0);
    put(MANAGER+0x90,4,0x9200);
    put(MANAGER+0x94,4,0x9000);
    put(HEADS+10*2,2,0);
    put(HEADS+10*3,2,UINT16_MAX);
    put(RECORDS+0x10,2,2);
    put(RECORDS+0x14,4,HOLDER);
    put(RECORDS+0x00,2,UINT16_MAX);
    put(RECORDS+0x02,2,UINT16_MAX);
    put(HOLDER,4,OBJECT);
    put(HOLDER+4,2,0);
    put(OBJECT+4,4,0);
    put(OBJECT+0x34,4,0);
    put(OBJECT+0x3c,4,0);
}

static int malformed(UpdateBus *bus) {
    put(RECORDS,2,1); /* index 1 is outside the one-record pool */
    put(RECORDS+704+2,2,0xbeef); /* adjacent record must not be touched */
    if (update_record(bus,MANAGER,RECORDS)!=0 ||
        ram[RECORDS+704+2]!=0xef || ram[RECORDS+704+3]!=0xbe)
        return 0;
    return 1;
}

static int valid(UpdateBus *bus) {
    put(RECORDS,2,UINT16_MAX);
    if (update_record(bus,MANAGER,RECORDS)!=1) return 0;
    return get16(RECORDS+0x10)==3 &&
           get16(HEADS+10*2)==UINT16_MAX &&
           get16(HEADS+10*3)==0;
}

int main(void) {
    UpdateBus bus;
    setup(&bus);
    if (!malformed(&bus)) {
        fputs("FAIL malformed record link changed state\n",stderr);
        return 1;
    }
    setup(&bus);
    if (!valid(&bus)) {
        fputs("FAIL valid record move rejected\n",stderr);
        return 2;
    }
    puts("PASS record-link bounds reject corruption and preserve valid movement");
    return 0;
}
