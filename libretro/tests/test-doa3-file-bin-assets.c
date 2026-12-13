#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xemu-doa3-file-assets.h"
static unsigned char *ram;static uint32_t fail=UINT32_MAX;static unsigned checks;
static void put(uint32_t a,uint32_t v){for(unsigned i=0;i<4;i++)ram[a+i]=(uint8_t)(v>>(i*8));}
static bool rd(void*o,uint32_t a,void*b,unsigned n){(void)o;if((uint64_t)a+n>0xc10000||(fail>=a&&(uint64_t)fail<a+n))return false;memcpy(b,ram+a,n);return true;}
#define FILL(g) for(unsigned i=0;i<sizeof(g)/sizeof(*(g));i++)for(unsigned k=0;k<(g)[i].bytes;k++){uint32_t a=(g)[i].address+k;ram[a]=(uint8_t)(a*17+29);}
static void setup(void){memset(ram,0,0xc10000);fail=UINT32_MAX;FILL(doa3_file_asset_guards);FILL(doa3_file_bin_asset_guards);
 put(0x301618,0x3015c4);put(0x30161c,0x3015e0);
 for(unsigned i=0;i<35;i++){const Doa3FileAsset*p=&doa3_file_assets[i];ram[(p->kind?0x3015e0:0x3015c4)+p->character]=(uint8_t)p->descriptor;}
 ram[0x30857c]=292&255;ram[0x30857d]=292>>8;
 ram[0x3085a0]=612&255;ram[0x3085a1]=612>>8;
}
static const uint32_t S=0x700000,D=0x81d40000;
static Doa3FileBinContext bin(const Doa3FileAsset*p,unsigned bank){setup();uint32_t v[]={0x8007f,p->asset,D,0x8062c,p->asset,D,0,0,0,0,0,0xabcd0000|bank};for(unsigned i=0;i<12;i++)put(S+i*4,v[i]);uint32_t item=0x4a104a+bank*6;ram[item]=2;ram[item+1]=(uint8_t)p->character;ram[item+2]=0x42;put(0x4889bc+bank*28,D);return (Doa3FileBinContext){S,p->asset,D,0x8062c,item};}
static void no(Doa3FileBinContext c){const Doa3FileAsset*out=&doa3_file_assets[0];assert(!doa3_file_bin_asset_bind(rd,NULL,&c,&out));assert(out==&doa3_file_assets[0]);checks++;}
int main(void){ram=calloc(1,0xc10000);assert(ram);assert(sizeof(doa3_file_assets)/sizeof(*doa3_file_assets)==37);
 for(unsigned j=0;j<2;j++){const Doa3FileAsset*p=&doa3_file_assets[35+j];assert(p->asset==(j?612u:292u)&&p->kind==2&&p->descriptor==0&&p->bytes==(j?75776u:77824u));
  for(unsigned bank=0;bank<4;bank++){Doa3FileBinContext c=bin(p,bank);const Doa3FileAsset*out=NULL;assert(doa3_file_bin_asset_bind(rd,NULL,&c,&out)&&out==p);checks++;
   const uint32_t bad[]={S,S+4,S+8,S+12,S+16,S+20,S+44,c.worker_item,c.worker_item+1,0x4889bc+bank*28,0x308568+p->character*4};
   for(unsigned k=0;k<sizeof(bad)/sizeof(*bad);k++){ram[bad[k]]^=1;no(c);ram[bad[k]]^=1;}
   for(unsigned k=0;k<48;k++){fail=S+k;no(c);}fail=UINT32_MAX;
   c.raw_id|=0xbeef0000;no(c);c=bin(p,bank);put(S+4,p->asset|0xbeef0000);put(S+16,p->asset|0xbeef0000);no(c);
   c=bin(p,bank);c.worker_item+=6;ram[c.worker_item]=2;ram[c.worker_item+1]=(uint8_t)p->character;no(c);c=bin(p,bank);put(S+44,4);no(c);
   c=bin(p,bank);c.caller++;no(c);c=bin(p,bank);c.destination+=4;no(c);
   /* Category is not the bin kind; any source-proven original byte remains. */
   c=bin(p,bank);ram[c.worker_item+2]=0xff;out=NULL;assert(doa3_file_bin_asset_bind(rd,NULL,&c,&out));checks++;
   c=bin(p,bank);out=NULL;assert(!doa3_file_asset_bind(rd,NULL,S,p->asset,D,p->caller,&out)&&!out);checks++;
  }
  Doa3FileBinContext c=bin(p,0);
  for(unsigned i=0;i<sizeof(doa3_file_bin_asset_guards)/sizeof(*doa3_file_bin_asset_guards);i++){uint32_t a=doa3_file_bin_asset_guards[i].address;ram[a]^=1;no(c);ram[a]^=1;fail=a;no(c);fail=UINT32_MAX;}
 }

 /* Continuation association uses ONLY surviving S12..47; first12 unreadable
  * or clobbered is valid here, while strict entry must reject it. */
 for(unsigned j=0;j<2;j++)for(unsigned bank=0;bank<4;bank++){
  const Doa3FileAsset*p=&doa3_file_assets[35+j],*out=NULL;
  Doa3FileBinContext c=bin(p,bank);put(S,1);put(S+4,0x11223344);put(S+8,0x55667788);
  assert(doa3_file_bin_asset_continue(rd,NULL,&c,&out)&&out==p);checks++;
  no(c);fail=S;out=NULL;assert(doa3_file_bin_asset_continue(rd,NULL,&c,&out)&&out==p);checks++;fail=UINT32_MAX;
  const uint32_t bad[]={S+12,S+16,S+20,S+44,c.worker_item,c.worker_item+1,0x4889bc+bank*28};
  for(unsigned k=0;k<sizeof(bad)/sizeof(*bad);k++){ram[bad[k]]^=1;out=&doa3_file_assets[0];assert(!doa3_file_bin_asset_continue(rd,NULL,&c,&out)&&out==&doa3_file_assets[0]);checks++;ram[bad[k]]^=1;}
  for(unsigned k=12;k<48;k++){fail=S+k;out=NULL;assert(!doa3_file_bin_asset_continue(rd,NULL,&c,&out)&&!out);checks++;}fail=UINT32_MAX;
  c.worker_item+=6;ram[c.worker_item]=2;ram[c.worker_item+1]=(uint8_t)p->character;out=NULL;assert(!doa3_file_bin_asset_continue(rd,NULL,&c,&out));checks++;
  c=bin(p,bank);c.raw_id|=0xbeef0000;put(S+16,c.raw_id);out=NULL;assert(!doa3_file_bin_asset_continue(rd,NULL,&c,&out));checks++;
 }
 /* All original35 UI row/frame rules remain, including legal raw highbits. */
 for(unsigned i=0;i<35;i++)for(unsigned bank=0;bank<4;bank++){setup();const Doa3FileAsset*p=&doa3_file_assets[i],*out=NULL;uint32_t v[]={0x8007f,0xbeef0000|p->asset,D,p->caller,0xbeef0000|p->asset,D,0xabcd0000|bank,0xefab0000|p->character,p->kind,S+(p->kind?92:76),S+(p->kind?88:72)};for(unsigned k=0;k<11;k++)put(S+k*4,v[k]);put(v[9],p->asset);put(v[10],D);put(0x4901ac+(p->descriptor<<6),p->asset);put((p->kind?0x49a8d4:0x49a92c)+bank*4,D);ram[0x487c9e]=1;assert(doa3_file_asset_bind(rd,NULL,S,0xbeef0000|p->asset,D,p->caller,&out)&&out==p);checks++;
  /* Bin source corruption must not change old UI source admission. */
  ram[0x7dd40]^=1;assert(doa3_file_asset_bind(rd,NULL,S,0xbeef0000|p->asset,D,p->caller,&out));checks++;
 }
 setup();assert(!doa3_file_asset_id(261)&&!doa3_file_asset_id(613));checks++;free(ram);printf("BIN and 35 original sprite binding controls PASS %u\n",checks);return 0;}
