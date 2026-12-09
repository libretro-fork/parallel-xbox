/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../patches/doa3/xemu-doa3-sector-cache-core.h"
static void mapping_controls(uint8_t *ram,uint8_t *saved,const uint8_t *data)
{
 uint8_t id[128]={0};Doa3SectorCore c={0};unsigned slot,n;
 doa3_sector_put32(id+DOA3_SECTOR_MAP_OFFSET,DOA3_SECTOR_MAP_FOLD);
 assert(doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,false));
 assert(c.mapping==DOA3_SECTOR_MAP_FOLD);
 const uint32_t sectors[]={1,511,512,8192,8704,131072,UINT32_MAX-1};
 const unsigned expected[]={1,511,512,512,0,512,4606};
 for(unsigned i=0;i<sizeof(sectors)/sizeof(sectors[0]);i++)assert(doa3_sector_slot(&c,sectors[i])==expected[i]);
 doa3_sector_fill(&c,510*2048,data,4096);
 assert(doa3_sector_acquire(&c,510*2048,4096,&slot,&n));
 assert(doa3_sector_release(&c,slot,n));
 doa3_sector_fill(&c,511*2048,data,4096);
 /* Blocks0 and1 happen to have adjacent payload slots: still no cross-block loan. */
 assert(!doa3_sector_acquire(&c,511*2048,4096,&slot,&n));
 const uint8_t *hit=doa3_sector_acquire(&c,511*2048,2048,&slot,&n);assert(hit&&!memcmp(hit,data,2048));
 doa3_sector_fill(&c,(17*512+511)*2048,data+2048,2048);assert(!memcmp(hit,data,2048));
 assert(doa3_sector_release(&c,slot,n));
 doa3_sector_fill(&c,(17*512+511)*2048,data+2048,2048);
 assert(!doa3_sector_acquire(&c,511*2048,2048,&slot,&n));
 memcpy(saved,ram,DOA3_SECTOR_EXTENT);assert(doa3_sector_disable(&c));
 assert(c.mapping==DOA3_SECTOR_MAP_INVALID&&!c.guest);
 assert(doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,true));
 assert(!memcmp(saved,ram,DOA3_SECTOR_EXTENT));
 /* A legal LBA tag in its old direct slot is NOT legal under folded mapping. */
 doa3_sector_put32(ram+DOA3_SECTOR_TAGS+100*4,8293);
 assert(!doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,true));
 assert(!c.active&&!c.guest&&c.mapping==DOA3_SECTOR_MAP_INVALID);
 memcpy(ram,saved,DOA3_SECTOR_EXTENT);
 doa3_sector_put32(id+DOA3_SECTOR_MAP_OFFSET,0xdeadbeef);
 assert(!doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,true));
 assert(!c.active&&!c.guest&&c.mapping==DOA3_SECTOR_MAP_INVALID);
 assert(!memcmp(saved,ram,DOA3_SECTOR_EXTENT));
 puts("PASS folded mapping:known slots,within-block hit,cross-block fallback,pins,full restore validation,unknown marker,inactive failure");
}
int main(void){
 uint8_t *ram=calloc(1,DOA3_SECTOR_EXTENT),*saved=malloc(DOA3_SECTOR_EXTENT),data[4096],id[128];
 assert(ram&&saved);memset(id,37,sizeof(id));for(unsigned i=0;i<sizeof(data);i++)data[i]=(uint8_t)i;
 doa3_sector_put32(id+DOA3_SECTOR_MAP_OFFSET,0);
 Doa3SectorCore c={0};unsigned slot,n;assert(doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,false));
 assert(!doa3_sector_acquire(&c,2048,2048,&slot,&n));
 doa3_sector_fill(&c,2048,data,4096);const uint8_t *hit=doa3_sector_acquire(&c,2048,4096,&slot,&n);assert(hit&&!memcmp(hit,data,4096));
 assert(!doa3_sector_disable(&c));doa3_sector_fill(&c,(1+DOA3_SECTOR_SLOTS)*2048u,data+1,2048);assert(!memcmp(hit,data,4096));
 assert(doa3_sector_release(&c,slot,n));assert(!doa3_sector_release(&c,slot,n));
 doa3_sector_fill(&c,(1+DOA3_SECTOR_SLOTS)*2048u,data+1,2048);assert(!doa3_sector_acquire(&c,2048,2048,&slot,&n));
 assert(doa3_sector_acquire(&c,(1+DOA3_SECTOR_SLOTS)*2048u,2048,&slot,&n));assert(doa3_sector_release(&c,slot,n));
 /* Slot wrap is an ordinary miss, never a discontiguous pointer. */
 doa3_sector_fill(&c,(DOA3_SECTOR_SLOTS-1)*2048u,data,4096);assert(!doa3_sector_acquire(&c,(DOA3_SECTOR_SLOTS-1)*2048u,4096,&slot,&n));
 assert(!doa3_sector_acquire(&c,2049,2048,&slot,&n));assert(!doa3_sector_acquire(&c,2048,2049,&slot,&n));assert(!doa3_sector_acquire(&c,UINT64_MAX,4096,&slot,&n));
 memcpy(saved,ram,DOA3_SECTOR_EXTENT);assert(doa3_sector_disable(&c));assert(doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,true));assert(!memcmp(saved,ram,DOA3_SECTOR_EXTENT));
 ram[0]^=1;assert(!doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,true));ram[0]^=1;
 doa3_sector_put32(ram+DOA3_SECTOR_TAGS,100001);assert(!doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,1,100000,id,true));
 assert(!doa3_sector_bind(&c,ram,DOA3_SECTOR_EXTENT,UINT32_MAX,1,id,false));
 mapping_controls(ram,saved,data);
 free(saved);free(ram);puts("PASS guest-only sector tags/payload, pins/eviction, slot wrap, bounded ranges, exact state rewind and malformed metadata");return 0;
}
