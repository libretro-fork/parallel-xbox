/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef READY_MEMORY_HEADER
#define READY_MEMORY_HEADER "../../patches/doa3/xemu-doa3-ready-memory.h"
#endif
#include READY_MEMORY_HEADER
static uint8_t*ram;static uint64_t digest=UINT64_C(14695981039346656037);static unsigned checks,readcalls,ramcalls;
static uint32_t fault=UINT32_MAX,deny=UINT32_MAX,badhost=UINT32_MAX;static bool readonly;
static uintptr_t hostbase=0x10000000;
static void hash(uint64_t v){for(unsigned i=0;i<8;i++){digest=(digest^(uint8_t)v)*UINT64_C(1099511628211);v>>=8;}}
static void put(uint32_t a,uint32_t v){for(unsigned i=0;i<4;i++)ram[a+i]=v>>(i*8);}
static bool read_pa(void*o,uint32_t a,void*out,unsigned n){(void)o;readcalls++;hash(1);hash(a);hash(n);bool ok=(uint64_t)a+n<=0x8000000&&!(a<=fault&&(uint64_t)a+n>fault);hash(ok);if(ok)memcpy(out,ram+a,n);return ok;}
static bool resolve(void*o,uint32_t a,unsigned n,bool w,uintptr_t*h){(void)o;ramcalls++;hash(2);hash(a);hash(n);hash(w);bool ok=(uint64_t)a+n<=0x8000000&&!(a<=deny&&(uint64_t)a+n>deny)&&!(w&&readonly);hash(ok);if(ok)*h=hostbase+a+((a&~4095u)==badhost?4096:0);return ok;}
static Doa3ReadyMapCPU cpu={0x80010031,0xf000,0x10,2,0,0,32,0x8000000,11};
static void init(Doa3ReadyMapTracker*t){assert(doa3_ready_map_init(t,&cpu,read_pa,resolve,NULL,hostbase));}
static void result(Doa3ReadyMapTracker*t,bool ok){hash(ok);hash(t->failed);hash(t->count);for(unsigned i=0;i<t->count;i++){hash(t->protected_pages[i].physical);hash(t->protected_pages[i].va);hash(t->protected_pages[i].role);}checks++;}
static bool has(Doa3ReadyMapTracker*t,uint32_t pa,uint32_t va,unsigned role){for(unsigned i=0;i<t->count;i++)if(t->protected_pages[i].physical==pa&&t->protected_pages[i].va==va&&t->protected_pages[i].role==role)return true;return false;}
int main(void){ram=calloc(1,0x8000000);assert(ram);for(unsigned i=0;i<0x8000000;i++)ram[i]=(uint8_t)(i*17+(i>>12));memset(ram+0xf000,0,4096);put(0xf000,0x83);put(0xf004,0x120003);put(0xf008,0x800083);for(unsigned i=0;i<1024;i++)put(0x120000+i*4,0x400000+i*4096+3);
 Doa3ReadyMapTracker t;uint8_t out[128],saved[128];uint32_t pa=0;bool ok;
 for(unsigned i=0;i<1024;i++){uint32_t a=0x400000+i*4096+4080;init(&t);memset(out,0xa5,sizeof(out));ok=doa3_ready_map_virtual(&t,a,out,32);assert(ok&&has(&t,0xf000,0,1)&&has(&t,0x120000,0,1)&&has(&t,a&~4095u,a&~4095u,2));assert(!memcmp(out,ram+a,32));result(&t,ok);for(unsigned k=0;k<32;k++)hash(out[k]);}
 /* Every PTE dependency/refusal is compared with the actual old helper. */
 for(unsigned i=0;i<1024;i++){uint32_t addr=0x120000+i*4,old=0x400000+i*4096+3;for(unsigned bit=0;bit<2;bit++){put(addr,old^(1u<<bit));init(&t);ok=doa3_ready_map_translate(&t,0x400000+i*4096,true,&pa);assert(!ok&&t.failed);result(&t,ok);put(addr,old);}init(&t);ok=doa3_ready_map_translate(&t,0x400000+i*4096,false,&pa);assert(ok&&pa==0x400000+i*4096);result(&t,ok);hash(pa);}
 /* Noncontiguous/inverse aliases are accurately represented, not silently
  * rejected by a generic tracker which deliberately has no owner policy. */
 for(unsigned i=0;i<1024;i++)put(0x120000+i*4,0x800000+(1023-i)*4096+3);
 init(&t);assert(doa3_ready_map_virtual(&t,0x400ff0,out,32));assert(!memcmp(out,ram+0xbffff0,16)&&!memcmp(out+16,ram+0xbfe000,16));assert(has(&t,0xbff000,0x400000,2)&&has(&t,0xbfe000,0x401000,2));result(&t,true);
 put(0x120004,0xbff003);init(&t);assert(doa3_ready_map_virtual(&t,0x400ff0,out,32));assert(has(&t,0xbff000,0x400000,2)&&has(&t,0xbff000,0x401000,2));result(&t,true);
 for(unsigned i=0;i<1024;i++)put(0x120000+i*4,0x400000+i*4096+3);
 const uint32_t faults[]={0xf004,0x120000,0x120280,0x4a0000,0x4a1000};for(unsigned i=0;i<5;i++){fault=faults[i];init(&t);ok=doa3_ready_map_virtual(&t,i<2?0x400000:(i==4?0x4a1000:0x4a0000),out,32);assert(!ok&&t.failed);result(&t,ok);}fault=UINT32_MAX;
 for(unsigned i=0;i<512;i++){deny=0x400000+i*4096;init(&t);ok=doa3_ready_map_virtual(&t,deny,out,4);assert(!ok&&t.failed);result(&t,ok);deny=UINT32_MAX;badhost=0x400000+i*4096;init(&t);ok=doa3_ready_map_virtual(&t,badhost,out,4);assert(!ok&&t.failed);result(&t,ok);badhost=UINT32_MAX;}
 init(&t);for(unsigned i=0;i<128;i++){assert(doa3_ready_map_physical(&t,0x2000000+i*4096,out,1));assert(t.count==i+1);}assert(!doa3_ready_map_physical(&t,0x2100000,out,1)&&t.failed);result(&t,false);
 init(&t);assert(doa3_ready_map_physical(&t,0x2000000,out,1)&&doa3_ready_map_physical(&t,0x2000000,out,1)&&t.count==1);result(&t,true);
 init(&t);assert(!doa3_ready_map_virtual(&t,UINT32_MAX-1,out,4)&&t.failed);result(&t,false);init(&t);assert(!doa3_ready_map_physical(&t,0x7ffffff,out,2)&&t.failed);result(&t,false);
 /* PSE reserved bits, readonly destination and callback failure; readonly
  * source data remains legal. */
 put(0xf000,0x81);init(&t);assert(doa3_ready_map_virtual(&t,0x10000,out,4));result(&t,true);init(&t);assert(!doa3_ready_map_translate(&t,0x10000,true,&pa));result(&t,false);put(0xf000,0x2083);init(&t);assert(!doa3_ready_map_translate(&t,0x10000,false,&pa));result(&t,false);put(0xf000,0x83);
 readonly=true;init(&t);uintptr_t host;assert(!doa3_ready_map_resolve(&t,0x400000,4,true,&host));result(&t,false);readonly=false;
 Doa3ReadyMapCPU original=cpu;const unsigned masks[]={1,0x10000,0x80000000};for(unsigned i=0;i<3;i++){cpu=original;cpu.cr0^=masks[i];memset(&t,0,sizeof(t));assert(!doa3_ready_map_init(&t,&cpu,read_pa,resolve,NULL,hostbase)&&t.failed);result(&t,false);}cpu=original;cpu.cr3=0x11000;memset(&t,0,sizeof(t));assert(!doa3_ready_map_init(&t,&cpu,read_pa,resolve,NULL,hostbase));result(&t,false);cpu=original;
 for(unsigned n=0;n<6;n++){uint32_t value=0xa5a5a5a5;ok=doa3_ready_word(read_pa,NULL,0x20000,n,&value);assert(ok==(n>=1&&n<=4));if(!ok)assert(value==0xa5a5a5a5);hash(ok);hash(value);checks++;}
 memset(out,0xa5,sizeof(out));memcpy(saved,out,sizeof(out));assert(!doa3_ready_read(read_pa,NULL,UINT32_MAX-1,out,4)&&!memcmp(out,saved,sizeof(out)));checks++;
 printf("checks=%u reads=%u ram=%u digest=%016llx\n",checks,readcalls,ramcalls,(unsigned long long)digest);free(ram);return 0;}
