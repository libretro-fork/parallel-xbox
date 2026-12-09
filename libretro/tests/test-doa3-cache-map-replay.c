/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Asset-free cold replay through the actual provider with synthetic media. */
#include "doa3-cache-repeat-metadata.h"
static void replay(unsigned mapping)
{
 init_disc();medium.m.length=UINT64_C(0x40000000);
 put(disc+40*2048+64+4,100);put(disc+40*2048+64+8,0x3f000000);
 assert(lr_doa3_cache_configure(true));assert(lr_doa3_cache_register(0x04000000,LR_DOA3_CACHE_ALLOCATION));
 if(mapping==DOA3_SECTOR_MAP_DIRECT){
  doa3_sector_put32(guest+0x04000000+88,0);LRDoa3CacheState s;
  assert(lr_doa3_cache_state(&s)&&lr_doa3_cache_restore(&s));
 }
 unsigned hits=0,misses=0;uint64_t backend_bytes=0,payload_before=replay_payload_bytes;
 for(unsigned i=0;i<sizeof(replay_requests)/sizeof(replay_requests[0]);i++) {
  const void *a;void *oa;unsigned old=backend,completed=completions;
  uint64_t off=replay_requests[i].offset;uint32_t size=replay_requests[i].size;
  assert(lr_disk_aio_read_view(&medium,off,size,&a,&oa,complete,NULL));
  assert(completions==completed);if(backend==old)hits++;else {misses++;backend_bytes+=size;}
  poll_one();assert(completions==completed+1&&a&&oa);
  assert(((const uint8_t*)a)[0]==(uint8_t)((off>>20)^off));
  uint64_t last=off+size-1;assert(((const uint8_t*)a)[size-1]==(uint8_t)((last>>20)^last));
  ((LRReadViewOwner*)oa)->release(oa);
 }
 printf("map=%08x requests=%zu hits=%u misses=%u backend_bytes=%llu copied_payload_bytes=%llu\n",mapping,sizeof(replay_requests)/sizeof(replay_requests[0]),hits,misses,(unsigned long long)backend_bytes,(unsigned long long)(replay_payload_bytes-payload_before));
 assert(hits+misses==sizeof(replay_requests)/sizeof(replay_requests[0]));
 if(mapping==DOA3_SECTOR_MAP_DIRECT)assert(hits==23&&misses==103&&backend_bytes==12156928&&replay_payload_bytes-payload_before==11337728);
 else assert(hits==50&&misses==76&&backend_bytes==9003008&&replay_payload_bytes-payload_before==8105984);
 assert(lr_doa3_cache_configure(false));
}
int main(void){replay(DOA3_SECTOR_MAP_DIRECT);replay(DOA3_SECTOR_MAP_FOLD);return 0;}
