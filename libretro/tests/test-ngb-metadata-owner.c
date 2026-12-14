/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
enum {IF_IDE=1,LR_MEDIUM_FILE=1,LR_MEDIUM_VFS,LR_MEDIUM_CHD};
typedef struct DriveInfo {int type,bus,unit;bool media_cd;} DriveInfo;
typedef struct BlockBackend {
 DriveInfo *dinfo;void *dev;
 struct {bool writable,xbox_disc;int64_t length;int kind;void *file,*vfs,*chd;} m;
 uint64_t media_id;int refcnt;
} BlockBackend;
static DriveInfo disc,*registered_disc;static BlockBackend backend,*registered_backend;
static bool locked;static unsigned controls;
static bool bql_locked(void){return locked;}
static DriveInfo *drive_get(int type,int bus,int unit)
{assert(type==IF_IDE&&!bus&&unit==1);return registered_disc;}
static BlockBackend *blk_by_legacy_dinfo(DriveInfo*d)
{assert(d==registered_disc);return registered_backend;}
#include "ngb-metadata-owner-api.c"
static void reset(void)
{
 disc=(DriveInfo){IF_IDE,0,1,true};registered_disc=&disc;
 backend=(BlockBackend){.dinfo=&disc,.dev=&disc,.m={.xbox_disc=true,.length=0x100000,.kind=LR_MEDIUM_FILE,.file=&disc,.vfs=&disc,.chd=&disc},.media_id=8,.refcnt=1};
 registered_backend=&backend;locked=true;
}
static void fails(BlockBackend*b)
{
 uint64_t out=0x12345678;int before=backend.refcnt;
 assert(!lr_disk_retain_metadata_owner(b,&out));
 assert(out==0x12345678&&backend.refcnt==before);controls++;
}
int main(void)
{
 for(unsigned fault=0;fault<19;fault++){
  reset();BlockBackend*b=&backend;
  switch(fault){case 0:locked=false;break;case 1:registered_disc=NULL;break;
  case 2:registered_backend=NULL;break;case 3:b=(BlockBackend*)(uintptr_t)1;break;
  case 4:b=NULL;break;case 5:backend.dinfo=NULL;break;case 6:disc.type=0;break;
  case 7:disc.bus=1;break;case 8:disc.unit=0;break;case 9:disc.media_cd=false;break;
  case 10:backend.media_id=0;break;case 11:backend.m.writable=true;break;
  case 12:backend.m.xbox_disc=false;break;case 13:backend.m.length=0;break;
  case 14:backend.m.kind=0;break;case 15:backend.refcnt=0;break;case 16:backend.refcnt=INT_MAX;break;
  case 17:backend.dev=NULL;break;case 18:backend.m.file=NULL;break;}
  fails(b);
 }
 for(unsigned kind=LR_MEDIUM_FILE;kind<=LR_MEDIUM_CHD;kind++){
  reset();backend.m.kind=kind;uint64_t media=0;
  assert(lr_disk_retain_metadata_owner(&backend,&media)&&media==8&&backend.refcnt==2);controls++;
  assert(lr_disk_metadata_owner_current(&backend,media));controls++;
  backend.dev=NULL;assert(!lr_disk_metadata_owner_current(&backend,media));controls++;
  backend.dev=&disc;
  backend.media_id++;assert(!lr_disk_metadata_owner_current(&backend,media));controls++;
  /* The held reference survives removal of the registry's original owner. */
  registered_backend=NULL;backend.refcnt--;
  assert(backend.refcnt==1&&!lr_disk_metadata_owner_current(&backend,media));controls++;
  backend.refcnt--;assert(!backend.refcnt);controls++;
 }
 reset();assert(!lr_disk_retain_metadata_owner(&backend,NULL)&&backend.refcnt==1);controls++;
 reset();assert(!lr_disk_metadata_owner_current((BlockBackend*)(uintptr_t)1,8));controls++;
 printf("PASS %u actual metadata-owner controls\n",controls);return 0;
}
