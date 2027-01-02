#include "../posix_disc.h"
#include <jni.h>
#include <string.h>

/* Test-only entry: -1 rejected descriptor/slice, 0 unrecognized test data,
   1 full match, -2 internal check failed. No file contents escape the test. */
JNIEXPORT jint JNICALL Java_org_rdr04_diagnostics_DiscCheck_probe(
        JNIEnv *env, jclass type, jint fd, jlong base, jlong length) {
    (void)env;
    (void)type;
    PosixDisc file;
    if (base < 0 || length < 0 || !posix_disc_init(&file, fd, base, length)) return -1;
    const Disc *disc = &file.disc;
    uint8_t guard[2] = {0x5a, 0xa5};
    if (posix_disc_init(&file, fd, UINT64_MAX, 1) ||
        posix_disc_init(&file, fd, base, UINT64_MAX) ||
        disc->state != &file || disc->size != (uint64_t)length || !disc->read ||
        disc->read(disc->state, UINT64_MAX, guard, 1) ||
        disc->read(disc->state, disc->size - 1, guard, 2) ||
        disc->read(disc->state, 0, NULL, 1) ||
        !disc->read(disc->state, disc->size, guard, 0) ||
        guard[0] != 0x5a || guard[1] != 0xa5) return -2;

    Archive archive;
    if (!archive_open(disc, "check.dat", &archive) || archive.count != 2) return 0;
    uint8_t scratch[256], out[257];
    memset(out, 0xa5, sizeof out);
    if (archive_load(disc, &archive, 2, scratch, sizeof scratch, out, 256) ||
        archive_load(disc, &archive, 1, scratch, sizeof scratch, out, 255)) return -2;
    Asset row;
    if (!archive_entry(disc, &archive, 0, &row) || row.size != 4 || row.stored != 4 ||
        !archive_load(disc, &archive, 0, scratch, sizeof scratch, out, 4) ||
        memcmp(out, "TEST", 4) || out[4] != 0xa5 ||
        !archive_entry(disc, &archive, 1, &row) || row.size != 256 || row.stored >= 256 ||
        !archive_load(disc, &archive, 1, scratch, sizeof scratch, out, 256)) return 0;
    if (out[256] != 0xa5) return -2;
    for (unsigned i = 0; i < 256; ++i) if (out[i] != (i % 7)) return 0;
    return 1;
}
