/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_DOA_NATIVE_BANKS_H
#define XEMU_NGB_DOA_NATIVE_BANKS_H
#include "patches/doa3/xemu-doa3-kernel-upper.h"
/* Empty-MM state has no relocated assets. Attest the complete original DOA
 * allocations, never the shorter patched bank or constructor-only zero fields.
 * Caller also proves the exact native game recipe and stopped CPU context. */
/* Purpose-bound metadata domain. Two verified views of each lower PTE are
 * intentional here; the general startup reader's anti-alias policy stays intact. */
static inline bool ngb_doa_native_read_span(uint32_t va,size_t n)
{
 if((va==0x163e5b&&n==65)||(va==0x8001dc6c&&n==450)||
    (va==0x8001e46a&&n==68))return true;
 if(n!=4||(va&3))return false;
 if(va==0x1ed164)return true;
 for(unsigned i=0;i<4;i++)
  if(va==0x4889b8+i*28||va==0x4889bc+i*28||va==0x4889c0+i*28||
     va==0x488a28+i*4)return true;
 return (va>=0x83ff0000&&va<0x84000000)||
        (va>=0xc0200000&&va<0xc0210000);
}
/* Both native PTE views resolve to the original lower kernel PTE storage.
 * Output is untouched for every other domain, size or unaligned request. */
static inline bool ngb_doa_native_pte_physical(uint32_t va,size_t n,uint32_t *out)
{
 if(!out||n!=4||(va&3))return false;
 uint32_t proposed;
 if(va>=0x83ff0000&&va<0x84000000)proposed=va-0x80000000;
 else if(va>=0xc0200000&&va<0xc0210000)proposed=0x03ff0000+(va-0xc0200000);
 else return false;
 *out=proposed;return true;
}
static inline bool ngb_doa_native_word(Doa3UpperRead read,void *opaque,uint32_t va,uint32_t *out)
{
 uint8_t b[4];
 if(!read||!out||!read(opaque,va,b,4))return false;
 *out=(uint32_t)b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16|(uint32_t)b[3]<<24;
 return true;
}
static inline bool ngb_doa_native_banks(Doa3UpperRead read,void *opaque)
{
 static const struct {uint32_t va;unsigned bytes;uint64_t hash;} spans[]={
  {0x163e5b,65,UINT64_C(0x25ff26a72219bcf6)},
  {0x8001dc6c,450,UINT64_C(0x8bdab22d8437116b)},
  {0x8001e46a,68,UINT64_C(0x267517e8ef429572)}
 };
 uint8_t source[450];uint32_t imported,bases[4];
 if(!ngb_doa_native_word(read,opaque,0x1ed164,&imported)||imported!=0x8001dc6c)return false;
 for(unsigned i=0;i<sizeof(spans)/sizeof(spans[0]);i++)
  if(!read(opaque,spans[i].va,source,spans[i].bytes)||
     doa3_upper_hash(source,spans[i].bytes)!=spans[i].hash)return false;
 for(unsigned i=0;i<4;i++) {
  uint32_t aux,model,motion;
  if(!ngb_doa_native_word(read,opaque,0x4889b8+i*28,&bases[i])||
     !ngb_doa_native_word(read,opaque,0x4889bc+i*28,&aux)||
     !ngb_doa_native_word(read,opaque,0x4889c0+i*28,&model)||
     !ngb_doa_native_word(read,opaque,0x488a28+i*4,&motion))return false;
  uint32_t base=bases[i];
  if((base&4095)||base<0x80001000||base>0x83fe0000-0x498000||
     aux!=base+0x200000||model!=base+0x218000||motion!=base+0x298000)return false;
  for(unsigned j=0;j<i;j++)
   if(base<bases[j]+0x498000&&bases[j]<base+0x498000)return false;
  uint32_t physical=base-0x80000000,previous;
  if(!ngb_doa_native_word(read,opaque,0x83ff0000+((physical>>12)-1)*4,&previous)||
     ((previous&1)&&!(previous&0x200)))return false;
  for(uint32_t offset=0;offset<0x498000;offset+=4096) {
   uint32_t pte,alias,pa=physical+offset;
   if(!ngb_doa_native_word(read,opaque,0x83ff0000+(pa>>12)*4,&pte)||
      !ngb_doa_native_word(read,opaque,0xc0000000+((base+offset)>>12)*4,&alias)||
      pte!=alias||(pte&0xfffff000)!=pa||(pte&~UINT32_C(0xfffff260))!=3||
      !!(pte&0x200)!=(offset+4096==0x498000))return false;
  }
 }
 return true;
}
#endif
