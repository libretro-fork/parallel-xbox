/* Asset-free namespace/cache/device transport from the qualified fixture.
 * Only immutable source-byte transport is substituted; all shared algorithms
 * in xemu-doa3-ready-source-common.h execute unchanged. No tiny-XPR planner. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
static inline bool fixture_guards(void*,void*);
#define DOA3_READY_SOURCE_GUARDS(r,o) fixture_guards((void*)(uintptr_t)1,o)
#include "../../patches/doa3/xemu-doa3-ready-source-common.h"
typedef struct Page{uint32_t a;uint8_t b[4096];}Page;
typedef struct F{Page p[32];unsigned n,calls,fail;bool guards;}F;
static inline bool fixture_guards(void*r,void*o){(void)r;return ((F*)o)->guards;}
static uint8_t* mem(F*f,uint32_t a){uint32_t p=a&~4095u;for(unsigned i=0;i<f->n;i++)if(f->p[i].a==p)return f->p[i].b+(a&4095);assert(f->n<32);f->p[f->n].a=p;return f->p[f->n++].b+(a&4095);}
static void put(F*f,uint32_t a,const void*p,unsigned n){for(unsigned i=0;i<n;i++)*mem(f,a+i)=((const uint8_t*)p)[i];}
static void w(F*f,uint32_t a,uint32_t v){uint8_t b[4]={(uint8_t)v,(uint8_t)(v>>8),(uint8_t)(v>>16),(uint8_t)(v>>24)};put(f,a,b,4);}
static void h(F*f,uint32_t a,unsigned v){uint8_t b[2]={(uint8_t)v,(uint8_t)(v>>8)};put(f,a,b,2);}
static bool rd(void*o,uint32_t a,void*out,unsigned n){F*f=o;if(++f->calls==f->fail)return false;assert(n<=256);for(unsigned j=0;j<n;j++){bool ok=false;for(unsigned i=0;i<f->n;i++)if(((a+j)&~4095u)==f->p[i].a){((uint8_t*)out)[j]=f->p[i].b[(a+j)&4095];ok=true;break;}if(!ok)return false;}return true;}
static void node(F*f,uint32_t dir,const char*n,uint32_t b,uint32_t type){uint32_t p=b-32;w(f,dir+4*drsh(n,(unsigned)strlen(n)),p);h(f,p+8,(unsigned)strlen(n));w(f,p+12,p+64);put(f,p+64,n,(unsigned)strlen(n));w(f,b-8,type);}
static void setup(F*f){memset(f,0,sizeof(*f));f->guards=true;
 put(f,0xb24fe0,"WX",3);w(f,0xb25260,0x3bef68);put(f,0xb25264,"WX",3);w(f,0x3befc8,0);
 w(f,0xb25610,0x16d190);w(f,0xc057c0,1);w(f,0xc057d8,0x110000);put(f,0x110000,"d:",3);w(f,0xc057e4,1);w(f,0xc057e8,0x111000);w(f,0x11100c,0x111100);put(f,0x111100,"\\loadfile.afs",14);w(f,0x111008,0x111000);
 w(f,0x8003abac,0x120000);w(f,0x8003abb0,0x121000);
 node(f,0x120000,"D:",0x122020,0x80010d54);w(f,0x122020,0x125020);h(f,0x122024,14);h(f,0x122026,14);w(f,0x122028,0x126000);put(f,0x126000,"\\Device\\CdRom0",14);
 node(f,0x121000,"Device",0x123020,0x80010d38);node(f,0x123020,"CdRom0",0x125020,0x80010a44);h(f,0x125020,3);w(f,0x12502c,0x127000);w(f,0x8003ac0c,0x125020);
 w(f,0xc07644,0x130000);w(f,0x130008,1102);w(f,0x13000c,1102);put(f,0x130010,"d:\\loadfile.afs",16);h(f,0x130114,256);h(f,0x130116,7140);h(f,0x130116+89*2,34);h(f,0x130116+90*2,22098);h(f,0x130116+295*2,4);
}
