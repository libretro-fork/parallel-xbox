/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Frozen original private generic helpers, independent of production headers.
 * Only transitive includes replaced with their exact callback/word primitives.
 * No old tiny planner, pool attestor or source asset data is embedded. */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <limits.h>
typedef bool (*Doa3ReadyFileRead)(void*,uint32_t,void*,unsigned);
typedef bool (*Doa3ReadyPoolRead)(void*,uint32_t,void*,unsigned);
static inline uint32_t doa3_ready_u32(const uint8_t*p)
{return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static inline bool doa3_ready_read(Doa3ReadyFileRead r,void*o,uint32_t a,void*p,unsigned n)
{return n && a<=UINT32_MAX-(n-1) && r(o,a,p,n);}
static inline bool doa3_ready_word(Doa3ReadyFileRead r,void*o,uint32_t a,unsigned n,uint32_t*v)
{uint8_t b[4]={0};if(n>4||!doa3_ready_read(r,o,a,b,n))return false;*v=doa3_ready_u32(b);return true;}
static inline bool doa3_ready_pool_word(Doa3ReadyPoolRead r,void*o,uint32_t a,uint32_t*v)
{uint8_t b[4];if(a>UINT32_MAX-3||!r(o,a,b,4))return false;*v=(uint32_t)b[0]|((uint32_t)b[1]<<8)|((uint32_t)b[2]<<16)|((uint32_t)b[3]<<24);return true;}
#define DOA3_READY_MAP_PROTECTED 128u
#define DOA3_READY_MAP_SEGMENTS 18u
typedef struct {uint32_t cr0,cr3,cr4,eflags,cs_base,cpl,code_bits,ram_bytes;uint64_t epoch;} Doa3ReadyMapCPU;
/* Resolve canonical Xbox ordinary RAM, rejecting RAM devices/ROM/MMIO and
 * physical aliases; host MUST equal ram_host+physical. Query has no map-wait
 * owner and remains stable through commitment under the same boundary. */
typedef bool (*Doa3ReadyMapRAM)(void*,uint32_t,unsigned,bool,uintptr_t*);
typedef struct {uint32_t physical,va;unsigned role;} Doa3ReadyMapProtected;
typedef struct {
 Doa3ReadyMapCPU cpu;Doa3ReadyPoolRead read;Doa3ReadyMapRAM ram;void*opaque;
 uintptr_t ram_host;unsigned count;bool failed;
 Doa3ReadyMapProtected protected_pages[DOA3_READY_MAP_PROTECTED];
} Doa3ReadyMapTracker;
typedef struct {uint32_t physical,bytes;} Doa3ReadyMapOwner;
typedef struct {uintptr_t host;void*owner;uint64_t media_id,snapshot,offset;uint32_t bytes;} Doa3ReadyMapLoan;
typedef struct {uint32_t physical,bytes,source_offset;uintptr_t host;} Doa3ReadyMapSegment;
typedef struct {
 uint64_t epoch;Doa3ReadyMapLoan loan;unsigned count;
 Doa3ReadyMapSegment segments[DOA3_READY_MAP_SEGMENTS];
 Doa3ReadyMapSegment size_store;uint32_t size_value;
} Doa3ReadyMapPlan;
static inline bool doa3_ready_map_overlap(uint64_t a,uint64_t n,uint64_t b,uint64_t z)
{return a<b+z&&b<a+n;}
static inline bool doa3_ready_map_resolve(Doa3ReadyMapTracker*t,uint32_t a,unsigned n,bool write,uintptr_t*h)
{
 uintptr_t host;
 if(t->failed||!n||(uint64_t)a+n>t->cpu.ram_bytes||t->ram_host>UINTPTR_MAX-a||
    t->ram_host+a>UINTPTR_MAX-n||!t->ram(t->opaque,a,n,write,&host)||host!=t->ram_host+a){t->failed=true;return false;}
 *h=host;return true;
}
static inline bool doa3_ready_map_protect(Doa3ReadyMapTracker*t,uint32_t pa,uint32_t va,unsigned role)
{
 pa&=~4095u;va&=~4095u;
 for(unsigned i=0;i<t->count;i++)if(t->protected_pages[i].physical==pa&&t->protected_pages[i].va==va&&t->protected_pages[i].role==role)return true;
 if(t->count==DOA3_READY_MAP_PROTECTED){t->failed=true;return false;}
 t->protected_pages[t->count++]=(Doa3ReadyMapProtected){pa,va,role};return true;
}
static inline bool doa3_ready_map_init(Doa3ReadyMapTracker*t,const Doa3ReadyMapCPU*c,
 Doa3ReadyPoolRead read,Doa3ReadyMapRAM ram,void*opaque,uintptr_t ram_host)
{
 if(t)t->failed=true;
 if(!t||!c||!read||!ram||!ram_host||!c->epoch||(c->cr0&0x80010001)!=0x80010001||
    (c->cr3&~0x18u)!=0xf000||!(c->cr4&16)||(c->cr4&32)||(c->eflags&0x20000)||c->cs_base||c->cpl||c->code_bits!=32||
    (c->ram_bytes!=0x4000000&&c->ram_bytes!=0x8000000)||ram_host>UINTPTR_MAX-c->ram_bytes)return false;
 memset(t,0,sizeof(*t));t->cpu=*c;t->read=read;t->ram=ram;t->opaque=opaque;t->ram_host=ram_host;return true;
}
/* Use these wrappers for ALL source/pool/planner/provenance guest reads before
 * final preflight. Bypassing the tracker makes the proof incomplete. Role1
 * means physical/kernel/table evidence; role2 carries original virtualpage. */
static inline bool doa3_ready_map_physical(void*opaque,uint32_t a,void*out,unsigned n)
{
 Doa3ReadyMapTracker*t=opaque;uint8_t*p=out;
 if(!t||!out||!n||(uint64_t)a+n>t->cpu.ram_bytes){if(t)t->failed=true;return false;}
 while(n){unsigned k=4096-(a&4095);if(k>n)k=n;uintptr_t h;
  if(!doa3_ready_map_resolve(t,a&~4095u,4096,false,&h)||!doa3_ready_map_protect(t,a,0,1)||!t->read(t->opaque,a,p,k)){t->failed=true;return false;}
  a+=k;p+=k;n-=k;
 }return true;
}
static inline bool doa3_ready_map_word(Doa3ReadyMapTracker*t,uint32_t a,uint32_t*v)
{return doa3_ready_pool_word(doa3_ready_map_physical,t,a,v);}
static inline bool doa3_ready_map_translate(Doa3ReadyMapTracker*t,uint32_t va,bool write,uint32_t*pa)
{
 uint32_t d,e;
 if(t->failed||!doa3_ready_map_word(t,(t->cpu.cr3&~4095u)+(va>>22)*4,&d)||!(d&1)||(write&&!(d&2))){t->failed=true;return false;}
 if(d&128){if(d&0x003fe000){t->failed=true;return false;}*pa=(d&0xffc00000)+(va&0x3fffff);}
 else {if(!doa3_ready_map_word(t,(d&~4095u)+((va>>12)&1023)*4,&e)||!(e&1)||(write&&!(e&2))){t->failed=true;return false;}*pa=(e&~4095u)+(va&4095);}
 return true;
}
static inline bool doa3_ready_map_virtual(void*opaque,uint32_t a,void*out,unsigned n)
{
 Doa3ReadyMapTracker*t=opaque;uint8_t*p=out;
 if(!t||!out||!n||a>UINT32_MAX-(n-1)){if(t)t->failed=true;return false;}
 while(n){unsigned k=4096-(a&4095);if(k>n)k=n;uint32_t pa;uintptr_t h;
  if(!doa3_ready_map_translate(t,a,false,&pa)||!doa3_ready_map_resolve(t,pa&~4095u,4096,false,&h)||
     !doa3_ready_map_protect(t,pa,a,2)||!t->read(t->opaque,pa,p,k)){t->failed=true;return false;}
  a+=k;p+=k;n-=k;
 }return true;
}
