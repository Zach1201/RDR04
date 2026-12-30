#ifndef RDR_SYNTHETIC_SERVICES_H
#define RDR_SYNTHETIC_SERVICES_H

#include <stdint.h>

/* Only the synthetic harness's observed dispatch/table words are provided.
   These are data for checked guest-bus lookups, not executable guest code. */
static uint32_t synthetic_load_le32(const uint8_t *memory, uint32_t address) {
    return (uint32_t)memory[address] |
           (uint32_t)memory[address+1]<<8 |
           (uint32_t)memory[address+2]<<16 |
           (uint32_t)memory[address+3]<<24;
}

static int seed_service_word(uint8_t *memory, uint32_t address, uint32_t value) {
    uint32_t current=synthetic_load_le32(memory,address);
    if (current && current!=value) return 0;
    memory[address]=(uint8_t)value;
    memory[address+1]=(uint8_t)(value>>8);
    memory[address+2]=(uint8_t)(value>>16);
    memory[address+3]=(uint8_t)(value>>24);
    return 1;
}

static int seed_synthetic_services(uint8_t *memory) {
    return seed_service_word(memory,0x5071c8+0x120,0x004c2178) &&
           seed_service_word(memory,0x5071c8+0x134,0x002b84a0) &&
           seed_service_word(memory,0x5071c8+0x0c,0x002b2f48) &&
           seed_service_word(memory,0x507150+0x38,0x002b2ec0) &&
           seed_service_word(memory,0x507508+0x18,0x002b6e28) &&
           seed_service_word(memory,0x507508+0x0c,0x002b7030) &&
           seed_service_word(memory,0x505040+0x0c,0x004c50d0) &&
           seed_service_word(memory,0x50e950+0x0c,0x00468b18) &&
           seed_service_word(memory,0x50c868+0x20,0x003edd08) &&
           seed_service_word(memory,0x50c868+0x24,0x003ede40) &&
           seed_service_word(memory,0x50c868+0x28,0x003eea88) &&
           seed_service_word(memory,0x50c868+0x50,0x004bda70) &&
           seed_service_word(memory,0x5071c8+0xe4,0x002bf168);
}

#endif
