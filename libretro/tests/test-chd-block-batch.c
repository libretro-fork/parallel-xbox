/* SPDX-License-Identifier: GPL-2.0-or-later */
#define main batch_tests_main
#include "test-chd-batch.c"
#undef main
#define BLOCK_LIBRETRO_DISK_H
#define IF_IDE 1
#define LR_MEDIUM_CHD 4
#define LR_MEDIUM_FILE 1
typedef struct DriveInfo {int type,bus,unit;bool media_cd;}DriveInfo;
typedef struct BlockBackend {
 DriveInfo*dinfo;
 struct {int kind;LRCHD*chd;bool writable,xbox_disc;int64_t length;uint64_t base;}m;
 uint64_t media_id;unsigned requests[8],pending,callbacks;
}BlockBackend;
#include "block/libretro-disk-view.h"
static bool block_locked=true;
static BlockBackend*registered_backend;
static DriveInfo*registered_disc;
static bool bql_locked(void){return block_locked;}
static DriveInfo*drive_get(int type,int bus,int unit)
{assert(type==IF_IDE&&bus==0&&unit==1);return registered_disc;}
static BlockBackend*blk_by_legacy_dinfo(DriveInfo*d)
{assert(d==registered_disc);return registered_backend;}
#include "block-batch-wrapper.inc"
static LRCHD*block_open(Source*s,const char*dir)
{
 memset(s,0,sizeof(*s));s->owner=sthread_get_current_thread_id();
 s->bytes=load(dir,"batch-v5.chd",&s->length);
 retro_atomic_int_init(&s->entered,0);retro_atomic_int_init(&s->permit,0);
 retro_atomic_int_init(&s->fail,0);retro_atomic_int_init(&s->notifications,0);
 assert(retro_eventcount_init_lock_free(&s->wake));int error;
 LRCHDSource src={s,s->length,read_source,NULL,close_source,notify_source,s};
 LRCHD*c=lr_chd_open(&src,&error);assert(c&&!error);s->live=true;return c;
}
static void block_refuse(BlockBackend*b,uint64_t media,uint64_t off,size_t n)
{
 LRDiskCHDBatch out={0};BlockBackend before={0};if(b)memcpy(&before,b,sizeof(before));
 assert(lr_disk_submit_chd_batch(b,media,off,n,&out)<0&&batch_zero(&out,sizeof(out)));
 if(b)assert(!memcmp(&before,b,sizeof(before)));
}
int main(int argc,char**argv)
{
 assert(argc==2);batch_owner=sthread_get_current_thread_id();Source source,other_source;
 LRCHD*c=block_open(&source,argv[1]);DriveInfo disc={IF_IDE,0,1,true};
 BlockBackend b={.dinfo=&disc,.m={.kind=LR_MEDIUM_CHD,.chd=c,.xbox_disc=true,
 .length=0x3e0000,.base=0x20000},.media_id=7,.requests={1,2,3,4,5,6,7,8},.pending=8,.callbacks=17};
 registered_backend=&b;registered_disc=&disc;BlockBackend before=b;
 LRDiskCHDBatch out={0};assert(!lr_disk_submit_chd_batch(&b,7,123,0x180000,&out));
 assert(!memcmp(&before,&b,sizeof(b))&&out.decoded.count==2&&lr_disk_chd_batch_matches(&b,&out));
 LRDiskCHDBatch saved;memcpy(&saved,&out,sizeof(saved));
 assert(lr_disk_submit_chd_batch(&b,7,0,1,&out)==-EBUSY&&!memcmp(&saved,&out,sizeof(out)));block_locked=false;
 assert(lr_disk_submit_chd_batch(&b,0,0,0,&out)==-EBUSY&&!memcmp(&saved,&out,sizeof(out)));
 assert(!lr_disk_chd_batch_matches(&b,&out));block_locked=true;
 LRCHDSpan spans[2];int ready;
 while(!(ready=lr_disk_poll_chd_batch(&out,spans))){struct timespec t={0,1000000};nanosleep(&t,NULL);}
 assert(ready==1&&spans[0].offset==123&&spans[1].offset==123+0x100000);
 for(unsigned i=0;i<2;i++)for(size_t j=0;j<spans[i].length;j++){
  uint64_t a=out.image_base+spans[i].offset+j;
  assert(((const uint8_t*)spans[i].data)[j]==(uint8_t)((a*13)^(a>>9)));
 }
 b.media_id++;assert(!lr_disk_chd_batch_matches(&b,&out));b.media_id--;
 b.m.base++;assert(!lr_disk_chd_batch_matches(&b,&out));b.m.base--;
 b.m.length--;assert(!lr_disk_chd_batch_matches(&b,&out));b.m.length++;
 BlockBackend duplicate=b;registered_backend=&duplicate;
 assert(!lr_disk_chd_batch_matches(&duplicate,&out));registered_backend=&b;
 c=block_open(&other_source,argv[1]);b.m.chd=c;
 assert(!lr_disk_chd_batch_matches(&b,&out));
 lr_chd_close(c);retro_eventcount_free(&other_source.wake);b.m.chd=(LRCHD*)out.decoder_identity;
 out.raw_sha1[0]^=1;assert(!lr_disk_chd_batch_matches(&b,&out));out.raw_sha1[0]^=1;
 out.sha1[0]^=1;assert(!lr_disk_chd_batch_matches(&b,&out));out.sha1[0]^=1;
 out.decoded.offset++;assert(!lr_disk_chd_batch_matches(&b,&out));out.decoded.offset--;
 out.decoded.length--;assert(!lr_disk_chd_batch_matches(&b,&out));out.decoded.length++;
 out.offset++;assert(!lr_disk_chd_batch_matches(&b,&out));out.offset--;
 out.length--;assert(!lr_disk_chd_batch_matches(&b,&out));out.length++;
 assert(lr_disk_chd_batch_matches(&b,&out));
 block_locked=false;block_refuse(&b,7,0,1);block_locked=true;
 LRDiskCHDBatch stale={0};
 assert(lr_disk_submit_chd_batch((BlockBackend*)(uintptr_t)1,7,0,1,&stale)<0&&batch_zero(&stale,sizeof(stale)));
 assert(!lr_disk_chd_batch_matches((BlockBackend*)(uintptr_t)1,&out));
 block_refuse(NULL,7,0,1);block_refuse(&b,0,0,1);block_refuse(&b,8,0,1);
 block_refuse(&b,7,UINT64_MAX,1);block_refuse(&b,7,0,0);
 block_refuse(&b,7,0,0x200001);block_refuse(&b,7,0x3e0000,1);
 b.m.writable=true;block_refuse(&b,7,0,1);b.m.writable=false;
 b.m.xbox_disc=false;block_refuse(&b,7,0,1);b.m.xbox_disc=true;
 b.m.kind=LR_MEDIUM_FILE;block_refuse(&b,7,0,1);b.m.kind=LR_MEDIUM_CHD;
 b.m.base=UINT64_MAX;block_refuse(&b,7,0,1);b.m.base=0x20000;
 disc.type=0;block_refuse(&b,7,0,1);disc.type=IF_IDE;
 disc.bus=1;block_refuse(&b,7,0,1);disc.bus=0;
 disc.unit=0;block_refuse(&b,7,0,1);disc.unit=1;
 disc.media_cd=false;block_refuse(&b,7,0,1);disc.media_cd=true;
 registered_disc=NULL;block_refuse(&b,7,0,1);registered_disc=&disc;
 registered_backend=&duplicate;block_refuse(&b,7,0,1);registered_backend=&b;
 LRCHDRequest*held[6];for(unsigned i=0;i<6;i++)assert(!lr_chd_submit(b.m.chd,0,2048,&held[i]));
 LRDiskCHDBatch full={0};before=b;
 assert(lr_disk_submit_chd_batch(&b,7,0,0x180000,&full)==-EAGAIN);
 assert(batch_zero(&full,sizeof(full))&&!memcmp(&before,&b,sizeof(b)));
 const void*data;size_t bytes;
 for(unsigned i=0;i<6;i++){assert(wait_result(held[i],&data,&bytes)==1);lr_chd_release(held[i]);}
 lr_chd_close(b.m.chd);b.m.chd=NULL;b.media_id++;
 assert(!lr_disk_chd_batch_matches(&b,&out));
 assert(lr_disk_poll_chd_batch(&out,spans)==1&&spans[0].offset==123);
 lr_disk_release_chd_batch(&out);lr_disk_release_chd_batch(&out);
 assert(batch_zero(&out,sizeof(out)));retro_eventcount_free(&source.wake);
 puts("Actual block CHD batch: optical/media/base/identity/bounds/occupied gates, EAGAIN no normal request mutation and detached results PASS");return 0;
}
