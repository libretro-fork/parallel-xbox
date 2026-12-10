/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <retro_atomic.h>
#include <rthreads/rthreads.h>
#include <rthreads/retro_eventcount.h>
#include "block/libretro-chd.h"
#include "block/libretro-read-view.h"

typedef struct Source {
    uint8_t *bytes; size_t length; uintptr_t owner;
    bool live, gate, mapped; unsigned closes, worker_reads; retro_atomic_int_t notifications;
    retro_atomic_int_t entered, permit, fail;
    retro_eventcount_t wake;
} Source;
static void await(retro_atomic_int_t *condition, retro_eventcount_t *wake)
{
    while (!retro_atomic_load_acquire_int(condition)) {
        int key=retro_eventcount_prepare_wait(wake);
        if (retro_atomic_load_acquire_int(condition)) retro_eventcount_cancel_wait(wake);
        else retro_eventcount_commit_wait(wake,key);
    }
}
static void enter(Source*s)
{
    if(!s->live)return;
    assert(sthread_get_current_thread_id()!=s->owner);
    s->worker_reads++;
    if(s->gate) {
        retro_atomic_store_release_int(&s->entered,1);
        retro_eventcount_notify(&s->wake);
        await(&s->permit,&s->wake);
    }
}
static int read_source(void*arg,uint64_t off,void*dst,size_t n)
{
    Source*s=arg;enter(s);
    if(retro_atomic_load_acquire_int(&s->fail))return -EIO;
    assert(off<=s->length && n<=s->length-off);
    memcpy(dst,s->bytes+off,n);return 0;
}
static const uint8_t *view_source(void*arg,uint64_t off,size_t n)
{
    Source*s=arg;
    if(!s->mapped)return NULL;
    enter(s);assert(off<=s->length && n<=s->length-off);
    return s->bytes+off;
}
static void notify_source(void*arg){Source*s=arg;retro_atomic_fetch_add_int(&s->notifications,1);}
static void close_source(void*arg)
{
    Source*s=arg;assert(sthread_get_current_thread_id()==s->owner);
    s->closes++;free(s->bytes);s->bytes=NULL;
}
static uint8_t *load(const char*dir,const char*name,size_t*n)
{
    char path[4096];snprintf(path,sizeof(path),"%s/%s",dir,name);
    FILE*f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));
    long z=ftell(f);assert(z>=0);rewind(f);*n=(size_t)z;
    uint8_t*p=malloc(*n+1);assert(p);assert(fread(p,1,*n,f)==*n);fclose(f);return p;
}
static int wait_result(LRCHDRequest*r,const void**bytes,size_t*n)
{
    int e;
    /* Test-driver scheduling only; production poll has no wait. */
    while(!(e=lr_chd_poll(r,bytes,n))) {
#ifdef _WIN32
        Sleep(1);
#else
        struct timespec ts={0,1000000};nanosleep(&ts,NULL);
#endif
    }
    if(e==1)assert(!((uintptr_t)*bytes & 63));
    return e;
}
static void run(const char*dir,const char*name,bool mapped)
{
    size_t raw_len;uint8_t*raw=load(dir,"raw.bin",&raw_len);
    Source s={.owner=sthread_get_current_thread_id(),.mapped=mapped,.gate=true};
    s.bytes=load(dir,name,&s.length);
    retro_atomic_int_init(&s.entered,0);retro_atomic_int_init(&s.permit,0);
    retro_atomic_int_init(&s.fail,0);assert(retro_eventcount_init_lock_free(&s.wake));
    retro_atomic_int_init(&s.notifications,0);
    LRCHDSource src={&s,s.length,read_source,view_source,close_source,notify_source,&s};int error;
    LRCHD*c=lr_chd_open(&src,&error);assert(c && !error && lr_chd_size(c)==raw_len);
    uint8_t metadata[713];
    assert(!lr_chd_read_metadata(c,129,metadata,sizeof(metadata)));
    assert(!memcmp(metadata,raw+129,sizeof(metadata)));
    LRCHDRequest*r[LR_CHD_SLOTS],*extra; s.live=true;
    for(unsigned i=0;i<LR_CHD_SLOTS;i++)assert(!lr_chd_submit(c,4096+i*257,4000,&r[i]));
    await(&s.entered,&s.wake);
    const void*bytes;size_t n;
    for(unsigned j=0;j<50000;j++)for(unsigned i=0;i<LR_CHD_SLOTS;i++)
        assert(!lr_chd_poll(r[i],&bytes,&n) && !bytes && !n);
    assert(lr_chd_submit(c,0,1,&extra)==-EAGAIN && !extra);
    lr_chd_release(r[0]); /* Abandon a running decode; never reuse early. */
    assert(lr_chd_submit(c,0,1,&extra)==-EAGAIN);
    retro_atomic_store_release_int(&s.permit,1);retro_eventcount_notify(&s.wake);
    for(unsigned i=1;i<LR_CHD_SLOTS;i++){
        int got=wait_result(r[i],&bytes,&n);
        if(got!=1 || n!=4000) fprintf(stderr,"%s mapped=%d slot=%u ret=%d len=%zu\n",name,mapped,i,got,n);
        assert(got==1 && n==4000);
        assert(!memcmp(bytes,raw+4096+i*257,n));
    }
    /* The first slot may be reclaimed, all other completed views stay live. */
    assert(!lr_chd_submit(c,raw_len-2048,2048,&extra));
    assert(wait_result(extra,&bytes,&n)==1 && n==2048);
    assert(!memcmp(bytes,raw+raw_len-2048,n));lr_chd_release(extra);
    for(unsigned i=2;i<LR_CHD_SLOTS;i++)lr_chd_release(r[i]);
    for(unsigned i=0;i<500;i++){
        size_t off=(i*977u)%(raw_len-6501);
        assert(!lr_chd_submit(c,off,6501,&extra));
        assert(wait_result(extra,&bytes,&n)==1 && n==6501);
        assert(!memcmp(bytes,raw+off,n));lr_chd_release(extra);
    }
    assert(lr_chd_submit(c,UINT64_MAX,1,&extra)==-EINVAL);
    assert(lr_chd_submit(c,raw_len,1,&extra)==-EINVAL);
    assert(lr_chd_submit(c,0,LR_CHD_MAX_READ+1,&extra)==-EINVAL);
    /* Force a fresh hunk for the provider-error lane. */
    if(!mapped){
        retro_atomic_store_release_int(&s.fail,1);
        assert(!lr_chd_submit(c,4096,8192,&extra));
        assert(wait_result(extra,&bytes,&n)==-EIO && !bytes && !n);
        lr_chd_release(extra);retro_atomic_store_release_int(&s.fail,0);
    }
    assert(!lr_chd_submit(c,4096,8192,&extra));
    assert(wait_result(extra,&bytes,&n)==1 && !memcmp(bytes,raw+4096,n));
    const void*held=bytes;
    const void*old;size_t old_n;
    assert(lr_chd_poll(r[1],&old,&old_n)==1 && old_n==4000);
    assert(!memcmp(old,raw+4096+257,old_n));
    /* A queued request and a completed view both survive medium teardown. */
    assert(!lr_chd_submit(c,8192,8192,&r[0]));
    lr_chd_close(c);assert(s.closes==1 && !s.bytes);
    assert(retro_atomic_load_acquire_int(&s.notifications)>0);
    assert(!memcmp(held,raw+4096,8192));
    assert(lr_chd_poll(extra,&bytes,&n)==1 && bytes==held);
    assert(!memcmp(old,raw+4096+257,old_n));lr_chd_release(r[1]);
    ((LRReadViewOwner*)extra)->release(extra);
    int e=lr_chd_poll(r[0],&bytes,&n);assert(e==1 || e==-ECANCELED);
    if(e==1)assert(!memcmp(bytes,raw+8192,n));
    lr_chd_release(r[0]);
    assert(s.worker_reads>0);retro_eventcount_free(&s.wake);free(raw);
}
static void invalid(const char*dir)
{
    for(unsigned mode=0;mode<4;mode++){
        Source s={.owner=sthread_get_current_thread_id()};
        s.bytes=load(dir,"v5.chd",&s.length);
        if(mode==0)s.bytes[0]='Z';
        if(mode==1){s.bytes[60]=0;s.bytes[61]=0;s.bytes[62]=2;s.bytes[63]=0;}
        if(mode==2)s.bytes[104]=1; /* external parent SHA-1 */
        LRCHDSource src={&s,mode==3?8:s.length,read_source,NULL,close_source,NULL,NULL};
        int e=0;assert(!lr_chd_open(&src,&e) && e<0 && !s.closes);
        free(s.bytes);
    }
}
static void reject_cd_layouts(const char*dir)
{
    const char*names[]={"v5-cd.chd","v5-mixed.chd"};
    for(unsigned i=0;i<2;i++) {
        Source s={.owner=sthread_get_current_thread_id()};s.bytes=load(dir,names[i],&s.length);
        LRCHDSource src={&s,s.length,read_source,NULL,close_source,NULL,NULL};int e=0;
        assert(!lr_chd_open(&src,&e)&&e==-ENOTSUP&&!s.closes);free(s.bytes);
    }
}
static void stop_race(const char*dir)
{
    for(unsigned pass=0;pass<128;pass++){
        Source s={.owner=sthread_get_current_thread_id()};
        s.bytes=load(dir,"v5.chd",&s.length);
        LRCHDSource src={&s,s.length,read_source,NULL,close_source,NULL,NULL};int error;
        LRCHD*c=lr_chd_open(&src,&error);assert(c && !error);s.live=true;
        LRCHDRequest*r[LR_CHD_SLOTS];
        for(unsigned i=0;i<LR_CHD_SLOTS;i++)assert(!lr_chd_submit(c,4096,8192,&r[i]));
        lr_chd_close(c);assert(s.closes==1);
        for(unsigned i=0;i<LR_CHD_SLOTS;i++){
            const void*p;size_t n;int e=lr_chd_poll(r[i],&p,&n);
            assert(e==1 || e==-ECANCELED);lr_chd_release(r[i]);
        }
    }
}
static void identity_controls(const char*dir)
{
 for(unsigned mode=0;mode<3;mode++) {
  Source s={.owner=sthread_get_current_thread_id()};s.bytes=load(dir,"v5.chd",&s.length);
  if(mode)for(unsigned i=0;i<20;i++){s.bytes[64+i]=(uint8_t)(i+1);s.bytes[84+i]=(uint8_t)(i+31);}
  if(mode==2)memset(s.bytes+84,0,20);
  LRCHDSource src={&s,s.length,read_source,NULL,close_source,NULL,NULL};int error;
  LRCHD*c=lr_chd_open(&src,&error);assert(c&&!error);s.live=true;uint8_t raw[20],all[20];
  assert(lr_chd_identity(c,raw,all)==(mode==1));
  if(mode==1){for(unsigned i=0;i<20;i++){assert(raw[i]==i+1);assert(all[i]==i+31);}
   memset(s.bytes+64,0,40);assert(lr_chd_identity(c,raw,all));assert(raw[0]==1&&all[0]==31);}
  lr_chd_close(c);assert(s.closes==1);
 }
 assert(!lr_chd_identity(NULL,NULL,NULL));
}
int original_worker_tests(int argc,char**argv)
{
    assert(argc==2);
    const char*names[]={"v5.chd","v5-zstd.chd","v5-lzma.chd","v5-dvd.chd","v5-zstd-dvd.chd"};
    for(unsigned i=0;i<5;i++)for(unsigned mapped=0;mapped<2;mapped++)run(argv[1],names[i],mapped);
    reject_cd_layouts(argv[1]);identity_controls(argv[1]);invalid(argv[1]);stop_race(argv[1]);
    puts("CHD worker: held provider/polls, full slots, abandonment, byte oracles, read errors, retained views and close passed");
    return 0;
}

#include <retro_spsc.h>
static size_t batch_queue_write(retro_spsc_t*,const void*,size_t);
static void batch_wake(retro_eventcount_t*);
#define retro_spsc_write batch_queue_write
#define retro_eventcount_notify batch_wake
#ifndef CHD_BATCH_SOURCE
#define CHD_BATCH_SOURCE "block/libretro-chd.c"
#endif
#include CHD_BATCH_SOURCE
#undef retro_spsc_write
#undef retro_eventcount_notify
static bool batch_watch;
static unsigned batch_allocations,batch_writes,batch_wakes;
static uintptr_t batch_owner;
static size_t batch_queue_write(retro_spsc_t*q,const void*p,size_t n)
{if(sthread_get_current_thread_id()==batch_owner&&batch_watch)batch_writes++;return retro_spsc_write(q,p,n);}
static void batch_wake(retro_eventcount_t*e)
{if(sthread_get_current_thread_id()==batch_owner&&batch_watch)batch_wakes++;retro_eventcount_notify(e);}
void *__real_malloc(size_t);void *__real_calloc(size_t,size_t);void *__real_realloc(void*,size_t);
void *__wrap_malloc(size_t n){if(sthread_get_current_thread_id()==batch_owner&&batch_watch)batch_allocations++;return __real_malloc(n);}
void *__wrap_calloc(size_t a,size_t b){if(sthread_get_current_thread_id()==batch_owner&&batch_watch)batch_allocations++;return __real_calloc(a,b);}
void *__wrap_realloc(void*p,size_t n){if(sthread_get_current_thread_id()==batch_owner&&batch_watch)batch_allocations++;return __real_realloc(p,n);}
static int batch_submit_checked(LRCHD*c,uint64_t o,size_t n,LRCHDBatch*b)
{batch_allocations=batch_writes=batch_wakes=0;batch_watch=true;int r=lr_chd_submit_batch(c,o,n,b);batch_watch=false;assert(!batch_allocations);assert(batch_writes==(unsigned)(r==0)&&batch_wakes==(unsigned)(r==0));return r;}
#define lr_chd_submit_batch batch_submit_checked
static bool batch_zero(const void *p,size_t n)
{const uint8_t*b=p;while(n--)if(*b++)return false;return true;}
static int batch_wait(const LRCHDBatch*b,LRCHDSpan*p)
{int result;while(!(result=lr_chd_poll_batch(b,p))){
#ifdef _WIN32
Sleep(1);
#else
struct timespec t={0,1000000};nanosleep(&t,NULL);
#endif
}return result;}
static void batch_bytes(const LRCHDBatch*b,const LRCHDSpan*p)
{
 size_t total=0;
 for(unsigned i=0;i<b->count;i++){
  assert(p[i].offset==b->offset+total);
  assert(p[i].length==(b->length-total>LR_CHD_MAX_READ?LR_CHD_MAX_READ:b->length-total));
  for(size_t j=0;j<p[i].length;j++){uint64_t at=p[i].offset+j;assert(((const uint8_t*)p[i].data)[j]==(uint8_t)((at*13)^(at>>9)));}
  total+=p[i].length;
 }assert(total==b->length);
}
static LRCHDRequest *batch_first;
static bool batch_gate_second;
static int batch_read(void*opaque,uint64_t offset,void*out,size_t bytes)
{
 Source*s=opaque;
 if(s->live&&batch_gate_second&&retro_atomic_load_acquire_int(&batch_first->ready))s->gate=true;
 return read_source(opaque,offset,out,bytes);
}
static LRCHD*batch_open(Source*s,const char*dir,bool gate)
{
 memset(s,0,sizeof(*s));s->owner=sthread_get_current_thread_id();s->gate=gate;
 s->bytes=load(dir,"batch.chd",&s->length);
 retro_atomic_int_init(&s->entered,0);retro_atomic_int_init(&s->permit,0);
 retro_atomic_int_init(&s->fail,0);retro_atomic_int_init(&s->notifications,0);
 assert(retro_eventcount_init_lock_free(&s->wake));int error;
 LRCHDSource src={s,s->length,batch_read,NULL,close_source,notify_source,s};
 LRCHD*c=lr_chd_open(&src,&error);assert(c&&!error&&lr_chd_size(c)==0x400000);
 s->live=true;batch_first=c->slot[0];return c;
}
static void batch_allow(Source*s)
{retro_atomic_store_release_int(&s->permit,1);retro_eventcount_notify(&s->wake);}
static void batch_admission(void)
{
 LRCHD c={0};c.length=0x400000;
 assert(retro_spsc_init(&c.queue,LR_CHD_SLOTS*sizeof(void*)));
 assert(retro_eventcount_init_lock_free(&c.wake));retro_atomic_int_init(&c.stop,0);
 for(unsigned i=0;i<8;i++){
  c.slot[i]=calloc(1,sizeof(LRCHDRequest));assert(c.slot[i]);
  c.slot[i]->attached=true;retro_atomic_int_init(&c.slot[i]->ready,0);
  retro_atomic_int_init(&c.slot[i]->cancel,0);
 }
 for(unsigned mode=0;mode<3;mode++){
  for(unsigned i=0;i<8;i++){
   c.slot[i]->used=true;c.slot[i]->abandoned=false;
   retro_atomic_store_relaxed_int(&c.slot[i]->ready,0);
  }
  c.slot[0]->used=false;
  if(mode==1){
   c.slot[0]->used=c.slot[0]->abandoned=true;
   retro_atomic_store_release_int(&c.slot[0]->ready,1);
  }
  LRCHDRequest*dummy[8]={0};
  if(mode==2){
   c.slot[1]->used=false;
   assert(retro_spsc_write(&c.queue,dummy,sizeof(dummy))==sizeof(dummy));
  }
  uint8_t before[8][offsetof(LRCHDRequest,storage)];
  uint8_t queue[sizeof(c.queue)],wake[sizeof(c.wake)];
  for(unsigned i=0;i<8;i++)memcpy(before[i],c.slot[i],sizeof(before[i]));
  memcpy(queue,&c.queue,sizeof(queue));memcpy(wake,&c.wake,sizeof(wake));
  LRCHDBatch batch={0};
  assert(lr_chd_submit_batch(&c,0,0x180000,&batch)==-EAGAIN);
  assert(batch_zero(&batch,sizeof(batch)));
  assert(!memcmp(queue,&c.queue,sizeof(queue)));
  assert(!memcmp(wake,&c.wake,sizeof(wake)));
  for(unsigned i=0;i<8;i++)assert(!memcmp(before[i],c.slot[i],sizeof(before[i])));
  if(mode==2)assert(retro_spsc_read(&c.queue,dummy,sizeof(dummy))==sizeof(dummy));
 }
 for(unsigned i=0;i<8;i++){c.slot[i]->used=false;c.slot[i]->abandoned=false;}
 c.slot[0]->used=c.slot[0]->abandoned=true;
 retro_atomic_store_release_int(&c.slot[0]->ready,1);
 LRCHDBatch batch={0};assert(!lr_chd_submit_batch(&c,123,0x180000,&batch));
 assert(batch.count==2&&retro_spsc_read_avail(&c.queue)==2*sizeof(void*));
 LRCHDRequest*queued[2];
 assert(retro_spsc_read(&c.queue,queued,sizeof(queued))==sizeof(queued));
 assert(queued[0]==batch.request[0]&&queued[1]==batch.request[1]);
 assert(queued[0]!=queued[1]&&queued[0]->length==0x100000);
 assert(queued[1]->length==0x80000&&queued[1]->offset==123+0x100000);
 LRCHDBatch saved;memcpy(&saved,&batch,sizeof(batch));
 assert(lr_chd_submit_batch(&c,0,1,&batch)==-EBUSY);
 assert(!memcmp(&saved,&batch,sizeof(batch)));
 for(unsigned i=0;i<2;i++)retro_atomic_store_release_int(&batch.request[i]->ready,1);
 lr_chd_release_batch(&batch);assert(batch_zero(&batch,sizeof(batch)));
 lr_chd_release_batch(&batch);
 for(unsigned i=0;i<8;i++){assert(!c.slot[i]->used);free(c.slot[i]);}
 retro_spsc_free(&c.queue);retro_eventcount_free(&c.wake);
}
int main(int argc,char**argv)
{
 assert(argc==2);batch_owner=sthread_get_current_thread_id();batch_admission();Source source;
 LRCHD*c=batch_open(&source,argv[1],true);LRCHDBatch batch={0};
 assert(!lr_chd_submit_batch(c,0,0x180000,&batch));
 await(&source.entered,&source.wake);LRCHDSpan spans[2];
 for(unsigned i=0;i<10000;i++){
  memset(spans,0xa5,sizeof(spans));
  assert(!lr_chd_poll_batch(&batch,spans)&&batch_zero(spans,sizeof(spans)));
 }
 batch_allow(&source);assert(batch_wait(&batch,spans)==1);batch_bytes(&batch,spans);
 lr_chd_close(c);assert(source.closes==1&&!source.bytes);
 assert(lr_chd_poll_batch(&batch,spans)==1);batch_bytes(&batch,spans);
 lr_chd_release_batch(&batch);lr_chd_release_batch(&batch);
 retro_eventcount_free(&source.wake);
 /* The first result may not escape while the second request is pending. */
 batch_gate_second=true;c=batch_open(&source,argv[1],false);
 assert(!lr_chd_submit_batch(c,0,0x180000,&batch));
 await(&source.entered,&source.wake);const void*first;size_t bytes;
 assert(lr_chd_poll(batch.request[0],&first,&bytes)==1&&bytes==0x100000);
 memset(spans,0xa5,sizeof(spans));
 assert(!lr_chd_poll_batch(&batch,spans)&&batch_zero(spans,sizeof(spans)));
 retro_atomic_store_release_int(&source.fail,1);batch_allow(&source);
 assert(batch_wait(&batch,spans)==-EIO&&batch_zero(spans,sizeof(spans)));
 lr_chd_release_batch(&batch);lr_chd_close(c);
 retro_eventcount_free(&source.wake);batch_gate_second=false;
 /* Cancellation does not reuse either slot while the worker still owns it. */
 c=batch_open(&source,argv[1],true);
 assert(!lr_chd_submit_batch(c,0,0x180000,&batch));
 await(&source.entered,&source.wake);
 LRCHDRequest*old[2]={batch.request[0],batch.request[1]};
 lr_chd_release_batch(&batch);
 assert(old[0]->used&&old[1]->used&&old[0]->abandoned&&old[1]->abandoned);
 LRCHDRequest*held[6];
 for(unsigned i=0;i<5;i++)assert(!lr_chd_submit(c,0,2048,&held[i]));
 assert(lr_chd_submit_batch(c,0,0x180000,&batch)==-EAGAIN);
 assert(batch_zero(&batch,sizeof(batch)));batch_allow(&source);
 for(unsigned i=0;i<5;i++){
  assert(wait_result(held[i],&first,&bytes)==1);lr_chd_release(held[i]);
 }
 lr_chd_close(c);retro_eventcount_free(&source.wake);
 c=batch_open(&source,argv[1],false);
 const size_t lengths[]={1,2048,0x100000,0x100001,0x1fffff,0x200000};
 for(unsigned i=0;i<6;i++){
  assert(!lr_chd_submit_batch(c,123,lengths[i],&batch));
  assert(batch_wait(&batch,spans)==1);batch_bytes(&batch,spans);
  lr_chd_release_batch(&batch);
 }
 const size_t invalid[]={0,0x200001};
 for(unsigned i=0;i<2;i++){
  assert(lr_chd_submit_batch(c,0,invalid[i],&batch)==-EINVAL);
  assert(batch_zero(&batch,sizeof(batch)));
 }
 assert(lr_chd_submit_batch(c,UINT64_MAX,1,&batch)==-EINVAL);
 assert(lr_chd_submit_batch(c,0x3fffff,2,&batch)==-EINVAL);
 assert(lr_chd_submit_batch(NULL,0,1,&batch)==-EINVAL);
 assert(lr_chd_submit_batch(c,0,1,NULL)==-EINVAL);
 lr_chd_close(c);retro_eventcount_free(&source.wake);
 puts("CHD actual batch: atomic admission, all-or-zero results, byte oracles, errors/cancel/close and unchanged live descriptors PASS");return 0;
}
