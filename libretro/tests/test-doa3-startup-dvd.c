/* SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "../../patches/doa3/xemu-doa3-startup-dvd.h"
static unsigned writes,reads,fail_read;
static uint8_t *ram;
static uint32_t u32(const void*p){uint32_t v;memcpy(&v,p,4);return v;}
static bool readmem(void*o,uint32_t a,void*b,unsigned n){(void)o;if(++reads==fail_read)return false;if(a<0x10000||a+n>0xd00000)return false;memcpy(b,ram+a,n);return true;}
static void writemem(void*o,uint32_t a,const void*b,unsigned n){(void)o;writes++;memcpy(ram+a,b,n);}
#ifdef __i386__
static unsigned opens,closes,deletes,mode;
static uint32_t __attribute__((stdcall)) openstub(uint32_t name,uint32_t a,uint32_t b,uint32_t c,uint32_t d,uint32_t e,uint32_t f){(void)name;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return ++opens==1?0x111:mode?0xffffffff:0x222;}
static uint32_t __attribute__((stdcall)) infostub(uint32_t h,uint32_t*p){(void)h;for(unsigned i=0;i<13;i++)p[i]=0x100+i;p[8]=0;p[9]=0x700000;return 1;}
static uint32_t __attribute__((stdcall)) closestub(uint32_t h){(void)h;closes++;return 1;}
static uint32_t __attribute__((stdcall)) diskstub(uint32_t n,uint64_t*a,uint64_t*b,uint64_t*c){(void)n;if(a)*a=0x100000000ULL;if(b)*b=0x100000000ULL;if(c)*c=0x100000000ULL;return 1;}
static int __attribute__((stdcall)) timestub(void*a,void*b){(void)a;(void)b;return 0;}
static int __attribute__((stdcall)) attrstub(uint32_t a,uint32_t b){(void)a;(void)b;return 1;}
static int __attribute__((stdcall)) delstub(uint32_t a){(void)a;deletes++;return 1;}
static void jump(uint32_t a,void*p){ram[a]=0xe9;uint32_t rel=(uintptr_t)p-(a+5);memcpy(ram+a+1,&rel,4);}
#endif
int main(int argc,char**argv){assert(argc==2);FILE*f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);uint8_t*x=malloc(n);assert(fread(x,1,n,f)==(size_t)n);fclose(f);
#ifdef __i386__
 ram=(uint8_t*)mmap((void*)0x10000,0xcf0000,7,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0);assert(ram==(void*)0x10000);ram-=0x10000;
#else
 ram=calloc(1,0xd00000);assert(ram);
#endif
 uint32_t base=u32(x+0x104),count=u32(x+0x11c),table=u32(x+0x120)-base;for(unsigned i=0;i<count;i++){uint8_t*s=x+table+56*i;uint32_t va=u32(s+4),raw=u32(s+12),size=u32(s+16);assert(va+size<0xd00000);memcpy(ram+va,x+raw,size);}free(x);
 Doa3StartupPlan p;*(uint32_t*)(ram+0x5e5688)=1;assert(!doa3_startup_plan(readmem,0,true,&p));*(uint32_t*)(ram+0x5e5688)=0;assert(doa3_startup_plan(readmem,0,false,&p)&&!p.count);reads=0;assert(doa3_startup_plan(readmem,0,true,&p)&&p.count==5);unsigned total=reads;
 for(unsigned i=1;i<=total;i++){reads=0;fail_read=i;writes=0;assert(!doa3_startup_apply(readmem,writemem,0,true)&&!writes);}fail_read=0;
 for(unsigned i=0;i<sizeof(doa3_startup_sources)/sizeof(doa3_startup_sources[0]);i++){for(unsigned j=0;j<doa3_startup_sources[i].size;j++){uint32_t a=doa3_startup_sources[i].address+j;ram[a]^=1;writes=0;assert(!doa3_startup_apply(readmem,writemem,0,true)&&!writes);ram[a]^=1;}}
 assert(doa3_startup_apply(readmem,writemem,0,true));assert(doa3_startup_plan(readmem,0,true,&p)&&!p.count);assert(doa3_startup_plan(readmem,0,false,&p)&&!p.count);ram[0x9c925]^=1;writes=0;assert(!doa3_startup_apply(readmem,writemem,0,true)&&!writes);ram[0x9c925]^=1;
 for(unsigned i=0;i<4;i++){memcpy(ram+doa3_startup_sites[i].address,doa3_startup_sites[i].original,doa3_startup_sites[i].size);}
 assert(doa3_startup_plan(readmem,0,true,&p)&&p.count==4);assert(doa3_startup_apply(readmem,writemem,0,true));
#ifdef __i386__
 jump(0x1631c0,openstub);jump(0x162f85,infostub);jump(0x162caa,closestub);jump(0x163747,diskstub);jump(0x1644e8,timestub);jump(0x164dd7,attrstub);jump(0x164e7d,delstub);
 for(mode=0;mode<2;mode++){opens=closes=deletes=0;*(uint32_t*)(ram+0x5e56a0)=0xdeadbeef;((void(*)(void))0x9d940)();assert(opens==2&&closes==(mode?1u:2u)&&!deletes);assert(!*(uint32_t*)(ram+0x5e56a0));assert(*(uint32_t*)(ram+0x5e56a4)==0x107);assert(*(uint32_t*)(ram+0x5e5698)==0x101);assert(!*(uint32_t*)(ram+0x5e5688));}
 puts("PASS actual i386 startup metadata, missing/present cache, no deletes/worker");
#else
 free(ram);
#endif
 printf("PASS startup plan/off/owned/mixed/source/read refusals (%u read faults)\n",total);return 0;}
