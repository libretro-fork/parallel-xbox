#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include "xemu-doa3-file-objects.h"
static unsigned char *ram;static uint32_t fail=UINT32_MAX;static unsigned checks,reads;
static bool read_va(void*o,uint32_t a,void*out,unsigned n){(void)o;reads++;if((uint64_t)a+n>0xc10000||(a<=fail&&(uint64_t)a+n>fail))return false;memcpy(out,ram+a,n);return true;}
static void put(uint32_t a,uint32_t x){for(unsigned i=0;i<4;i++)ram[a+i]=(uint8_t)(x>>(i*8));}
static const uint32_t U=0xc07cb0,M=0xc05b80,O=0xb25010,F=0xbfaf9c;
static void setup(void){
 memset(ram,0,0xc10000);
 for(unsigned i=0;i<sizeof(nmc_sources)/sizeof(*nmc_sources);i++)for(unsigned j=0;j<nmc_sources[i].bytes;j++){uint32_t a=nmc_sources[i].address+j;ram[a]=(uint8_t)(a*17+29);}
 put(0x3bef68+0x2c,0x1713f0);put(0x3bef68+0x10,0x1717e0);
 ram[U]=ram[M]=ram[F]=1;ram[U+1]=ram[M+1]=ram[F+1]=2;
 put(U+4,M);put(M+8,O);put(O,0x3bef68);put(O+4,F);put(F+0x13c,F);
 put(F+0x128,0x85);put(F+4,0x81d40000);put(F+0x12c,0x103);put(F+0x130,0x1234);
 put(F+0x134,0x34abcdef);put(F+0x138,0x12);put(F+0x140,0x34abcdef);put(F+0x144,0x2000);
 put(F+0xc,2048);put(F+0x14,0x123456);put(F+0x18,0x800);put(F+0x20,4);
 put(U+0x18,0x1001);put(U+0x24,0x81d40000);put(U+0x28,8192);put(F+0x1c,4096);
 put(U+0x30,0x1000);put(U+0x14,1);put(U+0x1c,4);put(U+0x20,2);
 put(M+0x10,0x1001);put(M+0x14,8192);put(M+0x30,4);put(M+0x20,4);
}
static void refuse(uint32_t u){NonmotionObjectChain v,old;memset(&v,0xa5,sizeof(v));memcpy(&old,&v,sizeof(v));assert(!nonmotion_object_chain(read_va,NULL,u,&v));assert(!memcmp(&v,&old,sizeof(v)));checks++;}
int main(void){
 ram=calloc(1,0xc10000);assert(ram);setup();NonmotionObjectChain v;
 assert(nonmotion_object_chain(read_va,NULL,U,&v));
 assert(v.chain_bound&&v.U==U&&v.M==M&&v.O==O&&v.F==F&&v.V==0x3bef68&&v.ovl==F+0x12c);
 assert(v.handle==0x85&&v.dest==0x81d40000&&v.offset==UINT64_C(0x1234abcdef)&&v.desired_offset_low==0x34abcdef&&v.bytes==8192);
 assert(v.io_status==0x103&&v.information==0x1234&&v.upper_status==2&&v.middle_status==2&&v.file_status==2);
 assert(v.upper_start_sector==0x1000&&v.upper_position==1&&v.upper_requested==4&&v.upper_completed==2);
 assert(v.upper_request_sector==0x1001&&v.upper_dest==0x81d40000&&v.upper_capacity==8192&&v.file_completed==4096);
 assert(v.middle_origin==0x1001&&v.middle_bytes==8192&&v.middle_target==4&&v.middle_chunk==4&&v.sector_size==2048&&v.file_sectors==0x123456&&v.file_position==0x800&&v.chunk_sectors==4);checks++;
 /* Native state transitions are observations, never synthesized completion. */
 ram[F+1]=1;ram[M+1]=3;ram[U+1]=3;assert(nonmotion_object_chain(read_va,NULL,U,&v)&&v.file_status==1&&v.middle_status==3&&v.upper_status==3);checks++;
 const uint32_t at[]={U,U+4,M,M+8,O,O+4,F,F+0x13c};
 for(unsigned i=0;i<sizeof(at)/sizeof(*at);i++){uint32_t a=at[i];ram[a]^=1;refuse(U);ram[a]^=1;}
 uint32_t save=nmc_u32(ram+F+0x128);put(F+0x128,0);refuse(U);put(F+0x128,UINT32_MAX);refuse(U);put(F+0x128,save);
 const uint32_t links[]={U+4,M+8,O+4};const uint32_t lo[]={0xc05ac0,0xb24ff0,0xbfa920},hi[]={0xc064c0,0xb25130,0xbfdd00};
 for(unsigned i=0;i<3;i++){save=nmc_u32(ram+links[i]);uint32_t bad[]={0,lo[i]-1,hi[i],save+1};for(unsigned j=0;j<4;j++){put(links[i],bad[j]);refuse(U);}put(links[i],save);}
 const uint32_t alternate[]={0x900000,0x900400,0x900800};const unsigned object_bytes[]={0x40,8,0x14c};const uint32_t originals[]={M,O,F};
 for(unsigned i=0;i<3;i++){memcpy(ram+alternate[i],ram+originals[i],object_bytes[i]);if(i==2)put(alternate[i]+0x13c,alternate[i]);put(links[i],alternate[i]);refuse(U);put(links[i],originals[i]);}
 refuse(0xc07a3f);refuse(0xc08dc0);refuse(U+1);
 for(unsigned i=0;i<sizeof(nmc_sources)/sizeof(*nmc_sources);i++)for(unsigned j=0;j<nmc_sources[i].bytes;j++){uint32_t a=nmc_sources[i].address+j;ram[a]^=1;refuse(U);ram[a]^=1;fail=a;refuse(U);fail=UINT32_MAX;}
 const uint32_t bases[]={U,M,O,F};const unsigned sizes[]={0x34,0x40,8,0x14c};for(unsigned i=0;i<4;i++)for(unsigned j=0;j<sizes[i];j++){fail=bases[i]+j;refuse(U);fail=UINT32_MAX;}
 free(ram);printf("actual SDKobject chain transactional controls PASS %u\n",checks);return 0;
}
