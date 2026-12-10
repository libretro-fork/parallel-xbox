/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifndef READY_FLOW_HEADER
#define READY_FLOW_HEADER "../../patches/doa3/xemu-doa3-ready-flow.h"
#endif
#include READY_FLOW_HEADER
static unsigned char data[16384];
static uint32_t mutate=UINT32_MAX,fail=UINT32_MAX;
static unsigned reads;
static bool read_bytes(void*opaque,uint32_t a,void*out,unsigned n)
{
 (void)opaque;reads++;unsigned offset=0;
 for(unsigned i=0;i<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans);i++){
  uint32_t lo=doa3_ready_flow_spans[i].address;unsigned z=doa3_ready_flow_spans[i].bytes;
  if(a>=lo&&(uint64_t)a+n<=(uint64_t)lo+z){
   if(a<=fail&&(uint64_t)a+n>fail)return false;
   memcpy(out,data+offset+a-lo,n);
   if(a<=mutate&&(uint64_t)a+n>mutate)((unsigned char*)out)[mutate-a]^=1;
   return true;
  }
  offset+=z;
 }
 assert(!"guard read outside exact consumed source rows");return false;
}
int main(int argc,char**argv)
{
 assert(argc==2);FILE*f=fopen(argv[1],"rb");assert(f);
 unsigned total=0;for(unsigned i=0;i<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans);i++)total+=doa3_ready_flow_spans[i].bytes;
 assert(total<=sizeof(data)&&fread(data,1,total,f)==total&&fgetc(f)==EOF);fclose(f);
 assert(!doa3_ready_flow_attest(NULL,NULL));assert(doa3_ready_flow_attest(read_bytes,NULL));
 unsigned tested=0;
 for(unsigned i=0;i<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans);i++){
  uint32_t a=doa3_ready_flow_spans[i].address;unsigned n=doa3_ready_flow_spans[i].bytes;
  for(unsigned j=0;j<n;j++){
   mutate=a+j;assert(!doa3_ready_flow_attest(read_bytes,NULL));mutate=UINT32_MAX;
   fail=a+j;assert(!doa3_ready_flow_attest(read_bytes,NULL));fail=UINT32_MAX;tested++;
  }
 }
 /* Each unrelated public padding/owner byte must remain unconsumed. */
 static const struct {uint32_t a,n;} padding[]={{0x77fe8,8},{0x7e538,8},{0x79cbe,2},{0x79cdc,4},{0x79d72,13},{0x80bc4,12},{0x80c2d,3},{0x748c8,8},{0x74d15,11}};
 for(unsigned i=0;i<sizeof(padding)/sizeof(*padding);i++)for(unsigned j=0;j<padding[i].n;j++){
  mutate=fail=padding[i].a+j;assert(doa3_ready_flow_attest(read_bytes,NULL));
 }
 printf("Loading-flow producer guards: %u consumed bytes mutation+read-fault refused, owned-padding exclusions PASS\n",tested);
}
