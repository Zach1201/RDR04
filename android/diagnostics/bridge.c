#include <jni.h>
#include <android/log.h>
#include "../posix_disc.h"
#include "../../native/loader.h"
#include "../../native/ee_cpu.h"
#include "../../native/runtime.h"

#include <stdlib.h>

#define STARTUP_TAG "RDR04Startup"

int rdr_check_smoke(void);
int rdr_check_contract(void);
int rdr_check_scene(void);

/* The Java entry point holds the class lock across the fixtures. A failed
   command-line fixture can return before teardown, so stop until process exit. */
JNIEXPORT jint JNICALL
Java_org_rdr04_diagnostics_Checks_runNative(JNIEnv *env, jclass type) {
    (void)env;
    (void)type;
    static jint failure;
    if (failure) return failure;
    if (rdr_check_smoke() != 0) failure = 1;
    else if (rdr_check_contract() != 0) failure = 2;
    else if (rdr_check_scene() != 0) failure = 3;
    return failure;
}

/* This bridge runs the bounded EE slice through verified startup services and
   stops at the first unsupported service without inventing a result. */
JNIEXPORT jint JNICALL
Java_org_rdr04_diagnostics_BootCheck_prepareNative(JNIEnv *env, jclass type,
                                                    jint fd, jlong length) {
    (void)env;
    (void)type;
    if (fd < 0 || length <= 0) {
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "Android game-startup entry rejected invalid fd/length");
        return -1;
    }

    __android_log_print(ANDROID_LOG_INFO, STARTUP_TAG,
                        "Android game-startup entry: read-only local image selected");
    PosixDisc source;
    if (!posix_disc_init(&source, fd, 0, (uint64_t)length)) {
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "loader initialization stopped: fd is not a bounded read-only regular file");
        return -2;
    }

    LoaderScratch *scratch = malloc(sizeof(*scratch));
    uint8_t *guest = calloc(1, EE_RAM_BYTES);
    uint8_t *scratchpad = calloc(1, EE_SCRATCHPAD_BYTES);
    if (!scratch || !guest || !scratchpad) {
        free(scratch);
        free(guest);
        free(scratchpad);
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "loader initialization stopped: bounded guest allocation failed");
        return -3;
    }

    BootImage image = {0};
    BootRequest request = {0};
    jint result = -4;
    if (!load_boot_image(&source.disc, scratch, &image)) {
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "loader initialization failed: ISO, ELF revision, or bounded decode rejected");
        goto done;
    }
    __android_log_print(ANDROID_LOG_INFO, STARTUP_TAG,
                        "loader initialization complete: guest image=0x%08x bytes=%u entry=0x%08x steps=%u",
                        image.address, image.size, image.entry, image.steps);

    if (!prepare_boot_memory(&image, guest, EE_RAM_BYTES, &request)) {
        result = -5;
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "stage-2 startup preparation rejected the image or memory bounds");
        goto done;
    }
    if (!boot_setupthread_request_valid(&request)) {
        result = -6;
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "unexpected first-service request; refusing guest execution");
        goto done;
    }

    EEMemoryRegion regions[2];
    EEMemory memory;
    EEPlatform platform;
    EECpu cpu;
    if (!ee_memory_map_ee(&memory, regions, guest, EE_RAM_BYTES,
                          scratchpad, EE_SCRATCHPAD_BYTES) ||
        !ee_platform_init(&platform, &memory) ||
        !ee_cpu_init(&cpu, &memory, image.entry, ee_platform_syscall, &platform)) {
        result = -7;
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "EE startup stopped: bounded CPU or memory initialization failed");
        goto done;
    }

    EECpuResult cpu_result = ee_cpu_run(&cpu, cpu.instruction_limit);
    __android_log_print(ANDROID_LOG_INFO, STARTUP_TAG,
                        "EE stage-2 execution: result=%d steps=%u pc=0x%08x syscall=%u",
                        cpu_result, cpu.steps, cpu.pc, cpu.syscall_number);
    if (cpu_result != EE_CPU_SYSCALL_UNHANDLED) {
        result = -8;
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "EE startup stopped before the bounded unsupported-service boundary");
        goto done;
    }
    if (!platform.thread_ready || !platform.heap_ready) {
        result = -9;
        __android_log_print(ANDROID_LOG_ERROR, STARTUP_TAG,
                            "EE startup stopped: SetupThread/SetupHeap sequence was incomplete");
        goto done;
    }
    __android_log_print(ANDROID_LOG_WARN, STARTUP_TAG,
                        "STOP at unsupported syscall %u pc=0x%08x after %u instructions; "
                        "no platform result or game loop fabricated",
                        cpu.syscall_number, cpu.pc, cpu.steps);
    result = 2;

done:
    free(guest);
    free(scratchpad);
    free(scratch);
    return result;
}
