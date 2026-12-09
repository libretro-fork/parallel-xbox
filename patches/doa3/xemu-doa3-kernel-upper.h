/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_KERNEL_UPPER_H
#define XEMU_DOA3_KERNEL_UPPER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define DOA3_UPPER_META UINT32_C(0x84010000)
#define DOA3_UPPER_CODE UINT32_C(0x84011000)
#define DOA3_UPPER_INIT (DOA3_UPPER_CODE + 0x600)
#define DOA3_UPPER_FREE (DOA3_UPPER_CODE + 0x500)
#define DOA3_UPPER_MAGIC UINT32_C(0x3150554b)
#define DOA3_UPPER_FIRST_PFN UINT32_C(0x4012)
#define DOA3_UPPER_END_PFN UINT32_C(0x8000)
/* Caller must attest the bootstrap's genuine mapped PFN ownership before
 * publishing this image. Builder emits no guest memory writes. The guest init
 * entry initializes ONLY the private list and calls the relocated native free
 * inserter. Ordinary kernel allocator entrypoints/counters remain untouched. */
typedef bool (*Doa3UpperRead)(void *, uint32_t, void *, size_t);
static inline uint64_t doa3_upper_hash(const uint8_t *b, size_t n)
{ uint64_t h=UINT64_C(14695981039346656037); size_t i;
  for(i=0;i<n;i++) { h=(h^b[i])*UINT64_C(1099511628211); } return h; }
static inline void doa3_upper_u32(uint8_t *b,uint32_t v)
{ b[0]=(uint8_t)v;b[1]=(uint8_t)(v>>8);b[2]=(uint8_t)(v>>16);b[3]=(uint8_t)(v>>24); }
static inline void doa3_upper_call(uint8_t *image,size_t at,uint32_t target)
{ image[at]=0xe8;doa3_upper_u32(image+at+1,target-(DOA3_UPPER_CODE+(uint32_t)at+5)); }
static inline bool doa3_kernel_upper_build(Doa3UpperRead read,void *opaque,uint8_t image[4096])
{
 static const struct {uint32_t source;uint16_t size,dest;uint64_t hash;} spans[]={
 {0x8001dc6c,450,0x100,UINT64_C(0x8bdab22d8437116b)},
 {0x8001f899,129,0x300,UINT64_C(0x1fcd66e04e90ec0a)},
 {0x8001f93b,116,0x400,UINT64_C(0x964396b19373ef36)},
 {0x8001e331,99,0x500,UINT64_C(0x1767e85d736ba5bb)}};
 size_t i,n=0;uint8_t *b;
 if(!read||!image)return false;
 memset(image,0xcc,4096);
 for(i=0;i<sizeof(spans)/sizeof(spans[0]);i++) {
  b=image+spans[i].dest;
  if(!read(opaque,spans[i].source,b,spans[i].size)||doa3_upper_hash(b,spans[i].size)!=spans[i].hash) {
   memset(image,0xcc,4096);return false;
  }
 }
 /* All relative calls in the four complete, exact-hashed functions. */
 doa3_upper_call(image,0x123,0x8001e46a);
 doa3_upper_call(image,0x18c,0x80014348);
 doa3_upper_call(image,0x20a,DOA3_UPPER_CODE+0x400);
 doa3_upper_call(image,0x258,0x8001fb3c);
 doa3_upper_call(image,0x299,0x80018e40);
 doa3_upper_call(image,0x2a1,0x80014368);
 doa3_upper_call(image,0x2b4,0x80014368);
 doa3_upper_call(image,0x507,0x80014348);
 doa3_upper_call(image,0x535,DOA3_UPPER_CODE+0x300);
 doa3_upper_call(image,0x557,0x80014368);
 doa3_upper_u32(image+0x140,0x7fff); /* Ex MOV EDX, highest PFN immediate */
 doa3_upper_u32(image+0x193,DOA3_UPPER_META+0x84);
 doa3_upper_u32(image+0x222,DOA3_UPPER_META+0x88);
 doa3_upper_u32(image+0x270,DOA3_UPPER_META+0x88);
 doa3_upper_u32(image+0x315,DOA3_UPPER_META);
 doa3_upper_u32(image+0x372,DOA3_UPPER_META+0x80);
 doa3_upper_u32(image+0x378,DOA3_UPPER_META+0x84);
 doa3_upper_u32(image+0x43b,DOA3_UPPER_META);
 doa3_upper_u32(image+0x463,DOA3_UPPER_META+2);
 doa3_upper_u32(image+0x469,DOA3_UPPER_META+0x80);
 doa3_upper_u32(image+0x46f,DOA3_UPPER_META+0x84);
 doa3_upper_u32(image+0x545,DOA3_UPPER_META+0x88);
 /* Completed bootstrap epoch before accepting the cache signature. */
 image[n++]=0x81;image[n++]=0x3d;doa3_upper_u32(image+n,DOA3_UPPER_META+0x8c);n+=4;
 doa3_upper_u32(image+n,DOA3_UPPER_MAGIC);n+=4;
 image[n++]=0x75;image[n]=(uint8_t)(0x80-n-1);n++;
 /* Explicit cache allocation signature only; no retail Ex hook. */
 for(i=0;i<5;i++) {
  static const uint32_t args[]={0x01010000,0x04000000,0x07ffffff,0x1000,4};
  image[n++]=0x81;image[n++]=0x7c;image[n++]=0x24;image[n++]=(uint8_t)(4+4*i);
  doa3_upper_u32(image+n,args[i]);n+=4;
  image[n++]=0x75;image[n]=(uint8_t)(0x80-n-1);n++;
 }
 image[n++]=0xe9;doa3_upper_u32(image+n,(uint32_t)(0x100-n-4));
 image[0x80]=0x31;image[0x81]=0xc0;image[0x82]=0xc2;image[0x83]=0x14;image[0x84]=0;
 /* Guest init: preserve all registers/flags, interrupt state, private list. */
 n=0x600;image[n++]=0x9c;image[n++]=0xfa;image[n++]=0x60;
 image[n++]=0xbf;doa3_upper_u32(image+n,DOA3_UPPER_META);n+=4;
 image[n++]=0xb8;doa3_upper_u32(image+n,0xfffefffe);n+=4;
 image[n++]=0xb9;doa3_upper_u32(image+n,32);n+=4;
 image[n++]=0xfc;image[n++]=0xf3;image[n++]=0xab;
 image[n++]=0x31;image[n++]=0xc0;
 image[n++]=0xb9;doa3_upper_u32(image+n,4);n+=4;
 image[n++]=0xf3;image[n++]=0xab;
 image[n++]=0xbe;doa3_upper_u32(image+n,DOA3_UPPER_FIRST_PFN);n+=4;
 {size_t loop=n;
 image[n++]=0x89;image[n++]=0xf1;image[n++]=0x31;image[n++]=0xd2;
 doa3_upper_call(image,n,DOA3_UPPER_CODE+0x300);n+=5;
 image[n++]=0x46;image[n++]=0x81;image[n++]=0xfe;doa3_upper_u32(image+n,DOA3_UPPER_END_PFN);n+=4;
 image[n++]=0x72;image[n]=(uint8_t)(loop-n-1);n++; }
 image[n++]=0xc7;image[n++]=0x05;doa3_upper_u32(image+n,DOA3_UPPER_META+0x8c);n+=4;
 doa3_upper_u32(image+n,DOA3_UPPER_MAGIC);n+=4;
 image[n++]=0x61;image[n++]=0x9d;image[n++]=0xc3;
 return true;
}
#endif
