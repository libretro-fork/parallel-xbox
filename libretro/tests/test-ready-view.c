/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual disk gate and LRFile mapped ownership; no modeled successful loan. */
#include "block/libretro-file.h"
#include "block/libretro-read-view.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { IF_IDE, IF_OTHER };
enum { LR_MEDIUM_NONE, LR_MEDIUM_FILE, LR_MEDIUM_QCOW2,
       LR_MEDIUM_VFS, LR_MEDIUM_MEMORY, LR_MEDIUM_CHD };
typedef struct { int type,bus,unit; } DriveInfo;
typedef struct BlockBackend {
    DriveInfo *dinfo;
    struct { int kind; LRFile *file; uint64_t base; int64_t length;
             bool writable,xbox_disc; } m;
    uint64_t media_id;
    unsigned requests[8],pending,callbacks;
} BlockBackend;
static bool locked=true,watch_alloc;
static unsigned allocations;
void *__real_malloc(size_t);
void *__real_calloc(size_t,size_t);
void *__real_realloc(void *,size_t);
void *__wrap_malloc(size_t n) { if(watch_alloc)allocations++;return __real_malloc(n); }
void *__wrap_calloc(size_t n,size_t z) { if(watch_alloc)allocations++;return __real_calloc(n,z); }
void *__wrap_realloc(void *p,size_t n) { if(watch_alloc)allocations++;return __real_realloc(p,n); }
static bool bql_locked(void) { return locked; }
#include "ready-view-source.inc"
static unsigned checks;
static void refuse(BlockBackend *b,uint64_t media,uint64_t off,size_t size)
{
    const uint8_t *data=(void *)1;void *owner=(void *)1;
    watch_alloc=true;
    assert(!lr_disk_retain_ready_raw_view(b,media,off,size,&data,&owner));
    watch_alloc=false;
    assert(!data&&!owner&&!allocations);checks++;
}
int main(int argc,char **argv)
{
    assert(argc==2);LRFile *f=lr_file_open(argv[1],false,false);assert(f);
    DriveInfo di={IF_IDE,0,1};
    BlockBackend b={.dinfo=&di,.m={.kind=LR_MEDIUM_FILE,.file=f,.base=2048,
        .length=lr_file_size(f)-2048,.xbox_disc=true},.media_id=7,
        .requests={1,2,3,4,5,6,7,8},.pending=8,.callbacks=17};
    BlockBackend original=b;
#ifdef READY_EXPECT_UNMAPPED
    refuse(&b,7,0,1);lr_file_close(f);
    puts("READY RAW: actual read-only native/unmapped LRFile refuses without I/O PASS");
    return 0;
#endif
    const uint8_t *a,*c;void *ao,*co;
    watch_alloc=true;
    assert(lr_disk_retain_ready_raw_view(&b,7,17,8192,&a,&ao));
    assert(lr_disk_retain_ready_raw_view(&b,7,16384,69632,&c,&co));
    watch_alloc=false;
    assert(!allocations&&ao&&co&&ao==co&&c==a+16384-17);
    assert(!memcmp(&b,&original,sizeof(b))); /* no slot, callback or queue touch */
    for(size_t i=0;i<8192;i++)assert(a[i]==(uint8_t)((i+2065)*37+11));
    for(size_t i=0;i<69632;i++)assert(c[i]==(uint8_t)((i+18432)*37+11));
    refuse(NULL,7,0,1);refuse(&b,0,0,1);refuse(&b,6,0,1);
    locked=false;refuse(&b,7,0,1);locked=true;
    b.dinfo=NULL;refuse(&b,7,0,1);b.dinfo=&di;
    di.type=IF_OTHER;refuse(&b,7,0,1);di.type=IF_IDE;
    di.bus=1;refuse(&b,7,0,1);di.bus=0;
    di.unit=0;refuse(&b,7,0,1);di.unit=1;
    for(int k=LR_MEDIUM_NONE;k<=LR_MEDIUM_CHD;k++)if(k!=LR_MEDIUM_FILE){b.m.kind=k;refuse(&b,7,0,1);}b.m.kind=LR_MEDIUM_FILE;
    b.m.file=NULL;refuse(&b,7,0,1);b.m.file=f;
    b.m.writable=true;refuse(&b,7,0,1);b.m.writable=false;
    b.m.xbox_disc=false;refuse(&b,7,0,1);b.m.xbox_disc=true;
    b.m.length=-1;refuse(&b,7,0,1);b.m.length=original.m.length;
    refuse(&b,7,0,0);refuse(&b,7,UINT64_MAX,1);
    refuse(&b,7,b.m.length,1);refuse(&b,7,b.m.length-1,2);
    /* A mounted extent can be shorter than its backing mapping. The file's
     * own bounds must not mask a missing partition-length check. */
    b.m.length=4096;refuse(&b,7,4095,2);b.m.length=original.m.length;
    b.m.base=UINT64_MAX;refuse(&b,7,0,1);
    b.m.base=INT64_MAX;refuse(&b,7,1,1);b.m.base=original.m.base;
    void *owner=(void*)1;const uint8_t *data=(void*)1;
    assert(!lr_disk_retain_ready_raw_view(&b,7,0,1,NULL,&owner)&&!owner);
    assert(!lr_disk_retain_ready_raw_view(&b,7,0,1,&data,NULL)&&!data);
    assert(!lr_disk_retain_ready_raw_view(&b,7,0,1,&data,(void **)&data)&&!data);
    /* A writable or native-unmapped LRFile must refuse even if disk metadata lies. */
    LRFile *w=lr_file_open(argv[1],true,false);assert(w);b.m.file=w;
    refuse(&b,7,0,1);lr_file_close(w);b.m.file=f;
    /* Eject/reset epochs reject new stale loans; existing immutable owners live.
     * There is no request/cancel token in this synchronous API to cancel. */
    b.media_id++;b.m.kind=LR_MEDIUM_NONE;b.m.file=NULL;lr_file_close(f);
    refuse(&b,7,0,1);assert(a[0]==(uint8_t)(2065*37+11));
    b.m=original.m;refuse(&b,8,0,1); /* old LRFile is closed but still pinned */
    lr_disk_release_read_view(ao);assert(c[0]==(uint8_t)(18432*37+11));
    f=lr_file_open(argv[1],false,false);assert(f);
    b.m=original.m;b.m.file=f;refuse(&b,7,0,1);
    assert(lr_disk_retain_ready_raw_view(&b,8,0,1,&data,&owner));
    lr_disk_release_read_view(co); /* old closed source's last consumer */
    lr_file_close(f);assert(data[0]==(uint8_t)(2048*37+11));
    lr_disk_release_read_view(owner);
    printf("READY RAW: real mapped LRFile bytes, close/eject/reopen lifetimes, %u refusal gates, zero allocation/queue mutation PASS\n",checks);
    return 0;
}
