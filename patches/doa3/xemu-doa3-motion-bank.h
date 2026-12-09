/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_MOTION_BANK_H
#define XEMU_DOA3_MOTION_BANK_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
/* Private, pre-initializer recipe only. The caller must attest the genuine
 * eight-MiB upper allocation, ordinary page mappings, aliases and stopped CPU
 * before publishing these intents. No active-bank relocation or state schema. */
#define DOA3_MOTION_BANK_BYTES UINT32_C(0x00800000)
#define DOA3_MOTION_BANK_ARENA UINT32_C(0x00200000)
#define DOA3_MOTION_BANK_CAVE UINT32_C(0x0006a471)
#define DOA3_MOTION_BANK_CALL UINT32_C(0x00081cd5)
typedef bool (*Doa3MotionBankRead)(void *,uint32_t,void *,unsigned);
typedef struct { uint32_t address; unsigned size; uint8_t bytes[15]; } Doa3MotionBankIntent;
typedef struct { unsigned count; Doa3MotionBankIntent writes[3]; } Doa3MotionBankPlan;
static const struct { uint32_t address; unsigned size; uint64_t hash; } doa3_motion_bank_sources[]={
{0x81c00,128,UINT64_C(0xd507e9a1874d0b7f)},
{0x81c80,128,UINT64_C(0x34e498c153cbc8d7)},
{0x81d00,53,UINT64_C(0x69ce148616eb73a0)},
{0x6a440,64,UINT64_C(0x892db4eb39bf37ab)},
{0x691f0,110,UINT64_C(0xe25d1074c097a4e7)},
{0xc6bcb,104,UINT64_C(0x2331b164ddc8accd)},
{0xce5e2,128,UINT64_C(0x9dcf9812441ef1bd)},
{0xce662,48,UINT64_C(0xb2989ef143558af8)},
{0x19821c,38,UINT64_C(0x9c6d4ac12b465e3c)},
{0x1982ea,19,UINT64_C(0x30b6caf19798cee1)},
{0x1622c0,93,UINT64_C(0x637b39f7da9d78d5)},
{0x9ddb0,128,UINT64_C(0x2fbbcc017cf4179d)},
{0x9de30,96,UINT64_C(0x6ebcbb3ed3ea9412)},
{0x157fb0,55,UINT64_C(0xac87eda9965a015f)},
{0x7e9c0,128,UINT64_C(0xa2430b8deec06669)},
{0x7ea40,59,UINT64_C(0x3be0928bf0b939a8)},
{0x7e030,128,UINT64_C(0x2e9377c6e9b80fb3)},
{0x7e0b0,10,UINT64_C(0x6475913316458581)},
{0x7e6a0,85,UINT64_C(0x97708077e3fce0c1)},
{0x80090,128,UINT64_C(0xe75bc75fd0e21252)},
{0x80110,24,UINT64_C(0xad4647ee4e821643)},
{0x9e9a0,128,UINT64_C(0xc7cb257e205f4e6f)},
{0x9ea20,61,UINT64_C(0x232a47ccc5d5bb3b)},
{0x97620,71,UINT64_C(0xbe0297ef04178dd6)},
{0x163e5b,65,UINT64_C(0x25ff26a72219bcf6)},
{0x308770,128,UINT64_C(0x58f800521f6bbbff)},
{0x3087f0,128,UINT64_C(0xe02fb10d4803f661)},
{0x308870,128,UINT64_C(0x3dc775f9e8ee422c)},
{0x3088f0,128,UINT64_C(0x13bf18e8d2fe8bd6)},
{0x308970,128,UINT64_C(0x130cd0b57e9b6be2)},
{0x3089f0,128,UINT64_C(0xac6bfa9ab3f8d952)},
{0x308a70,128,UINT64_C(0x973775aa358c97a4)},
{0x308af0,128,UINT64_C(0xef9f1e7706538c1d)},
{0x308b70,128,UINT64_C(0x44efbecc96148972)},
{0x308bf0,128,UINT64_C(0xae108ba16d433e7d)},
{0x308c70,128,UINT64_C(0x6737ae319e290bc5)},
{0x308cf0,128,UINT64_C(0x9833e159a3fe93e3)},
{0x308d70,128,UINT64_C(0x17a259854d9de1bf)},
{0x308df0,128,UINT64_C(0x1d33a8a6e9763a70)},
{0x308e70,128,UINT64_C(0xb0ddb0f574a78978)},
{0x308ef0,128,UINT64_C(0x35d2429d96eefc5d)},
{0x308f70,128,UINT64_C(0x2f67d3a37c2ac0ea)},
{0x308ff0,16,UINT64_C(0xf88c0238c991c7bf)},
{0x309000,128,UINT64_C(0x5548198fe4343b81)},
{0x309080,128,UINT64_C(0x6e4c59ee0cb5e08d)},
{0x309100,128,UINT64_C(0xcfa278231c072c8b)},
{0x309180,128,UINT64_C(0xa409d2397f25eea6)},
{0x309200,128,UINT64_C(0x11a226f0bd683eb0)},
{0x309280,128,UINT64_C(0xe80bc9ccf4a98249)},
{0x309300,128,UINT64_C(0xe0f292cc87bf0cf5)},
{0x309380,128,UINT64_C(0x6cf7274cfb45cfbb)},
{0x309400,128,UINT64_C(0xe508b59590a7188e)},
{0x309480,128,UINT64_C(0x85e6c689c6c85070)},
{0x309500,32,UINT64_C(0xf1f282ad41b924a5)},
};
static inline void doa3_motion_bank_put32(uint8_t *p,uint32_t v)
{for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static inline bool doa3_motion_bank_plan(Doa3MotionBankRead read,void *opaque,
                                       uint32_t upper_virtual,Doa3MotionBankPlan *plan)
{
 if(!plan)return false;
 plan->count=0;
 if(!read||(upper_virtual&4095)||upper_virtual<UINT32_C(0x84012000)||
    upper_virtual>UINT32_C(0x87800000))return false;
 const uint8_t native_size[4]={0x00,0x80,0x49,0x00};
 const uint8_t owned_size[4]={0x00,0x80,0x29,0x00};
 const uint8_t native_call[5]={0x05,0x00,0x00,0x08,0x00};
 uint8_t helper[15]={0x8d,0x87,0xd8,0x75,0xb7,0xff,0xc1,0xe0,0x13,0x05,0,0,0,0,0xc3};
 uint8_t call[5]={0xe8,0,0,0,0},now_size[4],now_call[5],now_helper[15];
 doa3_motion_bank_put32(helper+10,upper_virtual);
 doa3_motion_bank_put32(call+1,DOA3_MOTION_BANK_CAVE-(DOA3_MOTION_BANK_CALL+5));
 if(!read(opaque,0x81cba,now_size,4)||!read(opaque,DOA3_MOTION_BANK_CALL,now_call,5)||
    !read(opaque,DOA3_MOTION_BANK_CAVE,now_helper,15))return false;
 bool pristine=!memcmp(now_size,native_size,4)&&!memcmp(now_call,native_call,5);
 bool owned=!memcmp(now_size,owned_size,4)&&!memcmp(now_call,call,5)&&!memcmp(now_helper,helper,15);
 for(unsigned i=0;i<15;i++)pristine=pristine&&now_helper[i]==0x90;
 if(!pristine&&!owned)return false;
 for(unsigned i=0;i<sizeof(doa3_motion_bank_sources)/sizeof(doa3_motion_bank_sources[0]);i++) {
  const uint32_t a=doa3_motion_bank_sources[i].address;
  const unsigned n=doa3_motion_bank_sources[i].size;
  uint8_t bytes[128];if(!read(opaque,a,bytes,n))return false;
  for(unsigned j=0;j<n;j++) {
   const uint32_t p=a+j;
   if(p>=0x81cba&&p<0x81cbe)bytes[j]=native_size[p-0x81cba];
   if(p>=DOA3_MOTION_BANK_CALL&&p<DOA3_MOTION_BANK_CALL+5)bytes[j]=native_call[p-DOA3_MOTION_BANK_CALL];
   if(p>=DOA3_MOTION_BANK_CAVE&&p<DOA3_MOTION_BANK_CAVE+15)bytes[j]=0x90;
  }
  uint64_t h=UINT64_C(14695981039346656037);
  for(unsigned j=0;j<n;j++)h=(h^bytes[j])*UINT64_C(1099511628211);
  if(h!=doa3_motion_bank_sources[i].hash)return false;
 }
 if(owned)return true;
 plan->writes[0]=(Doa3MotionBankIntent){.address=DOA3_MOTION_BANK_CAVE,.size=15};
 memcpy(plan->writes[0].bytes,helper,15);
 plan->writes[1]=(Doa3MotionBankIntent){.address=0x81cba,.size=4};
 memcpy(plan->writes[1].bytes,owned_size,4);
 plan->writes[2]=(Doa3MotionBankIntent){.address=DOA3_MOTION_BANK_CALL,.size=5};
 memcpy(plan->writes[2].bytes,call,5);plan->count=3;return true;
}
#endif
