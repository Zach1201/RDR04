#include "../native/update.h"
#include <stdio.h>
#include <string.h>

/* Synthetic object addresses. Only dispatch tables come from the local image. */
static unsigned char ram[0x800000];
static UpdateBus bus;
static uint32_t budget;
static int trace;

static void put(uint32_t address, uint32_t value) {
    memcpy(ram + address, &value, 4);
}

static int load(void *state, uint32_t address, unsigned width, uint32_t *value) {
    if (address > sizeof ram - width) return 0;
    *value = 0;
    memcpy(value, (unsigned char *)state + address, width);
    return 1;
}

static int store_word(void *state, uint32_t address, uint32_t value) {
    (void)state;
    if ((address & 3) || address > sizeof ram - 4) return 0;
    put(address, value);
    return 1;
}

static int store_small(void *state, uint32_t address, unsigned width, uint32_t value) {
    if ((width != 1 && width != 2) || address > sizeof ram - width) return 0;
    memcpy((unsigned char *)state + address, &value, width);
    return 1;
}

static int query(void *state, uint32_t m, uint32_t target, const float *a, const float *b, float *hit) {
    (void)state;
    if (m!=0x8000 || target!=0x2bf168 || ram[0x130]>=2) return -1;
    unsigned index=ram[0x130]++;
    memcpy(ram+0x200+24*index,a,12);
    memcpy(ram+0x20c+24*index,b,12);
    memcpy(hit,ram+0x280,12);
    return ram[0x101]==4 && !index;
}
static int impact(void *state, const float *hit) {
    (void)state;
    memcpy(ram+0x250,hit,12);
    return 1;
}
static int center(void *state, uint32_t owner, const float *pos) {
    (void)state;
    if (owner!=0x4000) return 0;
    memcpy(ram+0x240,pos,12);
    return 1;
}

static int dispatch(void *state, uint32_t target, uint32_t node, uint32_t arg) {
    (void)state;
    if (trace == 5 && (node == 0xa380 || ram[0x100]==8) && !arg) {
        if (target == 0x4bda70) { put(0x128,target); return 1; }
    }
    if (trace == 5 && target == 0x3ede40) {
        put(0x108, node);
        put(0x10c, arg);
        memcpy(ram+0x110, ram+node+0x90, 24);
        float dt;
        memcpy(&dt, &arg, 4);
        return integrate_body(&bus, node, dt);
    }
    if (trace == 4) {
        if (target == 0x2b2ec0) return snapshot_transform(&bus, node);
        if (target == 0x2bc400) return update_record(&bus, node, arg);
        return 0;
    }
    if (trace == 3) return target == 0x2bc400;
    if (trace == 2) {
        if (target == 0x2b2f48) return update_records(&bus, node, &budget);
        if (target != 0x2bc400 && target != 0x9000) return 0;
        printf("%08X:%08X:%08X\n", target, node, arg);
        if (target == 0x9000) put(arg, 0xffff);
        return 1;
    }
    if (target == 0x182718) return update_children(&bus, node, &budget);
    if (target != 0x4c50d0 && target != 0x24a0d0) return 0;
    if (trace) printf("%08X:%08X\n", target, node);
    put(node + 8, 0); /* Detach during dispatch. Saved sibling must still run. */
    return 1;
}

static void node(uint32_t address, uint32_t table, uint32_t sibling, int enabled) {
    put(address, table);
    put(address + 8, sibling);
    ram[address + 12] = (unsigned char)enabled;
}

static uint32_t bits(float f) {
    uint32_t result;
    memcpy(&result, &f, 4);
    return result;
}

static void derived_float(uint32_t address, float value) {
    put(address, bits(value));
}

static void init_derived(uint32_t body, uint32_t linear, uint32_t angular) {
    static const float coupling[9] =
        {0.1f,0.13f,0.16f,0.19f,0.22f,0.25f,0.28f,0.31f,0.34f};
    static const float angular_terms[9] =
        {0.2f,0.22f,0.24f,0.26f,0.28f,0.30f,0.32f,0.34f,0.36f};
    static const float tensor_terms[9] =
        {0.3f,0.31f,0.32f,0.33f,0.34f,0.35f,0.36f,0.37f,0.38f};
    memset(ram + body, 0, 0x220);
    for (unsigned i=0; i<0x220; i+=4) put(body+i,bits(0.125f));
    put(body+0x1a0,1);
    put(body+0x1a4,0);
    put(body+0x1a8,0);
    put(body+0x1ac,0x50c868);
    put(body+0x1c8,linear);
    put(body+0x1cc,angular);
    derived_float(body+0x04,0.5f);
    derived_float(body+0x08,1.0f);
    derived_float(body+0x0c,2.0f);
    derived_float(body+0x10,3.0f);
    derived_float(body+0x14,1.0f);
    derived_float(body+0x18,0.5f);
    derived_float(body+0x1c,0.25f);
    derived_float(body+0x20,100.0f);
    derived_float(body+0x24,100.0f);
    for (unsigned k=0; k<3; k++) {
        derived_float(body+0x40+4*k,1.25f+(float)k);
        derived_float(body+0x4c+4*k,0.25f+(float)k);
        derived_float(body+0x84+4*k,4.0f+(float)k);
        derived_float(body+0xc0+4*k,0.5f+(float)k);
    }
    for (unsigned k=0; k<9; k++) {
        derived_float(body+0x60+4*k,(k%4)==0 ? 1.0f : 0.0f);
        derived_float(body+0x110+4*k,coupling[k]);
        derived_float(body+0x140+4*k,angular_terms[k]);
        derived_float(body+0x170+4*k,tensor_terms[k]);
    }
    for (unsigned k=0; k<6; k++) {
        derived_float(body+0x28+4*k,1.0f+(float)k);
        derived_float(body+0x90+4*k,0.5f+(float)k);
        derived_float(body+0xa8+4*k,0.25f+(float)k);
    }
    derived_float(body+0x1b0,0.5f);
    derived_float(body+0x1b4,-0.25f);
    derived_float(body+0x1b8,0.75f);
    derived_float(body+0x1bc,-0.4f);
    derived_float(body+0x1c0,0.6f);
    derived_float(body+0x1c4,0.2f);
}

static int derived_cases(void) {
    const uint32_t body=0x2000;
    static const float rotated[] = {0.6f,0.8f,0,-0.8f,0.6f,0,0,0,1};
    uint32_t service;
    for (unsigned variant=0; variant<3; variant++) {
        for (int linear=-1; linear<4; linear++) {
          for (int angular=-1; angular<4; angular++) {
            init_derived(body,(uint32_t)linear,(uint32_t)angular);
            put(body+0x1a0,variant==1);
            if (variant==2)
                for (unsigned i=0; i<9; i++) derived_float(body+0x60+4*i,rotated[i]);
            if (!step_derived_pre_service(&bus,body,0.03125f,&service)) return 0;
            printf("%u %d %d %08X",variant,linear,angular,service);
            for (unsigned off=0x28; off<=0x54; off+=4)
                printf(" %08X",ram[body+off] |
                       ((uint32_t)ram[body+off+1]<<8) |
                       ((uint32_t)ram[body+off+2]<<16) |
                       ((uint32_t)ram[body+off+3]<<24));
            putchar('\n');
          }
        }
    }
    return 1;
}

static int angular_cases(void) {
    const uint32_t body=0x2000;
    for (unsigned solver=0; solver<2; solver++) {
        for (int angular=-1; angular<=3; angular++) {
            float delta[3];
            init_derived(body,0,(uint32_t)angular);
            put(body+0x1ac,0x513d10);
            put(body+0x1a0,solver);
            derived_float(body+0x24,0.5f);
            for (unsigned i=0; i<3; i++)
                derived_float(body+0xcc+4*i,(i+1)*0x1p-15f);
            if (!step_derived_angular(&bus,body,0x1p-12f,delta)) return 0;
            printf("%u %d",solver,angular);
            for (unsigned i=0; i<3; i++) printf(" %08X",bits(delta[i]));
            for (unsigned i=0; i<0x1d0; i+=4) {
                uint32_t word;
                if (!load(ram,body+i,4,&word)) return 0;
                printf(" %08X",word);
            }
            putchar('\n');
        }
    }
    return 1;
}

static void print_service(const char *name, uint32_t body) {
    static const unsigned offsets[] = {
        0x14,0x18,0x1c,0x20,0x24,
        0x28,0x2c,0x30,0x34,0x38,0x3c,
        0x40,0x44,0x48,0x4c,0x50,0x54,
        0x60,0x64,0x68,0x6c,0x70,0x74,0x78,0x7c,0x80,
        0x90,0x94,0x98,0x9c,0xa0,0xa4,0xa8,0xac,0xb0,0xb4,
        0xc0,0xc4,0xc8,0xcc,0xd0,0xd4,0xd8,0xdc,0xe0
    };
    printf("%s",name);
    for (unsigned i=0; i<sizeof offsets/sizeof *offsets; i++)
        printf(" %08X",ram[body+offsets[i]] |
               ((uint32_t)ram[body+offsets[i]+1]<<8) |
               ((uint32_t)ram[body+offsets[i]+2]<<16) |
               ((uint32_t)ram[body+offsets[i]+3]<<24));
    putchar('\n');
}

static int service_cases(void) {
    const uint32_t body=0x2000;
    const float delta[3]={0.03125f,0.015625f,-0.0078125f};
    put(0x50c8b8,0x4bda70);

    init_derived(body,0,0);
    derived_float(body+0x24,0.5f);
    if (!service_angular_cap(&bus,body)) return 0;
    print_service("angular-cap",body);

    init_derived(body,0,0);
    derived_float(body+0x20,0.75f);
    derived_float(body+0x40,0.25f);
    derived_float(body+0x44,1.25f);
    derived_float(body+0x48,2.25f);
    derived_float(body+0x28,1.25f);
    derived_float(body+0x2c,2.25f);
    derived_float(body+0x30,3.25f);
    if (!service_linear_cap(&bus,body)) return 0;
    print_service("linear-cap",body);

    init_derived(body,0,0);
    trace=5;
    ram[0x100]=8;
    if (!service_rotation(&bus,body,delta)) return 0;
    print_service("rotation",body);

    init_derived(body,0,0);
    if (!service_reset(&bus,body)) return 0;
    print_service("reset",body);
    return 1;
}

static int registered_case(uint32_t groups, uint32_t count) {
    trace = 2;
    budget = 3;
    put(0x7014, 1);
    put(0x7018, 0x3f400000);
    put(0x701c, 0x8000);
    put(0x8084, 0x5071c8);
    put(0x80dc, groups);
    put(0x80e0, 0x8100);
    put(0x8114, 0);
    put(0x811e, 0xffff);
    put(0x8034, 0xa000);
    put(0xa000, 1);
    put(0xa014, 0x8200);
    put(0x8200, 0x8300);
    put(0x8300, 0x8400);
    put(0x8438, 0x9000);
    put(0xa2c0, 2);
    put(0xa594, 0x8210); /* null object in non-null holder */
    put(0xa580, 0xffff);
    put(0x79eea4, 36);
    put(0x79eea8, 0x10000);
    uint32_t bucket = 0x10654, entry = bucket + 8 + count * 8;
    put(bucket + 4, count);
    put(entry, 0);
    put(entry + 4, 0);
    if (!update_registered(&bus, 0x7000) || budget != (groups > 2 ? 0u : 3u)) return 0;
    uint32_t n, value, object;
    if (!load(ram, bucket + 4, 4, &n) || !load(ram, entry, 4, &value) ||
        !load(ram, entry + 4, 4, &object)) return 0;
    printf("%08X:%08X:%08X\n", n, value, object);
    return 1;
}

int main(int argc, char **argv) {
    if (argc != 2 && argc != 3 && argc != 4) return 1;
    FILE *file = fopen(argv[1], "rb");
    if (!file || fread(ram + 0x100000, 1, 4497384, file) != 4497384) return 2;
    fclose(file);
    bus = (UpdateBus){ram, load, dispatch, store_word, store_small};
    if (argc == 3 && !strcmp(argv[2],"derived")) return derived_cases() ? 0 : 23;
    if (argc == 3 && !strcmp(argv[2],"angular")) return angular_cases() ? 0 : 24;
    if (argc == 3 && !strcmp(argv[2],"services")) return service_cases() ? 0 : 24;
    if (argc == 4) {
        FILE *in = fopen(argv[2], "rb"), *out = fopen(argv[3], "wb");
        if (!in || !out) return 11;
        size_t bytes;
        while ((bytes = fread(ram, 1, 65536, in))) {
            if (bytes != 65536) return 12;
            if (ram[0x100] == 8) {
                trace=5;
                const MotionHooks hooks={query,impact,center};
                put(0x4f7df0,bits(0.015625f));
                put(0x4f80ac,0x8000);
                budget=3;
                if (!schedule_motion(&bus,0x4000,&budget,&hooks)) return 22;
                put(0x134,budget);
            } else if (ram[0x100] == 7) {
                uint32_t record;
                trace=5;
                put(0x4f7df0,bits(0.015625f));
                if (!init_object(&bus,0x8400) || !init_body(&bus,0xa380) ||
                    !take_record(&bus,0x8000,3,&record) || record!=0xa2c0 ||
                    !attach_child(&bus,0x6000,0x6100,4) ||
                    !attach_child(&bus,0x6000,0x6200,4) ||
                    !attach_child(&bus,0x6000,0x6300,4)) return 18;
                if (ram[0x101]) put(0x8404,0x8600);
                if (!bind_holder(&bus,record+32,0x8400,0xa380)) return 19;
                put(0xa440,bits(0.25f));
                put(0xa428,bits(1.0f));
                put(0xa43c,bits(0.5f));
                for (unsigned j=0;j<ram[0x102];j++) {
                    if (!apply_pad(&bus,0x7000,ram+0x200+20*j,j==3 ? 0 : 20) ||
                        !step_holder(&bus,record+32)) return 20;
                }
                if (attach_child(&bus,0x6000,0x6100,4) ||
                    apply_pad(&bus,0x7000,ram+0x200,3)) return 21;
            } else if (ram[0x100] == 5) {
                trace = 5;
                float seconds;
                memcpy(&seconds, ram+0x104, 4);
                memcpy(ram+0x770d30,ram+0x12c,4);
                if (!step_body(&bus, 0xa380, seconds)) return 16;
                memcpy(ram+0x12c,ram+0x770d30,4);
            } else if (ram[0x100] == 6) {
                float out_xyz[3];
                if (!transform_point(&bus,0x8804,0x8410,out_xyz)) return 17;
                memcpy(ram+0x8900,out_xyz,12);
            } else if (ram[0x100]) {
                trace = 4;
                budget = ram[0x100];
                if (!update_records(&bus, 0x8000, &budget) || budget) return 15;
            } else if (!update_record(&bus, 0x8000, 0xa2c0)) return 12;
            if (fwrite(ram, 1, bytes, out) != bytes) return 13;
        }
        if (ferror(in) || fclose(in) || fclose(out)) return 14;
        return 0;
    }
    budget = 5;
    put(0x747e90, 0x747eb0);
    node(0x747eb0, 0x505458, 0x6100, 1);
    put(0x747ec0, 0x6200);
    node(0x6200, 0x505040, 0x6300, 1);
    node(0x6300, 0, 0x6400, 0);
    node(0x6400, 0x505c40, 0, 1);
    node(0x6100, 0x505040, 0, 1);
    trace = 1;
    if (!update_children(&bus, 0x747e80, &budget) || budget) return 3;
    trace = 0;
    budget = 10;
    node(0x747eb0, 0, 0x747eb0, 0);
    if (update_children(&bus, 0x747e80, &budget) || budget) return 4;
    budget = 2;
    node(0x747eb0, 0x800000, 0, 1);
    if (update_children(&bus, 0x747e80, &budget)) return 5;
    put(0x747e90, 0);
    if (!update_children(&bus, 0x747e80, &budget)) return 6;

    float lo, hi;
    memcpy(&lo, ram + 0x4f7e08, 4);
    memcpy(&hi, ram + 0x4f7e04, 4);
    float inputs[] = {-1, 0, lo, 0.015625f, hi, 1};
    for (unsigned i = 0; i < sizeof inputs / sizeof *inputs; ++i) {
        UpdateClock clock = {inputs[i], 0, UINT32_MAX};
        if (!finish_clock(&clock, lo, hi) || clock.iterations) return 7;
        printf("%08X:%08X\n", bits(clock.seconds), bits(clock.reciprocal));
    }
    if (!registered_case(4, 0) || !registered_case(2, 199) || !registered_case(2, 200)) return 8;
    put(0x7014, 36);
    if (queue_update(&bus, 0x7000)) return 9;
    put(0x80dc, 3);
    put(0xa000, 0);
    put(0xa014, 0);
    budget = 2;
    trace = 3;
    if (update_records(&bus, 0x8000, &budget) || budget) return 10;
    return 0;
}
