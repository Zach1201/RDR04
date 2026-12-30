/* Test-only libc substitute. Fresh ELF BSS provides zero-filled allocations
   for one bounded run; released blocks are never recycled. */
#include <stddef.h>
#include <stdint.h>

static _Alignas(16) unsigned char pool[9*1024*1024];
static size_t used;

void *calloc(size_t count, size_t size) {
    size_t start=(used+15u)&~(size_t)15u;
    if (!size || !count || count>(sizeof(pool)-start)/size) return NULL;
    used=start+count*size;
    return pool+start;
}

void free(void *p) { (void)p; }
