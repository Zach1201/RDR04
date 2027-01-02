/* Private host-only differential. Never write the image or send it to a device. */
#include "loader.h"
#include "runtime.h"
#include <stdio.h>
#include <string.h>

static LoaderScratch scratch;
static uint8_t ram[GUEST_BYTES];
typedef struct { FILE *file; unsigned fault; } Source;

static int read_disc(void *state,uint64_t offset,uint8_t *dest,uint32_t n) {
    Source *source=state;
    if (offset>INT64_MAX || _fseeki64(source->file,(int64_t)offset,SEEK_SET) ||
        fread(dest,1,n,source->file)!=n) return 0;
    if (source->fault==1 && n==84) dest[24]^=4; /* entry */
    if (source->fault==2 && n==LOADER_SEGMENT) return 0;
    if (source->fault==3 && n==LOADER_SEGMENT) memset(dest+8,255,4);
    if (source->fault==4 && n==LOADER_SEGMENT) memset(dest+8,0,4); /* invalid arguments */
    return 1;
}

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr,"Boot check failed: %d\n",__LINE__); \
                                    return 1; } } while (0)
int main(int argc,char **argv) {
    REQUIRE(argc==3);
    Source source={fopen(argv[1],"rb"),0};
    REQUIRE(source.file && !_fseeki64(source.file,0,SEEK_END));
    int64_t size=_ftelli64(source.file);
    REQUIRE(size>0);
    Disc disc={&source,(uint64_t)size,read_disc};
    BootImage image;
    for (source.fault=1;source.fault<=4;source.fault++) {
        memset(&image,0xa5,sizeof image);
        REQUIRE(!load_boot_image(&disc,&scratch,&image));
        for (unsigned i=0;i<sizeof image;i++) REQUIRE(((uint8_t *)&image)[i]==0xa5);
    }
    source.fault=0;
    REQUIRE(load_boot_image(&disc,&scratch,&image) && !fclose(source.file));
    REQUIRE(image.image==scratch.image && image.size==IMAGE_BYTES &&
            image.address==GUEST_IMAGE && image.entry==GUEST_IMAGE+8);
    FILE *ref=fopen(argv[2],"rb");
    REQUIRE(ref && fread(ram+GUEST_IMAGE,1,IMAGE_BYTES,ref)==IMAGE_BYTES &&
            fgetc(ref)==EOF && !ferror(ref) && !fclose(ref));
    REQUIRE(!memcmp(ram+GUEST_IMAGE,image.image,IMAGE_BYTES));
    memset(ram,0xa5,sizeof ram);
    BootRequest request;
    memset(&request,0xa5,sizeof request);
    REQUIRE(!prepare_boot_memory(&image,ram,0x7a26df,&request));
    scratch.image[0x150]^=1;
    REQUIRE(!prepare_boot_memory(&image,ram,sizeof ram,&request));
    scratch.image[0x150]^=1;
    REQUIRE(!prepare_boot_memory(&image,ram,sizeof ram,(BootRequest *)(void *)ram));
    for (unsigned i=0;i<sizeof ram;i++) REQUIRE(ram[i]==0xa5);
    for (unsigned i=0;i<sizeof request;i++) REQUIRE(((uint8_t *)&request)[i]==0xa5);
    REQUIRE(prepare_boot_memory(&image,ram,sizeof ram,&request));
    REQUIRE(request.number==60 && request.pc==0x100184 && request.gp==0x551ff0 &&
            request.args[0]==request.gp && request.args[1]==0x1f60000 &&
            request.args[2]==0x20000 && request.args[3]==0x54a000 && request.args[4]==0x1001f8);
    REQUIRE(boot_setupthread_request_valid(&request) && !boot_setupthread_request_valid(NULL));
    BootRequest invalid=request;
    invalid.pc++;
    REQUIRE(!boot_setupthread_request_valid(&invalid));
    invalid=request; invalid.number++;
    REQUIRE(!boot_setupthread_request_valid(&invalid));
    invalid=request; invalid.gp++;
    REQUIRE(!boot_setupthread_request_valid(&invalid));
    for (unsigned i=0;i<5;i++) {
        invalid=request; invalid.args[i]++;
        REQUIRE(!boot_setupthread_request_valid(&invalid));
    }
    /* Independently follow the guest's store, compare, increment, branch. */
    uint32_t dst=0x54a000;
    int again;
    do {
        for (unsigned j=0;j<16;j++) REQUIRE(ram[dst+j]==0);
        again=dst<0x7a26cc;
        dst+=16;
    } while (again);
    REQUIRE(dst==0x7a26e0 && ram[dst]==0xa5 && ram[0x549fff]==0xa5);
    REQUIRE(!memcmp(ram+GUEST_IMAGE,image.image,0x4f6d00-GUEST_IMAGE));
    REQUIRE(!memcmp(ram+0x4f6d00,"\0\0\0\0",4));
    REQUIRE(!memcmp(ram+0x4f6d04,image.image+(0x4f6d04-GUEST_IMAGE),
                    GUEST_IMAGE+IMAGE_BYTES-0x4f6d04));
    puts("PASS stage-2 initial stores, clear bounds and SetupThread arguments; stopped at 00100184");
    /* A separate diagnostic schedule exercises dispatch using the recovered
       image. It supplies no return value for the blocked guest syscall. */
    Runtime rt;
    const uint8_t pad[]={0,0x41,0xfe,0xbf};
    const float impulse[]={0,0,0};
    REQUIRE(runtime_init(&rt,ram,sizeof ram,4));
    REQUIRE(runtime_tick(&rt,1.0f/60,pad,sizeof pad,impulse) &&
            rt.queries==2 && rt.clock.iterations==1);
    printf("PASS private ISO -> native loader (%u steps) -> %u matching bytes -> "
           "synthetic frame; four atomic rejections\n",image.steps,image.size);
    return 0;
}
