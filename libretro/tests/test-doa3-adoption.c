/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../xemu-xbe.h"
#if defined(DOA3_MODE4_UNCANONICAL_NEGATIVE) || defined(DOA3_PERIOD_UNCANONICAL_NEGATIVE)
#include "../../patches/doa3/xemu-doa3-fps.h"
#endif
#ifdef DOA3_MODE4_UNCANONICAL_NEGATIVE
static void fixture_old_mode4_canonical(uint32_t a,uint8_t*b,unsigned n)
{(void)a;(void)b;(void)n;}
#define doa3_mode4_canonical fixture_old_mode4_canonical
#endif
#ifdef DOA3_PERIOD_UNCANONICAL_NEGATIVE
static void fixture_old_period_canonical(uint32_t a,uint8_t*b,unsigned n)
{(void)a;(void)b;(void)n;}
#define doa3_camera_period_canonical fixture_old_period_canonical
#endif
#ifdef DOA3_CLOTH_UNCANONICAL_NEGATIVE
#include "../../patches/doa3/xemu-doa3-fps.h"
#include "../../patches/doa3/xemu-doa3-cloth-tick.h"
static void fixture_old_cloth_canonical(uint32_t a,uint8_t*b,unsigned n)
{(void)a;(void)b;(void)n;}
#define doa3_cloth_tick_canonical fixture_old_cloth_canonical
#endif
#include "../../patches/doa3/xemu-doa3-adoption.h"
#ifdef DOA3_CLOTH_UNCANONICAL_NEGATIVE
#undef doa3_cloth_tick_canonical
#endif
#ifdef DOA3_MODE4_UNCANONICAL_NEGATIVE
#undef doa3_mode4_canonical
#endif
#ifdef DOA3_PERIOD_UNCANONICAL_NEGATIVE
#undef doa3_camera_period_canonical
#endif
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define ctz64 __builtin_ctzll
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define g_assert assert
typedef uint64_t hwaddr;
typedef int MemTxResult;
typedef struct MemoryRegion {
    unsigned flags;
} MemoryRegion;
static MemoryRegion region;
static unsigned char *ram;
static size_t length;
static bool virtual_pages, doa3_fps_validated;
static unsigned translates, fail_map, alias_map, bad_flags, stores, dirty,
    conversions, invalidations;
static int address_space_memory;
static hwaddr first_offset, alias_shift;
static uint32_t fail_read = UINT32_MAX;
static uint32_t load32(uint32_t a)
{
    assert(a + 4 <= length);
    return ram[a] | (uint32_t)ram[a + 1] << 8 | (uint32_t)ram[a + 2] << 16 |
           (uint32_t)ram[a + 3] << 24;
}
static int virt_to_phys(uint32_t a, hwaddr *p)
{
    if (!virtual_pages) {
        *p = a;
        return a >= length;
    }
    uint32_t pde = load32(0xf000 + (a >> 22) * 4);
    if (!(pde & 1))
        return -1;
    if (pde & 128) {
        *p = (pde & 0xffc00000) | (a & 0x3fffff);
        return *p >= length;
    }
    uint32_t pte = load32((pde & 0xfffff000) + ((a >> 12) & 1023) * 4);
    if (!(pte & 1))
        return -1;
    *p = (pte & 0xfffff000) | (a & 4095);
    return *p >= length;
}
static unsigned fixture_read_calls, lookup_last_checks, lookup_linear_checks;
static bool doa3_cloth_guest_read(void *o, uint32_t a, void *d, unsigned n)
{
    (void)o;
    fixture_read_calls++;
    if ((uint64_t)a + n > UINT64_C(0x100000000))
        return false;
    for (unsigned i = 0; i < n; i++) {
        hwaddr p;
        if (a + i == fail_read || virt_to_phys(a + i, &p))
            return false;
        ((uint8_t *)d)[i] = ram[p];
    }
    return true;
}
static MemoryRegion *address_space_translate(void *as, hwaddr p, hwaddr *o,
                                             hwaddr *n, bool write, int attrs)
{
    (void)as;
    (void)write;
    (void)attrs;
    translates++;
    region.flags = translates == fail_map ? bad_flags : 0;
    if (translates == fail_map && !bad_flags)
        *n = 0;
    if (translates == 1)
        first_offset = p;
    *o = translates == alias_map ? first_offset + alias_shift : p;
    return &region;
}
static bool memory_region_is_ram(MemoryRegion *m)
{
    return (!(m->flags & 1)) && !(m->flags & 4);
}
static bool memory_region_is_rom(MemoryRegion *m)
{
    return m->flags & 2;
}

static void *memory_region_get_ram_ptr(MemoryRegion *m)
{
    (void)m;
    return ram;
}
static void memory_region_set_dirty(MemoryRegion *m, hwaddr o, unsigned n)
{
    (void)m;
    (void)o;
    (void)n;
    dirty++;
}
static MemTxResult address_space_write(void *as, hwaddr p, int attrs,
                                       const void *d, unsigned n)
{
    (void)as;
    (void)attrs;
    assert(p + n <= length);
    memcpy(ram + p, d, n);
    stores++;
    return MEMTX_OK;
}
void xemu_doa3_fps_invalidate(void)
{
    doa3_fps_validated = false;
    invalidations++;
}
#define DOA3_WAVE_PAGES 21
/* Same lend layout as xemu-xbe.c, with conversion observed by the fixture. */
typedef struct Doa3WavePage {
    uint8_t *host;
    MemoryRegion *region;
    hwaddr offset;
    uint32_t address;
    unsigned length;
} Doa3WavePage;
typedef struct Doa3WaveMemory {
    Doa3WavePage page[DOA3_WAVE_PAGES];
    unsigned pages, points;
    uint32_t base;
} Doa3WaveMemory;
static uint8_t *doa3_wave_pointer(Doa3WaveMemory *m, unsigned i)
{
    uint32_t a = m->base + i * 48 + 4;
    unsigned j = a / 4096 - m->base / 4096;
    assert(j < m->pages);
    assert(a >= m->page[j].address &&
           a + 4 <= m->page[j].address + m->page[j].length);
    return m->page[j].host + a - m->page[j].address;
}
static void doa3_wave_convert(Doa3WaveMemory *m, unsigned from, unsigned to)
{
    if (!m->pages)
        return;
    conversions++;
    for (unsigned i = 0; i < m->points; i++) {
        float v;
        uint8_t *p = doa3_wave_pointer(m, i);
        memcpy(&v, p, 4);
        v = doa3_wave_velocity(v, from, to);
        memcpy(p, &v, 4);
    }
    for (unsigned i = 0; i < m->pages; i++)
        memory_region_set_dirty(m->page[i].region, m->page[i].offset,
                                m->page[i].length);
}
#define DOA3_ADOPTION_LOOKUP_WORK(last) ((last) ? lookup_last_checks++ : lookup_linear_checks++)
#include "../../patches/doa3/xemu-doa3-adoption.inc"
static void counters(void)
{
    translates = fail_map = alias_map = bad_flags = stores = dirty =
        conversions = invalidations = 0;
    fail_read = UINT32_MAX;
    alias_shift = 0;
    doa3_answer.valid = false; /* what follows is about a whole probe */
    doa3_answer.rest = 0;
}
/* Nothing moved */
static bool doa3_answer_same(void)
{
    Doa3AnswerMoved moved;
    return doa3_answer_compare(&moved) && !moved.byte[0];
}
/* The kept answer: it stands for as long as every byte that was read is what
 * it was, where it was, or is one of the sets of changes a whole probe found
 * clean; and for no longer. */
static void answer_controls(void)
{
 static const struct {uint32_t at;unsigned n;} rd[]={{0x500ffe,4},{0x500010,1},{0x500012,2},{0x50003c,9},{0x50003f,1},{0x500100,300},{0x501000,64},{0x600000,4096},{0x700fff,1},{0x85cea0,32}};
 Doa3AdoptionReadContext r={.seen=doa3_answer_seen};uint8_t b[4096];static uint8_t is[0x1000000];
 memset(doa3_answer_seen,0xff,sizeof doa3_answer_seen); /* a last one's marks do not stay */
 counters();for(unsigned i=0;i<length;i++)ram[i]=(uint8_t)(i*7+(i>>12));
 for(unsigned i=0;i<sizeof rd/sizeof rd[0];i++){assert(doa3_adoption_guest_read(&r,rd[i].at,b,rd[i].n));memset(is+rd[i].at,1,rd[i].n);}
 doa3_answer_keep(&r,120,120,true);assert(doa3_answer.valid&&doa3_answer.pages==5&&doa3_answer_same());
 unsigned fell=0,read=0;
 for(uint32_t a=0x4ff000;a<0x702000;a++){
  if(a==0x503000)a=0x5ff000;
  if(a==0x602000)a=0x6ff000;
  read+=is[a];ram[a]^=0x10;bool holds=doa3_answer_same();ram[a]^=0x10;fell+=!holds;assert(holds==!is[a]);
 }
 assert(read==fell&&doa3_answer_same());
 /* What moved, told exactly: as many as are kept track of and no more, the
  * same place with another value being another change, each known only once
  * it has been learnt */
 static const uint32_t mv[]={0x500012,0x500040,0x500100,0x50022b,0x500ffe,0x501000,0x600000,0x600fff,0x700fff};
 for(unsigned n=1;n<=9;n++){
  Doa3AnswerMoved moved,other;
  for(unsigned i=0;i<n;i++)ram[mv[i]]^=0x40;
  assert(doa3_answer_compare(&moved)==(n<=DOA3_ANSWER_MOVED));
  if(n<=DOA3_ANSWER_MOVED){
   for(unsigned i=0;i<DOA3_ANSWER_MOVED;i++)assert(i<n?(uint8_t)moved.byte[i]==ram[mv[i]]&&moved.byte[i]>>8:!moved.byte[i]);
   assert(!doa3_answer_known(&moved)&&doa3_answer_learn(&r,120,120,true,&moved)&&doa3_answer_known(&moved));
   ram[mv[n-1]]^=1;assert(doa3_answer_compare(&other)&&!doa3_answer_known(&other));ram[mv[n-1]]^=1;
   assert(doa3_answer_compare(&other)&&doa3_answer_known(&other));
  }
  for(unsigned i=0;i<n;i++)ram[mv[i]]^=0x40;
 }
 /* not for another setting, and not from a probe that read a byte more: in
  * a page there is, or in one there is not */
 {
  Doa3AnswerMoved moved;static uint64_t more[DOA3_ADOPTION_READ_PAGES][DOA3_ADOPTION_PAGE_WORDS];
  ram[0x500010]^=2;assert(doa3_answer_compare(&moved)&&moved.byte[0]&&!moved.byte[1]);
  assert(!doa3_answer_learn(&r,60,120,true,&moved)&&!doa3_answer_learn(&r,120,60,true,&moved)&&!doa3_answer_learn(&r,120,120,false,&moved));
  Doa3AdoptionReadContext q={.seen=more};
  assert(doa3_adoption_guest_read(&q,0x700fff,b,1)&&doa3_adoption_guest_read(&q,0x500010,b,1));
  assert(doa3_answer_learn(&q,120,120,true,&moved)&&doa3_answer_known(&moved)); /* fewer bytes, in another order */
  memset(doa3_answer.known,0,sizeof doa3_answer.known);
  assert(doa3_adoption_guest_read(&q,0x500011,b,1)&&!doa3_answer_learn(&q,120,120,true,&moved));
  memset(&q,0,sizeof q);q.seen=more;assert(doa3_adoption_guest_read(&q,0x503000,b,1)&&!doa3_answer_learn(&q,120,120,true,&moved));
  assert(!doa3_answer_known(&moved));ram[0x500010]^=2;
 }
 assert(doa3_answer_same());
 /* the round timer's subtick may be anything below the rate, its neighbours
  * and the same byte from the rate up may not */
 {
  Doa3AnswerMoved moved;uint8_t *tick=ram+DOA3_ANSWER_SUBTICK,was=*tick;
  assert(doa3_answer.subtick);
  doa3_answer.bytes[doa3_answer.subtick-1]=120;*tick=5;assert(doa3_answer_compare(&moved)&&moved.byte[0]);*tick=was;
  doa3_answer.bytes[doa3_answer.subtick-1]=119;
  for(unsigned v=0;v<256;v++){*tick=v;assert(doa3_answer_compare(&moved)&&(moved.byte[0]==0)==(v<120)&&!moved.byte[1]);}
  *tick=7;
  for(int d=-1;d<=1;d+=2){tick[d]^=1;assert(doa3_answer_compare(&moved)&&moved.byte[0]&&!moved.byte[1]);tick[d]^=1;}
  doa3_answer.effective_fps=0;assert(doa3_answer_compare(&moved)&&moved.byte[0]);doa3_answer.effective_fps=120;
  *tick=was;doa3_answer.bytes[doa3_answer.subtick-1]=was;
 }
 /* another place, no RAM any more, a short page */
 counters();doa3_answer.valid=true;alias_map=2;alias_shift=64;assert(!doa3_answer_same());
 for(unsigned flags=0;flags<=4;flags=flags?flags*2:1){counters();fail_map=3;bad_flags=flags;assert(!doa3_answer_same());}
 /* more than there is room for is not kept */
 counters();memset(&r,0,sizeof r);r.seen=doa3_answer_seen;
 for(unsigned i=0;i<=DOA3_ANSWER_RANGES;i++)assert(doa3_adoption_guest_read(&r,0x100000+i*8,b,1));
 doa3_answer_keep(&r,120,120,true);assert(!doa3_answer.valid);
 counters();memset(&r,0,sizeof r);r.seen=doa3_answer_seen;
 for(unsigned i=0;i<=DOA3_ANSWER_BYTES/4096;i++)assert(doa3_adoption_guest_read(&r,0x100000+i*4096,b,4096));
 doa3_answer_keep(&r,120,120,true);assert(!doa3_answer.valid);
 counters();memset(ram,0,length);
 printf("PASS kept answer: %u of %u read bytes end it, none of their neighbours\n",fell,read);
}
static void put_code(uint32_t at,const uint8_t *from,unsigned n){if(from)memcpy(ram+at,from,n);else memset(ram+at,0x90,n);}
static void put_long(uint32_t at,uint32_t v){for(unsigned i=0;i<4;i++)ram[at+i]=v>>(8*i);}
/* The countdown of the ready call and of the KO: it has moved when its side
 * has, whichever of its bytes did, and what else moved is told beside it. */
static void answer_countdown(void)
{
 static const uint32_t v[]={0x80000000,0xffffffff,0,1,2,119,120,121,143,144,145,255,256,269,270,271,359,360,361,0x10000,0x7fffffff};
 static const uint8_t side[]={0,0,0,1,1,1,1,1,1,1,2,2,2,2,2,3,3,3,4,4,4};
 enum {N=sizeof v/sizeof v[0],AT=DOA3_ANSWER_COUNTDOWN};
 _Static_assert(N==sizeof side,"a side for each");
 uint8_t b[64];Doa3AnswerMoved moved;
 for(unsigned kept=0;kept<N;kept++){
  Doa3AdoptionReadContext r={.seen=doa3_answer_seen};
  counters();put_long(AT,v[kept]);put_long(AT-4,20);put_long(AT+4,7);
  assert(doa3_adoption_guest_read(&r,AT-4,b,12));doa3_answer_keep(&r,120,120,true);
  assert(doa3_answer.valid&&doa3_answer.countdown==5&&doa3_answer_side(ram+AT)==side[kept]);
  for(unsigned now=0;now<N;now++)for(unsigned more=0;more<4;more++){
   unsigned n=0;put_long(AT,v[now]);ram[AT-1]^=more&1;ram[AT+4]^=more>>1;
   assert(doa3_answer_compare(&moved));
   if(more&1){assert(moved.byte[n]==(4u<<8|1));n++;}
   if(side[now]!=side[kept]){assert(moved.byte[n]==(5u<<8|side[now]));n++;}
   if(more>>1){assert(moved.byte[n]==(9u<<8|6));n++;}
   assert(!moved.byte[n]);ram[AT-1]^=more&1;ram[AT+4]^=more>>1;
  }
 }
 /* read in part it is like any other byte */
 for(unsigned part=0;part<2;part++){
  Doa3AdoptionReadContext r={.seen=doa3_answer_seen};
  counters();put_long(AT,100);assert(doa3_adoption_guest_read(&r,part?AT-2:AT+1,b,part?5:3));
  doa3_answer_keep(&r,120,120,true);assert(doa3_answer.valid&&!doa3_answer.countdown);
  ram[AT+1]^=1;assert(doa3_answer_compare(&moved)&&moved.byte[0]&&!moved.byte[1]);ram[AT+1]^=1;
 }
 counters();memset(ram,0,length);
 puts("PASS kept answer: a countdown moves when its side does");
}
/* The sides are the ones the two plans ask about: where any value of a side
 * gives a plan that writes nothing, every value of that side does. */
static void countdown_sides(void)
{
 static const uint32_t kinds[]={0,3,4,5,6,19,20,21},elapsed[]={0,1,24,30,45,60,120,121};
 static const unsigned rates[]={0,60,90,120};
 /* (every value they compare with or multiply up to, and those beside it) */
 static const uint32_t left[]={0,1,2,3,20,23,24,25,30,36,45,48,59,60,61,66,67,68,89,90,91,119,120,121,143,144,145,146,200,269,270,271,272,300,359,360,361,362,0x10000,0x7fffffff,0x80000000,0xffffff00,0xffffffff};
 unsigned long clean=0,told=0;
 memset(ram,0,length);
 put_long(0x1ed6e4,0x3f400000);put_long(0x1ed598,0x3e000000);put_long(0x1ed518,0x3ecccccd);
 put_long(0x53404,0x52e39);put_long(0x53464,0x531e5);put_long(0x53444,0x52fa5);put_long(0x534a4,0x533b2);
 for(unsigned form=0;form<8;form++){
  bool ready=form&1,ko=form>>1&1,helpers=form>>2&1,is=false,own=false,have=false;
  for(unsigned i=0;i<sizeof doa3_ko_sites/sizeof doa3_ko_sites[0];i++)
   put_code(doa3_ko_sites[i].address,ko?doa3_ko_sites[i].owned:doa3_ko_sites[i].native,doa3_ko_sites[i].size);
  for(unsigned i=0;i<sizeof doa3_ko_helpers/sizeof doa3_ko_helpers[0];i++){
   ram[doa3_ko_helpers[i].address-1]=0xc3;put_code(doa3_ko_helpers[i].address,helpers?doa3_ko_helpers[i].bytes:NULL,doa3_ko_helpers[i].size);}
  for(unsigned i=0;i<sizeof doa3_ready_sites/sizeof doa3_ready_sites[0];i++)
   put_code(doa3_ready_sites[i].address,ready?doa3_ready_sites[i].owned:doa3_ready_sites[i].native,doa3_ready_sites[i].size);
  for(unsigned i=0;i<sizeof doa3_ready_helpers/sizeof doa3_ready_helpers[0];i++){
   ram[doa3_ready_helpers[i].address-1]=0xc3;put_code(doa3_ready_helpers[i].address,ready?doa3_ready_helpers[i].bytes:NULL,doa3_ready_helpers[i].size);}
  if(ready)put_code(0x533c3,doa3_ready_store,5);
  assert(doa3_ready_profile(doa3_cloth_guest_read,NULL,&is)&&is==ready);
  if(!doa3_ko_profile(doa3_cloth_guest_read,NULL,&own,&have))continue; /* (no such form) */
  for(unsigned k=0;k<sizeof kinds/sizeof kinds[0];k++)for(unsigned e=0;e<sizeof elapsed/sizeof elapsed[0];e++)
  for(unsigned scene=0;scene<16;scene++)for(unsigned f=0;f<5;f++){
   /* f 4: the ready call's plan, to be installed and not */
   signed char says[5];memset(says,-1,sizeof says);
   put_long(0x4917c8,kinds[k]);put_long(0x4917d0,elapsed[e]);
   ram[0x480b70]=scene&1;put_long(0x4a0474,1+(scene>>1&3));ram[0x4705c2]=scene>>3?5:20;
   if(f==4&&scene>1)continue;
   for(unsigned n=0;n<sizeof left/sizeof left[0];n++){
    put_long(DOA3_ANSWER_COUNTDOWN,left[n]);
    bool none;
    if(f<4){Doa3KoPlan p;none=doa3_ko_plan(doa3_cloth_guest_read,NULL,rates[f],&p)&&!p.count;}
    else{Doa3ReadyPlan p;none=doa3_ready_plan(doa3_cloth_guest_read,NULL,scene,&p)&&!p.count;}
    signed char *was=&says[doa3_answer_side(ram+DOA3_ANSWER_COUNTDOWN)];
    assert(*was<0||*was==none);*was=none;clean+=none;told++;
   }
  }
 }
 assert(clean&&clean<told);memset(ram,0,length);counters();
 printf("PASS countdown: %lu of %lu plans write nothing, as their side says\n",clean,told);
}
/* On the game's own RAM: with a byte changed that the probe read, the probe
 * says what a probe with no answer kept says; without, it reads nothing anew. */
static void answer_actual(void)
{
 unsigned effective,bare,changed=0;
 counters();XemuDoa3AdoptionStatus was=xemu_doa3_probe_adoption(120,&effective);
 if(was!=XEMU_DOA3_ADOPTION_CLEAN){printf("PASS kept answer: the capture is not a clean one\n");return;}
 assert(doa3_answer.valid&&!doa3_answer.used);
 assert(xemu_doa3_probe_adoption(120,&bare)==was&&bare==effective&&doa3_answer.used);
 unsigned ranges=doa3_answer.page[doa3_answer.pages-1].ranges;
 for(unsigned n=0;n<ranges;n+=7){
  counters();assert(xemu_doa3_probe_adoption(120,&effective)==XEMU_DOA3_ADOPTION_CLEAN&&doa3_answer.valid);
  unsigned page=0;while(doa3_answer.page[page].ranges<=n)page++;
  uint8_t *at=(uint8_t*)doa3_answer.page[page].host+doa3_answer.range[n].at;
  *at^=1u<<(n%8);
  XemuDoa3AdoptionStatus kept=xemu_doa3_probe_adoption(120,&effective);
  counters();XemuDoa3AdoptionStatus fresh=xemu_doa3_probe_adoption(120,&bare);
  *at^=1u<<(n%8);
  assert(kept==fresh&&(kept==XEMU_DOA3_ADOPTION_REFUSED||effective==bare));changed+=fresh!=was;
 }
 /* The countdown at every value it is asked about, for each kind that has one
  * and the capture's own, one after the other as a game counts: what is kept
  * and learnt on the way says what a probe with none kept says */
 {
  static const uint32_t kinds[]={0,4,20,5};uint8_t *at=NULL;unsigned whole=0,all=0;
  counters();assert(xemu_doa3_probe_adoption(120,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
  for(unsigned i=0;i<doa3_answer.pages;i++)if(doa3_answer.page[i].guest==(DOA3_ANSWER_COUNTDOWN&~0xfffu))at=(uint8_t*)doa3_answer.page[i].host+(DOA3_ANSWER_COUNTDOWN&0xfff);
  assert(at);
  uint8_t own[8];memcpy(own,at-4,8);
  for(unsigned k=0;k<4;k++){
   if(k)put_long(at-4-ram,kinds[k]);
   for(int v=364;v>=-2;v-=v>146||v<3?1:7){
    put_long(at-ram,v);
    unsigned before=translates;
    XemuDoa3AdoptionStatus kept=xemu_doa3_probe_adoption(120,&effective);
    whole+=translates-before>doa3_answer.pages;all++;
    static __typeof__(doa3_answer) held;memcpy(&held,&doa3_answer,sizeof held);
    counters();XemuDoa3AdoptionStatus fresh=xemu_doa3_probe_adoption(120,&bare);
    memcpy(&doa3_answer,&held,sizeof held);
    assert(kept==fresh&&(kept==XEMU_DOA3_ADOPTION_REFUSED||effective==bare));
   }
  }
  memcpy(at-4,own,8);
  printf("PASS countdown on the capture: %u of %u ticks took a whole probe\n",whole,all);
 }
 /* The round timer's subtick: every value it can have, with and without other
  * bytes moved, against a probe with none kept */
 {
  counters();assert(xemu_doa3_probe_adoption(120,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
  unsigned own=effective,free_values=0;assert(doa3_answer.subtick);
  uint8_t *tick=ram+0,*other;
  for(unsigned i=0;i<doa3_answer.pages;i++)if(doa3_answer.page[i].guest==(DOA3_ANSWER_SUBTICK&~0xfffu))tick=(uint8_t*)doa3_answer.page[i].host+(DOA3_ANSWER_SUBTICK&0xfff);
  assert(tick!=ram);
  uint8_t before=*tick;
  for(unsigned n=0;n<8;n++){
   unsigned k=n*(ranges/8),page=0;while(doa3_answer.page[page].ranges<=k)page++;
   other=(uint8_t*)doa3_answer.page[page].host+doa3_answer.range[k].at;
   if(other==tick)continue;
   if(n)*other^=1;
   for(unsigned v=0;v<256;v++){
    *tick=v;doa3_answer.used=false;doa3_answer.rest=0;
    XemuDoa3AdoptionStatus kept=xemu_doa3_probe_adoption(120,&effective);
    if(!n){free_values+=doa3_answer.used;assert(doa3_answer.used==(v<own));}
    static __typeof__(doa3_answer) saved;saved=doa3_answer;
    counters();XemuDoa3AdoptionStatus fresh=xemu_doa3_probe_adoption(120,&bare);doa3_answer=saved;
    assert(kept==fresh&&(kept==XEMU_DOA3_ADOPTION_REFUSED||effective==bare));
   }
   if(n)*other^=1;
   *tick=before;
  }
  assert(free_values==own);
  printf("PASS kept answer over the round timer: %u of 256 values are the kept one's, none that is not\n",free_values);
 }
 /* As a game runs: bytes move again and again, all the while with the answers
  * learnt so far. Each says what a probe with none kept would, and what is
  * learnt is used. */
 unsigned hits=0,whole=0;uint32_t seed=1;
 counters();assert(xemu_doa3_probe_adoption(120,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 for(unsigned n=0;n<600;n++){
  uint8_t *at[3];uint8_t old[3];unsigned count=1+n%3;
  for(unsigned i=0;i<count;i++){
   seed=seed*1103515245u+12345;unsigned k=(seed>>16)%8*(ranges/8),page=0;
   while(doa3_answer.page[page].ranges<=k)page++;
   at[i]=(uint8_t*)doa3_answer.page[page].host+doa3_answer.range[k].at;old[i]=*at[i];*at[i]^=1;
  }
  doa3_answer.used=false;
  XemuDoa3AdoptionStatus kept=xemu_doa3_probe_adoption(120,&effective);
  hits+=doa3_answer.used;whole+=!doa3_answer.used;
  static __typeof__(doa3_answer) saved;saved=doa3_answer;
  counters();XemuDoa3AdoptionStatus fresh=xemu_doa3_probe_adoption(120,&bare);doa3_answer=saved;
  for(unsigned i=count;i--;)*at[i]=old[i];
  assert(kept==fresh&&(kept==XEMU_DOA3_ADOPTION_REFUSED||effective==bare));
 }
 assert(hits>20&&whole>20);
 printf("PASS kept answer as bytes move: 600 states, %u of them learnt before, each as a probe with none kept\n",hits);
 counters();
 printf("PASS kept answer on the capture: %u ranges, %u changes tried ended the clean state, none was missed\n",ranges,changed);
}
static void read_lookup_controls(void)
{
 Doa3AdoptionReadContext r={0};uint8_t b[2]={0}; counters();ram[0x500000]=0x11;assert(doa3_adoption_guest_read(&r,0x500000,b,1)&&b[0]==0x11);
 unsigned maps=translates;ram[0x500000]=0x22;
 assert(doa3_adoption_guest_read(&r,0x500000,b,1)&&b[0]==0x22&&translates==maps);
 /* one refusal is the pass's */
 fail_map=translates+1;assert(!doa3_adoption_guest_read(&r,0x501000,b,1)&&r.failed);
 assert(!doa3_adoption_guest_read(&r,0x500001,b,1));
 counters();memset(&r,0,sizeof(r));ram[0x600000]=0x33;
 assert(doa3_adoption_guest_read(&r,0x500000,b,1)&&doa3_adoption_guest_read(&r,0x600000,b,1));
 assert(r.count==2&&r.last==1&&doa3_adoption_guest_read(&r,0x500000,b,1)&&r.last==0);
 /* An invalid hint must fall back to the original bounded search. */
 r.last=UINT32_MAX;assert(doa3_adoption_guest_read(&r,0x600000,b,1)&&r.last==1&&b[0]==0x33);
 alias_map=translates+1;alias_shift=64;
 assert(!doa3_adoption_guest_read(&r,0x700000,b,1)&&r.failed);
 for(unsigned flags=0;flags<=4;flags=flags?flags*2:1){
  counters();memset(&r,0,sizeof(r));assert(doa3_adoption_guest_read(&r,0x500000,b,1));
  assert(doa3_adoption_guest_read(&r,0x500001,b,1));fail_map=2;bad_flags=flags;
  assert(!doa3_adoption_guest_read(&r,0x600000,b,1)&&r.failed);
 }
 counters();memset(&r,0,sizeof(r));ram[0x500fff]=0x44;ram[0x501000]=0x55;
 assert(doa3_adoption_guest_read(&r,0x500fff,b,2)&&b[0]==0x44&&b[1]==0x55&&r.count==2);
 maps=translates;ram[0x501000]=0x66;
 assert(doa3_adoption_guest_read(&r,0x500fff,b,2)&&b[1]==0x66&&translates==maps);
 /* Count lookup work only, never infer latency from these operation counts. */
 counters();memset(&r,0,sizeof(r));lookup_last_checks=lookup_linear_checks=0;
 unsigned baseline=0;
 for(unsigned page=0;page<64;page++)for(unsigned repeat=0;repeat<16;repeat++){
  assert(doa3_adoption_guest_read(&r,0x100000+page*4096+repeat,b,1));
  baseline+=repeat?page+1:page;
 }
 assert(r.count==64&&translates==64);
 assert(lookup_linear_checks+lookup_last_checks<baseline);
 printf("PASS read last-index: %u linear + %u hint checks versus %u original linear comparisons, all1024 fresh reads and64 admissions retained\n",lookup_linear_checks,lookup_last_checks,baseline);
 /* The slot tables: every record found again in any order, none admitted
  * twice, the bound kept, and far fewer comparisons than walking them. */
 counters();memset(&r,0,sizeof(r));lookup_last_checks=lookup_linear_checks=0;
 for(unsigned page=0;page<DOA3_ADOPTION_READ_PAGES;page++)
  assert(doa3_adoption_guest_read(&r,0x100000+page*4096,b,1)&&r.last==page);
 assert(r.count==DOA3_ADOPTION_READ_PAGES&&translates==DOA3_ADOPTION_READ_PAGES);
 for(unsigned n=0;n<4*DOA3_ADOPTION_READ_PAGES;n++){
  unsigned page=(n*197u+13u)%DOA3_ADOPTION_READ_PAGES;
  assert(doa3_adoption_guest_read(&r,0x100000+page*4096+(n&0xfff),b,1)&&r.last==page);
 }
 assert(r.count==DOA3_ADOPTION_READ_PAGES&&translates==DOA3_ADOPTION_READ_PAGES);
 assert(lookup_linear_checks<16*5*DOA3_ADOPTION_READ_PAGES);
 printf("PASS read slots: %u comparisons for %u reads of %u pages\n",lookup_linear_checks,5*DOA3_ADOPTION_READ_PAGES,DOA3_ADOPTION_READ_PAGES);
 assert(!doa3_adoption_guest_read(&r,0x100000+DOA3_ADOPTION_READ_PAGES*4096,b,1)&&r.failed);
 counters();memset(&r,0,sizeof(r));
 assert(!stores&&!dirty&&!conversions&&!invalidations);
}
static void basic(void)
{
    length = 0x1000000;
    ram = calloc(1, length);
    assert(ram);
    read_lookup_controls();
    answer_controls();
    answer_countdown();
    countdown_sides();
    memset(ram,0,length);
    Doa3AdoptionPlan p = { .read = doa3_cloth_guest_read };
    uint8_t one = 1, zero = 0;
    doa3_adoption_write(&p, 0x500000, &zero, 1);
    assert(p.count == 1 && p.changed == 0 && !p.failed);
    doa3_adoption_write(&p, 0x500000, &one, 1);
    assert(p.failed && ram[0x500000] == 0);
    memset(&p, 0, sizeof(p));
    p.read = doa3_cloth_guest_read;
    doa3_adoption_write(&p, 0x500000, &one, 1);
    doa3_adoption_write(&p, 0x500000, &one, 1);
    assert(p.count == 1 && p.changed == 1 && !p.failed);
    doa3_adoption_word(&p, 0x2fd558, 0x3f000000, 4, false);
    p.overlay = true;
    uint32_t v = 0;
    assert(doa3_adoption_read(&p, 0x2fd558, &v, 4));
    assert(v == 0x3f000000);
    assert(!load32(0x2fd558));
    assert(doa3_adoption_read(&p, 0x500000, &one, 1) && one == 0);
    memset(&p, 0, sizeof(p));
    p.read = doa3_cloth_guest_read;
    for (unsigned i = 0; i <= DOA3_ADOPTION_BYTES; i++)
        doa3_adoption_word(&p, 0x500000 + i, 1, 1, false);
    assert(p.failed && p.count == DOA3_ADOPTION_BYTES);
    memset(&p, 0, sizeof(p));
    p.read = doa3_cloth_guest_read;
    doa3_adoption_word(&p, 0x500000, 1, 4, false);
    doa3_adoption_word(&p, 0x600000, 1, 4, false);
    Doa3AdoptionMap maps[DOA3_ADOPTION_BYTES];
    unsigned n;
    counters();
    assert(doa3_adoption_maps(&p, maps, &n) && n == 2);
    for (unsigned f = 1; f <= 2; f++)
        for (unsigned flags = 0; flags <= 4; flags = flags ? flags * 2 : 1) {
            counters();
            fail_map = f;
            bad_flags = flags;
            assert(!doa3_adoption_maps(&p, maps, &n));
            assert(!stores && !dirty);
        }
    counters();
    alias_map = 2;
    assert(!doa3_adoption_maps(&p, maps, &n));
    assert(!dirty && !stores);
    counters();
    Doa3AdoptionReadContext reads = { 0 };
    uint8_t observed;
    assert(doa3_adoption_guest_read(&reads, 0x500000, &observed, 1));
    alias_map = 2;
    alias_shift = 64;
    assert(!doa3_adoption_guest_read(&reads, 0x600000, &observed, 1));
    assert(reads.failed && !stores && !dirty);
    Doa3WaveClock clock = {
        .active = true, .rate = 60, .base = 0x800000, .points = 1305
    };
    Doa3WaveMemory wave;
    counters();
    assert(doa3_adoption_wave(&wave, &clock, 120));
    assert(wave.pages == 16);
    unsigned pages = wave.pages;
    for (unsigned f = 1; f <= pages; f++) {
        counters();
        fail_map = f;
        assert(!doa3_adoption_wave(&wave, &clock, 120));
        assert(!dirty && !conversions);
    }
    counters();
    unsigned bad = 0x7fc00000;
    memcpy(ram + clock.base + (clock.points - 1) * 48 + 4, &bad, 4);
    assert(!doa3_adoption_wave(&wave, &clock, 120));
    assert(!dirty && !conversions);
    free(ram);
    printf("adoption intent, overlay, bounds, map and final-node refusal "
           "controls passed\n");
}
static unsigned stage_observations;
static bool is_glass_byte(uint32_t);
static bool is_fog_byte(uint32_t);
static bool is_iron_byte(uint32_t);
static bool is_cloth_tick_byte(uint32_t);
static bool is_blink_byte(uint32_t);
static bool is_genra_byte(uint32_t);
static bool is_tank_byte(uint32_t);
static bool is_debris_byte(uint32_t);
static bool is_bubble_byte(uint32_t);
static bool is_oscillator_byte(uint32_t);
static bool is_radial_byte(uint32_t);
/* Classify the preimage independently: a fresh epoch needs every helper byte,
 * while a retained epoch may repair only complete currently native callers. */
#define IMMUTABLE_BODY(name) \
static bool immutable_body_##name(const Doa3AdoptionPlan *p) { \
 bool native=true,owned=true;uint8_t bytes[15]; \
 for(unsigned i=0;i<sizeof(doa3_##name##_helpers)/sizeof(doa3_##name##_helpers[0]);i++){ \
  unsigned n=doa3_##name##_helpers[i].size;assert(n<=sizeof(bytes)); \
  assert(p->read(p->opaque,doa3_##name##_helpers[i].address,bytes,n)); \
  owned&=!memcmp(bytes,doa3_##name##_helpers[i].bytes,n); \
  for(unsigned k=0;k<n;k++)native&=bytes[k]==0x90; \
 } \
 assert(native||owned);return owned; \
}
IMMUTABLE_BODY(tank)
IMMUTABLE_BODY(cloth_tick)
IMMUTABLE_BODY(iron)
IMMUTABLE_BODY(glass)
IMMUTABLE_BODY(fog)
IMMUTABLE_BODY(genra)
IMMUTABLE_BODY(blink)
IMMUTABLE_BODY(debris)
IMMUTABLE_BODY(bubble)
IMMUTABLE_BODY(oscillator)
IMMUTABLE_BODY(radial)
#undef IMMUTABLE_BODY
static unsigned immutable_pending_site(const Doa3AdoptionPlan *p,
 uint32_t address,unsigned size,const uint8_t *native,const uint8_t *owned)
{
 uint8_t bytes[7];assert(size<=sizeof(bytes));
 assert(p->read(p->opaque,address,bytes,size));
 bool pending=!memcmp(bytes,native,size);
 assert(pending||!memcmp(bytes,owned,size));
 for(unsigned k=0;k<size;k++){
  unsigned found=0;
  for(unsigned i=0;i<p->count;i++)if(p->bytes[i].address==address+k){
   assert(pending&&p->bytes[i].code&&p->bytes[i].value==owned[k]);found++;
  }
  assert(found==(pending?1u:0u));
 }
 return pending?size:0;
}
#define IMMUTABLE_SITES(name,original) \
static unsigned immutable_sites_##name(const Doa3AdoptionPlan *p) { \
 unsigned pending=0; \
 for(unsigned i=0;i<sizeof(doa3_##name##_sites)/sizeof(doa3_##name##_sites[0]);i++) \
  pending+=immutable_pending_site(p,doa3_##name##_sites[i].address,doa3_##name##_sites[i].size, \
   doa3_##name##_sites[i].original,doa3_##name##_sites[i].owned); \
 return pending; \
}
IMMUTABLE_SITES(tank,native)
IMMUTABLE_SITES(iron,original)
IMMUTABLE_SITES(glass,original)
IMMUTABLE_SITES(fog,original)
IMMUTABLE_SITES(genra,native)
IMMUTABLE_SITES(blink,native)
IMMUTABLE_SITES(debris,original)
IMMUTABLE_SITES(bubble,original)
IMMUTABLE_SITES(oscillator,native)
IMMUTABLE_SITES(radial,native)
#undef IMMUTABLE_SITES
static unsigned immutable_sites_cloth_tick(const Doa3AdoptionPlan *p)
{
 const uint8_t native[6]={0x0f,0x8e,0xe5,0x01,0,0};uint8_t owned[6];
 doa3_cloth_tick_call(owned);
 return immutable_pending_site(p,0x42af4,6,native,owned);
}
static void immutable_union(const Doa3AdoptionPlan *p)
{
    bool (*member[])(uint32_t) = {is_tank_byte, is_cloth_tick_byte, is_iron_byte, is_glass_byte, is_fog_byte, is_genra_byte, is_blink_byte, is_debris_byte, is_bubble_byte, is_oscillator_byte, is_radial_byte};
    bool (*retained[])(const Doa3AdoptionPlan*) = {immutable_body_tank, immutable_body_cloth_tick, immutable_body_iron, immutable_body_glass, immutable_body_fog, immutable_body_genra, immutable_body_blink, immutable_body_debris, immutable_body_bubble, immutable_body_oscillator, immutable_body_radial};
    unsigned (*sites[])(const Doa3AdoptionPlan*) = {immutable_sites_tank, immutable_sites_cloth_tick, immutable_sites_iron, immutable_sites_glass, immutable_sites_fog, immutable_sites_genra, immutable_sites_blink, immutable_sites_debris, immutable_sites_bubble, immutable_sites_oscillator, immutable_sites_radial};
    const unsigned complete[] = {265,190,1397,711,699,322,956,590,89,394,2193};
    unsigned counts[11] = {0}, total = 0;
    assert(!p->effective_fps && p->rate == 60);
    assert(DOA3_ADOPTION_BYTES == 8191 && sizeof(p->index)/sizeof(p->index[0]) == 16384);
    for (unsigned i=0;i<p->count;i++) {
        unsigned owners=0;assert(p->bytes[i].code);
        for(unsigned j=0;j<11;j++)if(member[j](p->bytes[i].address)){counts[j]++;owners++;}
        assert(owners==1); /* No unknown address, overlap or host counter write. */
    }
    for(unsigned j=0;j<11;j++) {
        if(counts[j]) {
            bool installed=retained[j](p);
            unsigned pending=sites[j](p);
            assert(counts[j]==(installed?pending:complete[j]));
        }
        total+=counts[j];
    }
    assert(total==p->count && total<=7806);
}
static bool changing_stage_read(void *o,uint32_t a,void *d,unsigned n)
{
    if(!doa3_cloth_guest_read(o,a,d,n))return false;
    for(unsigned i=0;i<4;i++) {
        uint32_t v=doa3_adoption_stage_addresses[i];
        if(v>=a && v-a<n && ++stage_observations>4)
            ((unsigned char*)d)[v-a]^=1;
    }
    return true;
}
static void fixture_word(uint32_t a,uint32_t v,unsigned n)
{
    for(unsigned i=0;i<n;i++){hwaddr p;assert(!virt_to_phys(a+i,&p));ram[p]=v>>(8*i);}
}

static bool is_debris_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_debris_helpers)/sizeof(doa3_debris_helpers[0]);i++)if(a>=doa3_debris_helpers[i].address&&a-doa3_debris_helpers[i].address<doa3_debris_helpers[i].size)return true;
 for(unsigned i=0;i<sizeof(doa3_debris_sites)/sizeof(doa3_debris_sites[0]);i++)if(a>=doa3_debris_sites[i].address&&a-doa3_debris_sites[i].address<doa3_debris_sites[i].size)return true;
 return false;
}
static void debris_staging(void)
{
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false,hooked=false;assert(doa3_debris_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_debris_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_DEBRIS_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);
    uint8_t original=0;assert(doa3_cloth_guest_read(NULL,0x111d70,&original,1));fixture_word(0x111d70,original^1,1);
    assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0x111d70,original,1);
    uint32_t native_rate=0;assert(doa3_cloth_guest_read(NULL,0x2fd55c,&native_rate,4)&&native_rate==60);
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_debris_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Debris%u native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",(unsigned)DOA3_DEBRIS_BYTES,faults);
}
static void fixture_retained_debris(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained debris epoch instead of adding another
  * debris preparation callback to each historical one/two-step expectation. */
 Doa3DebrisPlan p;assert(doa3_debris_plan(doa3_cloth_guest_read,NULL,120,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_debris_supported(doa3_cloth_guest_read,NULL));
}

static bool is_debris_byte(uint32_t);
static bool is_bubble_byte(uint32_t);
static bool is_bubble_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_bubble_helpers)/sizeof(doa3_bubble_helpers[0]);i++)if(a>=doa3_bubble_helpers[i].address&&a-doa3_bubble_helpers[i].address<doa3_bubble_helpers[i].size)return true;
 for(unsigned i=0;i<sizeof(doa3_bubble_sites)/sizeof(doa3_bubble_sites[0]);i++)if(a>=doa3_bubble_sites[i].address&&a-doa3_bubble_sites[i].address<doa3_bubble_sites[i].size)return true;
 return false;
}
static void bubble_staging(void)
{
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false,hooked=false;assert(doa3_bubble_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_bubble_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_BUBBLE_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);
    uint8_t original=0;assert(doa3_cloth_guest_read(NULL,0x114f82,&original,1));fixture_word(0x114f82,original^1,1);
    assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0x114f82,original,1);
    uint32_t native_rate=0;assert(doa3_cloth_guest_read(NULL,0x2fd55c,&native_rate,4)&&native_rate==60);
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_bubble_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Bubble%u native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",(unsigned)DOA3_BUBBLE_BYTES,faults);
}
static void fixture_retained_bubble(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained bubble epoch instead of adding another
  * bubble preparation callback to each historical one/two-step expectation. */
 Doa3BubblePlan p;assert(doa3_bubble_plan(doa3_cloth_guest_read,NULL,120,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_bubble_supported(doa3_cloth_guest_read,NULL));
}

static bool is_debris_byte(uint32_t);
static bool is_bubble_byte(uint32_t);
static bool is_oscillator_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_oscillator_helpers)/sizeof(doa3_oscillator_helpers[0]);i++)if(a>=doa3_oscillator_helpers[i].address&&a-doa3_oscillator_helpers[i].address<doa3_oscillator_helpers[i].size)return true;
 for(unsigned i=0;i<sizeof(doa3_oscillator_sites)/sizeof(doa3_oscillator_sites[0]);i++)if(a>=doa3_oscillator_sites[i].address&&a-doa3_oscillator_sites[i].address<doa3_oscillator_sites[i].size)return true;
 return false;
}
static bool is_radial_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_radial_helpers)/sizeof(doa3_radial_helpers[0]);i++)if(a>=doa3_radial_helpers[i].address&&a-doa3_radial_helpers[i].address<doa3_radial_helpers[i].size)return true;
 for(unsigned i=0;i<sizeof(doa3_radial_sites)/sizeof(doa3_radial_sites[0]);i++)if(a>=doa3_radial_sites[i].address&&a-doa3_radial_sites[i].address<doa3_radial_sites[i].size)return true;
 return false;
}
static void fx_no_publication(const unsigned char *before,unsigned effective)
{
 assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!memcmp(ram,before,length));
}
static void fx_immutable_staging(void)
{
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));
 if(stage!=0x49)return;
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false;assert(doa3_oscillator_profile(doa3_cloth_guest_read,NULL,&installed)&&!installed);assert(doa3_radial_profile(doa3_cloth_guest_read,NULL,&installed)&&!installed);
  bool seen[2]={false,false},high=false;
  for(unsigned n=0;n<24;n++){
   counters();Doa3AdoptionPlan p;assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p)&&doa3_adoption_proposed_sources(&p));
   unsigned bytes[2]={0,0};for(unsigned i=0;i<p.count;i++){bytes[0]+=is_oscillator_byte(p.bytes[i].address);bytes[1]+=is_radial_byte(p.bytes[i].address);}
   if(bytes[0]||bytes[1]){
    immutable_union(&p);assert(!p.effective_fps&&p.rate==60);
    if(bytes[0]){assert(!seen[0]&&bytes[0]==DOA3_OSCILLATOR_BYTES);bool genra=false;assert(doa3_genra_profile(p.read,p.opaque,&genra)&&genra);seen[0]=true;}
    if(bytes[1]){assert(!seen[1]&&bytes[1]==DOA3_RADIAL_BYTES);seen[1]=true;}
    for(unsigned i=0;i<p.count;i++)assert((p.bytes[i].address<0x492338||p.bytes[i].address>=0x49233c)&&(p.bytes[i].address<0x86cd50||p.bytes[i].address>=0x86cd54)&&(p.bytes[i].address<0x86cf6c||p.bytes[i].address>=0x86cf70)&&(p.bytes[i].address<0x373e28||p.bytes[i].address>=0x373e2a));
    p.full_overlay=true;assert(doa3_oscillator_supported(doa3_adoption_read,&p)&&doa3_radial_supported(doa3_adoption_read,&p));p.full_overlay=false;
    memcpy(before,ram,length);
    for(unsigned owner=0;owner<2;owner++)if(bytes[owner]){
     bool found=false;for(unsigned i=0;i<p.count;i++)if(owner?is_radial_byte(p.bytes[i].address):is_oscillator_byte(p.bytes[i].address)){p.bytes[i].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[i].value^=1;found=true;break;}assert(found);
     uint32_t a=owner?doa3_radial_sites[0].address:doa3_oscillator_sites[0].address;unsigned size=owner?5:6;uint8_t old[6];unsigned matches=0;
     for(unsigned i=0;i<p.count;i++)if(p.bytes[i].address>=a&&p.bytes[i].address-a<size){unsigned k=p.bytes[i].address-a;old[k]=p.bytes[i].value;p.bytes[i].value=owner?doa3_radial_sites[0].native[k]:doa3_oscillator_sites[0].native[k];matches++;}
     assert(matches==size&&!doa3_adoption_proposed_sources(&p));
     for(unsigned i=0;i<p.count;i++)if(p.bytes[i].address>=a&&p.bytes[i].address-a<size)p.bytes[i].value=old[p.bytes[i].address-a];
     assert(doa3_adoption_proposed_sources(&p));
    }
    uint32_t old_clock=0;assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,0x492338,&old_clock));fixture_word(0x492338,0x80000013u,4);assert(!doa3_adoption_proposed_sources(&p));fixture_word(0x492338,old_clock,4);
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));fx_no_publication(before,effective);assert(!doa3_fps_validated);faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));fx_no_publication(before,effective);assert(!doa3_fps_validated);faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen[0]&&seen[1]);high=true;break;}
  }
  assert(high);unsigned effective=999;
  /* Synthetic valid retained words: cadence adoption may not rewrite them.
   * This models domains, not a gameplay replay or inferred historical age. */
  fixture_word(0x86cd50,DOA3_GENRA_OWNED|39u,4);fixture_word(0x492338,0x80000027u,4);
  assert(doa3_radial_supported(doa3_cloth_guest_read,NULL));
  const unsigned requests[]={0,60,90,120,0};
  for(unsigned k=0;k<5;k++){
   bool adopted=false;for(unsigned retry=0;retry<24;retry++){
    Doa3AdoptionPlan p;assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,requests[k],&p)&&doa3_adoption_proposed_sources(&p));
    for(unsigned i=0;i<p.count;i++)assert((p.bytes[i].address<0x492338||p.bytes[i].address>=0x49233c)&&(p.bytes[i].address<0x86cd50||p.bytes[i].address>=0x86cd54)&&!is_oscillator_byte(p.bytes[i].address)&&!is_radial_byte(p.bytes[i].address));
    counters();assert(xemu_doa3_adopt_transaction(requests[k],&effective));uint32_t a,b;assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,0x86cd50,&a)&&doa3_wait_u32(doa3_cloth_guest_read,NULL,0x492338,&b)&&a==(DOA3_GENRA_OWNED|39u)&&b==0x80000027u);
    if(effective==requests[k]){adopted=true;break;}
   }
   assert(adopted);
  }
  /* These permanent callers have no public retained-native format. A manual
   * restoration is refused atomically, rather than inventing a repair epoch. */
  for(unsigned owner=0;owner<2;owner++){
   uint32_t a=owner?doa3_radial_sites[0].address:doa3_oscillator_sites[0].address;unsigned size=owner?5:6;
   uint8_t old[6];assert(doa3_cloth_guest_read(NULL,a,old,size));
   for(unsigned k=0;k<size;k++)fixture_word(a+k,owner?doa3_radial_sites[0].native[k]:doa3_oscillator_sites[0].native[k],1);
   memcpy(before,ram,length);counters();doa3_fps_validated=false;effective=999;assert(!xemu_doa3_adopt_transaction(120,&effective));fx_no_publication(before,effective);
   for(unsigned k=0;k<size;k++)fixture_word(a+k,old[k],1);
  }
  const uint32_t malformed[]={0x80000013u,0x80000100u,0x800000c0u,0x80000200u};
  for(unsigned k=0;k<4;k++){
   fixture_word(0x492338,malformed[k],4);memcpy(before,ram,length);counters();doa3_fps_validated=false;effective=999;assert(!xemu_doa3_adopt_transaction(0,&effective));fx_no_publication(before,effective);
  }
  fixture_word(0x492338,0x80000027u,4);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Oscillator394/Radial2193 complete proposed epochs, %u map/alias refusals, OFF/60/90/120 retained clocks and mixed-caller refusals\n",faults);
}
static void fixture_retained_fx(void)
{
 /* Independent aggregate publication above covers the actual new epochs.
  * Historical contact/mode4 expectations receive validated retained code. */
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));if(stage!=0x49)return;
 Doa3OscillatorPlan o;assert(doa3_oscillator_plan(doa3_cloth_guest_read,NULL,120,&o));for(unsigned i=0;i<o.count;i++)for(unsigned k=0;k<o.writes[i].size;k++)fixture_word(o.writes[i].address+k,o.writes[i].bytes[k],1);
 Doa3RadialPlan r;assert(doa3_radial_plan(doa3_cloth_guest_read,NULL,true,&r));for(unsigned i=0;i<r.count;i++)for(unsigned k=0;k<r.writes[i].size;k++)fixture_word(r.writes[i].address+k,r.writes[i].bytes[k],1);
 assert(doa3_oscillator_supported(doa3_cloth_guest_read,NULL)&&doa3_radial_supported(doa3_cloth_guest_read,NULL));
}

static bool is_glass_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_glass_helpers)/sizeof(doa3_glass_helpers[0]);i++)if(a>=doa3_glass_helpers[i].address&&a-doa3_glass_helpers[i].address<doa3_glass_helpers[i].size)return true;
 for(unsigned i=0;i<sizeof(doa3_glass_sites)/sizeof(doa3_glass_sites[0]);i++)if(a>=doa3_glass_sites[i].address&&a-doa3_glass_sites[i].address<doa3_glass_sites[i].size)return true;
 return false;
}
static void glass_staging(void)
{
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false,hooked=false;assert(doa3_glass_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_glass_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_GLASS_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);
    uint8_t original=0;assert(doa3_cloth_guest_read(NULL,0x110b4d,&original,1));fixture_word(0x110b4d,original^1,1);
    assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0x110b4d,original,1);
    uint32_t native_rate=0;assert(doa3_cloth_guest_read(NULL,0x2fd55c,&native_rate,4)&&native_rate==60);
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_glass_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Glass%u native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",(unsigned)DOA3_GLASS_BYTES,faults);
}
static void fixture_retained_glass(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained glass epoch instead of adding another
  * glass preparation callback to each historical one/two-step expectation. */
 Doa3GlassPlan p;assert(doa3_glass_plan(doa3_cloth_guest_read,NULL,120,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_glass_supported(doa3_cloth_guest_read,NULL));
}

static bool is_fog_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_fog_helpers)/sizeof(doa3_fog_helpers[0]);i++)if(a>=doa3_fog_helpers[i].address&&a-doa3_fog_helpers[i].address<doa3_fog_helpers[i].size)return true;
 for(unsigned i=0;i<sizeof(doa3_fog_sites)/sizeof(doa3_fog_sites[0]);i++)if(a>=doa3_fog_sites[i].address&&a-doa3_fog_sites[i].address<doa3_fog_sites[i].size)return true;
 return false;
}
static void fog_staging(void)
{
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false,hooked=false;assert(doa3_fog_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_fog_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_FOG_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);
    uint8_t original=0;assert(doa3_cloth_guest_read(NULL,0x115342,&original,1));fixture_word(0x115342,original^1,1);
    assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0x115342,original,1);
    uint32_t native_rate=0;assert(doa3_cloth_guest_read(NULL,0x2fd55c,&native_rate,4)&&native_rate==60);
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_fog_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Fog%u native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",(unsigned)DOA3_FOG_BYTES,faults);
}
static void fixture_retained_fog(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained fog epoch instead of adding another
  * fog preparation callback to each historical one/two-step expectation. */
 Doa3FogPlan p;assert(doa3_fog_plan(doa3_cloth_guest_read,NULL,120,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_fog_supported(doa3_cloth_guest_read,NULL));
}

static bool is_iron_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_iron_helpers)/sizeof(doa3_iron_helpers[0]);i++)if(a>=doa3_iron_helpers[i].address&&a-doa3_iron_helpers[i].address<doa3_iron_helpers[i].size)return true;
 for(unsigned i=0;i<sizeof(doa3_iron_sites)/sizeof(doa3_iron_sites[0]);i++)if(a>=doa3_iron_sites[i].address&&a-doa3_iron_sites[i].address<doa3_iron_sites[i].size)return true;
 return false;
}
static void iron_staging(void)
{
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false,hooked=false;assert(doa3_iron_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_iron_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_IRON_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_iron_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Iron%u native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",(unsigned)DOA3_IRON_BYTES,faults);
}
static void fixture_retained_iron(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained iron epoch instead of adding another
  * iron preparation callback to each historical one/two-step expectation. */
 Doa3IronPlan p;assert(doa3_iron_plan(doa3_cloth_guest_read,NULL,120,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_iron_supported(doa3_cloth_guest_read,NULL));
}

static bool is_cloth_tick_byte(uint32_t a)
{
 if(a>=0x42af4&&a<0x42afa)return true;
 for(unsigned i=0;i+1<DOA3_CLOTH_TICK_WRITES;i++)if(a>=doa3_cloth_tick_helpers[i].address&&a-doa3_cloth_tick_helpers[i].address<doa3_cloth_tick_helpers[i].size)return true;
 return false;
}
static void fixture_retained_cloth(void)
{
 /* Independent staged tests below prove publication; historical owner tests
  * start with this validated retained epoch to preserve their callback counts. */
 Doa3ClothPlan gi;assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,0,&gi));
 for(unsigned i=0;i<gi.count;i++)for(unsigned k=0;k<20;k++)fixture_word(gi.writes[i].address+k,gi.writes[i].bytes[k],1);
 Doa3ClothTickPlan tick;assert(doa3_cloth_tick_plan(doa3_cloth_guest_read,NULL,true,&tick));
 for(unsigned i=0;i<tick.count;i++)for(unsigned k=0;k<tick.writes[i].size;k++)fixture_word(tick.writes[i].address+k,tick.writes[i].bytes[k],1);
 assert(doa3_cloth_tick_supported(doa3_cloth_guest_read,NULL));
}
static void cloth_staging(void)
{
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0,stages=0,restored=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);
  /* Start with genuine existing gi parameter ownership when this model has
   * it, rather than inventing arbitrary descriptor addresses or coefficients. */
  Doa3ClothPlan gi;assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,fps,&gi));unsigned owners=gi.count;
  for(unsigned i=0;i<gi.count;i++)for(unsigned k=0;k<20;k++)fixture_word(gi.writes[i].address+k,gi.writes[i].bytes[k],1);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191&&sizeof(p.index)/sizeof(p.index[0])==16384);
   unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_cloth_tick_byte(p.bytes[i].address);
#ifdef DOA3_CLOTH_UNCANONICAL_NEGATIVE
   if(!doa3_adoption_proposed_sources(&p)){
    immutable_union(&p);assert(bytes==DOA3_CLOTH_TICK_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);
    memcpy(before,ram,length);counters();unsigned effective=999;
    assert(!xemu_doa3_adopt_transaction(fps,&effective));
    assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!memcmp(ram,before,length));
    memcpy(ram,incoming,length);free(before);free(incoming);
    puts("PASS missing cloth checkpoint canonicalization rejects whole proposed install before stores");return;
   }
#endif
   assert(doa3_adoption_proposed_sources(&p));
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_CLOTH_TICK_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    /* Native cleanup has already restored both authored gi response rows. */
    Doa3ClothPlan native;assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,0,&native)&&!native.count);restored+=owners;
    assert(!p.water.active||p.water.rate==60);assert(!p.snow.active||p.snow.rate==60);memcpy(before,ram,length);
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;assert(doa3_adoption_proposed_sources(&p));
    /* Complete source validation must continue through unrelated solver text. */
    uint8_t original=0;assert(doa3_cloth_guest_read(NULL,0x42b10,&original,1));fixture_word(0x42b10,original^1,1);
    assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0x42b10,original,1);
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));stages++;
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;bool installed=false,hooked=false;
  for(unsigned repeat=0;repeat<3;repeat++){
   counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
   assert(doa3_cloth_tick_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);
   assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,0,&gi)&&!gi.count);
   counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);assert(!stores&&!dirty&&!conversions&&!invalidations);
   counters();assert(xemu_doa3_adopt_transaction(fps,&effective)&&effective==fps);assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,0,&gi)&&!gi.count);
  }
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS cloth190 staged: %u cleanup/install/high transactions, %u missing-map/alias refusals, %u real gi response owners restored, retained OFF and index8191\n",stages,faults,restored);
}
static bool is_blink_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_blink_helpers)/sizeof(doa3_blink_helpers[0]);i++)if(a>=doa3_blink_helpers[i].address&&a-doa3_blink_helpers[i].address<doa3_blink_helpers[i].size)return true;
 for(unsigned i=0;i<4;i++)if(a>=doa3_blink_sites[i].address&&a-doa3_blink_sites[i].address<doa3_blink_sites[i].size)return true;
 return false;
}
static void blink_staging(void)
{
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));
 if(stage!=0x3b)return;
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false;assert(doa3_blink_profile(doa3_cloth_guest_read,NULL,&installed)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_blink_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_BLINK_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);
    uint8_t opcode=0;assert(doa3_cloth_guest_read(NULL,0x12a590,&opcode,1));fixture_word(0x12a590,opcode^1,1);assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0x12a590,opcode,1);
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    uint32_t old_counter=0;assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,0x39cc98,&old_counter));
    for(unsigned i=0;i<p.count;i++)assert(p.bytes[i].address<0x39cc98||p.bytes[i].address>=0x39cc98+4);
    fixture_word(0x39cc98,UINT32_C(0x80000000)|UINT32_C(0x60000),4);assert(!doa3_adoption_proposed_sources(&p));fixture_word(0x39cc98,old_counter,4);
    fixture_word(0x39cc98,UINT32_C(0x80000000)|1,4);assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0x39cc98,old_counter,4);assert(doa3_adoption_proposed_sources(&p));
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;
  /* Model a valid fractional retained epoch, not gameplay: cadence adoption
   * must never rescale or reseed its historical visual phase. */
  fixture_word(0x39cc98,UINT32_C(0x80000000)|39,4);
  const unsigned requests[]={0,90,120,0};
  for(unsigned k=0;k<4;k++){
   bool adopted=false;for(unsigned retry=0;retry<12;retry++){
    Doa3AdoptionPlan checked;assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,requests[k],&checked));for(unsigned i=0;i<checked.count;i++)assert(checked.bytes[i].address<0x39cc98||checked.bytes[i].address>=0x39cc98+4);
    counters();assert(xemu_doa3_adopt_transaction(requests[k],&effective));uint32_t counter;assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,0x39cc98,&counter)&&counter==(UINT32_C(0x80000000)|39));if(effective==requests[k]){adopted=true;break;}}
   assert(adopted);
  }
  fixture_word(0x39cc98,UINT32_C(0x80000000)|UINT32_C(0x60000),4);memcpy(before,ram,length);counters();effective=999;assert(!xemu_doa3_adopt_transaction(0,&effective));assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!memcmp(ram,before,length));fixture_word(0x39cc98,UINT32_C(0x80000000)|39,4);
  counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_blink_profile(doa3_cloth_guest_read,NULL,&installed)&&installed);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Blink956 native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",faults);
}
static void fixture_retained_blink(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained blink epoch instead of adding another
  * blink preparation callback to each historical one/two-step expectation. */
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));
 if(stage!=0x3b)return;
 Doa3BlinkPlan p;assert(doa3_blink_plan(doa3_cloth_guest_read,NULL,120,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_blink_supported(doa3_cloth_guest_read,NULL));
}
static bool is_genra_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_genra_helpers)/sizeof(doa3_genra_helpers[0]);i++)if(a>=doa3_genra_helpers[i].address&&a-doa3_genra_helpers[i].address<doa3_genra_helpers[i].size)return true;
 for(unsigned i=0;i<7;i++)if(a>=doa3_genra_sites[i].address&&a-doa3_genra_sites[i].address<doa3_genra_sites[i].size)return true;
 return false;
}
static void genra_staging(void)
{
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));
 if(stage!=0x49)return;
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false;assert(doa3_genra_profile(doa3_cloth_guest_read,NULL,&installed)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<24;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_genra_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_GENRA_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);
    uint8_t opcode=0;assert(doa3_cloth_guest_read(NULL,0xe9285,&opcode,1));fixture_word(0xe9285,opcode^1,1);assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(0xe9285,opcode,1);
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    uint32_t old_counter=0;assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,DOA3_GENRA_COUNTER,&old_counter));
    for(unsigned i=0;i<p.count;i++)assert(p.bytes[i].address<DOA3_GENRA_COUNTER||p.bytes[i].address>=DOA3_GENRA_COUNTER+4);
    fixture_word(DOA3_GENRA_COUNTER,DOA3_GENRA_OWNED|DOA3_GENRA_LIMIT,4);assert(!doa3_adoption_proposed_sources(&p));fixture_word(DOA3_GENRA_COUNTER,old_counter,4);
    fixture_word(DOA3_GENRA_COUNTER,DOA3_GENRA_OWNED|1,4);assert(!doa3_adoption_sources(doa3_cloth_guest_read,NULL));fixture_word(DOA3_GENRA_COUNTER,old_counter,4);assert(doa3_adoption_proposed_sources(&p));
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;
  /* Model a valid fractional retained epoch, not gameplay: cadence adoption
   * must never rescale or reseed its historical visual phase. */
  fixture_word(DOA3_GENRA_COUNTER,DOA3_GENRA_OWNED|39,4);
  const unsigned requests[]={0,90,120,0};
  for(unsigned k=0;k<4;k++){
   bool adopted=false;for(unsigned retry=0;retry<12;retry++){
    Doa3AdoptionPlan checked;assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,requests[k],&checked));for(unsigned i=0;i<checked.count;i++)assert(checked.bytes[i].address<DOA3_GENRA_COUNTER||checked.bytes[i].address>=DOA3_GENRA_COUNTER+4);
    counters();assert(xemu_doa3_adopt_transaction(requests[k],&effective));uint32_t counter;assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,DOA3_GENRA_COUNTER,&counter)&&counter==(DOA3_GENRA_OWNED|39));if(effective==requests[k]){adopted=true;break;}}
   assert(adopted);
  }
  fixture_word(DOA3_GENRA_COUNTER,DOA3_GENRA_OWNED|DOA3_GENRA_LIMIT,4);memcpy(before,ram,length);counters();effective=999;assert(!xemu_doa3_adopt_transaction(0,&effective));assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!memcmp(ram,before,length));fixture_word(DOA3_GENRA_COUNTER,DOA3_GENRA_OWNED|39,4);
  counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_genra_profile(doa3_cloth_guest_read,NULL,&installed)&&installed);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS Genra322 native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",faults);
}
static void fixture_retained_genra(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained genra epoch instead of adding another
  * genra preparation callback to each historical one/two-step expectation. */
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));
 if(stage!=0x49)return;
 Doa3GenraPlan p;assert(doa3_genra_plan(doa3_cloth_guest_read,NULL,true,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_genra_supported(doa3_cloth_guest_read,NULL));
}
static bool is_tank_byte(uint32_t a)
{
 for(unsigned i=0;i<sizeof(doa3_tank_helpers)/sizeof(doa3_tank_helpers[0]);i++)if(a>=doa3_tank_helpers[i].address&&a-doa3_tank_helpers[i].address<doa3_tank_helpers[i].size)return true;
 for(unsigned i=0;i<2;i++)if(a>=doa3_tank_sites[i].address&&a-doa3_tank_sites[i].address<doa3_tank_sites[i].size)return true;
 return false;
}
static void tank_staging(void)
{
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));
 if(stage!=0x35)return;
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);unsigned faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);bool installed=false;assert(doa3_tank_profile(doa3_cloth_guest_read,NULL,&installed)&&!installed);
  bool seen=false,high=false;
  for(unsigned n=0;n<16;n++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(doa3_adoption_proposed_sources(&p));unsigned bytes=0;for(unsigned i=0;i<p.count;i++)bytes+=is_tank_byte(p.bytes[i].address);
   if(bytes){
    immutable_union(&p);assert(!seen&&bytes==DOA3_TANK_BYTES&&p.count>=bytes&&!p.effective_fps&&p.rate==60);seen=true;
    memcpy(before,ram,length);p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
    assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
    for(unsigned fault=1;fault<=required;fault++){
     counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
    for(unsigned fault=2;fault<=required;fault++){
     counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
     assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated&&!memcmp(ram,before,length));faults++;
    }
   }
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
   if(effective==fps){assert(seen);high=true;break;}
  }
  assert(seen&&high);unsigned effective=999;counters();assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
  assert(doa3_tank_profile(doa3_cloth_guest_read,NULL,&installed)&&installed);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 }
 memcpy(ram,incoming,length);free(before);free(incoming);
 printf("PASS tank265 native staging, complete-overlay corruption, %u missing-map/alias refusals, retained OFF and index8191\n",faults);
}
static void fixture_retained_tank(void)
{
 /* The independent test above proves actual staged publication. Older fixture
  * assertions below intentionally test contact/winner/mode4, so give those
  * unrelated cases a validated retained tank epoch instead of adding another
  * tank preparation callback to each historical one/two-step expectation. */
 uint8_t area,stage;assert(doa3_cloth_guest_read(NULL,0x48e611,&area,1)&&area<2&&doa3_cloth_guest_read(NULL,0x484d74+area,&stage,1));
 if(stage!=0x35)return;
 Doa3TankPlan p;assert(doa3_tank_plan(doa3_cloth_guest_read,NULL,true,&p));
 for(unsigned i=0;i<p.count;i++)for(unsigned k=0;k<p.writes[i].size;k++)fixture_word(p.writes[i].address+k,p.writes[i].bytes[k],1);
 assert(doa3_tank_supported(doa3_cloth_guest_read,NULL));
}
static void retained_source_repair(void)
{
 unsigned char *incoming=malloc(length),*native=malloc(length),*expected=malloc(length);
 assert(incoming&&native&&expected);memcpy(incoming,ram,length);bool high=false;
 for(unsigned n=0;n<24;n++){
  counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(120,&effective));
  if(effective==120){high=true;break;}
 }
 assert(high);counters();unsigned effective=999;
 assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);
 assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 memcpy(native,ram,length);unsigned cases=0;
 for(unsigned fps=90;fps<=120;fps+=30)for(unsigned mask=1;mask<=3;mask++){
  memcpy(ram,native,length);doa3_fps_validated=false;
  if(mask&1)for(unsigned i=0;i<5;i++)fixture_word(0x111d3e + i,doa3_debris_sites[0].original[i],1);
  if(mask&2)for(unsigned i=0;i<5;i++)fixture_word(0x114f18+i,doa3_bubble_sites[0].original[i],1);
  bool installed=false,hooked=false;
  assert(doa3_debris_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked==!(mask&1));
  assert(doa3_bubble_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked==!(mask&2));
  assert(doa3_adoption_sources(doa3_cloth_guest_read,NULL));bool repaired=false,ready=false;
  for(unsigned n=0;n<24;n++){
   counters();Doa3AdoptionPlan p;assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));
   assert(doa3_adoption_proposed_sources(&p));unsigned debris=0,bubble=0;
   for(unsigned i=0;i<p.count;i++){debris+=is_debris_byte(p.bytes[i].address);bubble+=is_bubble_byte(p.bytes[i].address);}
   if(debris||bubble){
    unsigned bytes=5*((mask&1)!=0)+5*((mask&2)!=0);
    assert(!repaired&&p.count==bytes&&debris==((mask&1)?5u:0u)&&bubble==((mask&2)?5u:0u));
    immutable_union(&p);assert(!p.effective_fps&&p.rate==60);
    p.full_overlay=true;
    assert(doa3_debris_profile(doa3_adoption_read,&p,&installed,&hooked)&&installed&&hooked);
    assert(doa3_bubble_profile(doa3_adoption_read,&p,&installed,&hooked)&&installed&&hooked);
    p.full_overlay=false;memcpy(expected,ram,length);
    for(unsigned i=0;i<p.count;i++){hwaddr physical;assert(!virt_to_phys(p.bytes[i].address,&physical));expected[physical]=p.bytes[i].value;}
    p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;
    counters();effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);
    assert(stores&&invalidations==1&&!conversions&&!memcmp(ram,expected,length));
    assert(doa3_debris_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);
    assert(doa3_bubble_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);
    repaired=true;
   }else{
    counters();effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
    if(effective==fps){assert(repaired);ready=true;break;}
   }
  }
  assert(repaired&&ready);assert(xemu_doa3_probe_adoption(fps,&effective)==XEMU_DOA3_ADOPTION_CLEAN);cases++;
 }
 memcpy(ram,incoming,length);doa3_fps_validated=false;free(expected);free(native);free(incoming);
 printf("PASS retained caller repairs5/5/10 across %u rate/mask contexts: no helper/data writes, hooked final profiles, bounded high adoption\n",cases);
}
static bool is_contact_byte(uint32_t a)
{
 if((a>=0x34a90&&a<0x34a96)||(a>=0x34a9e&&a<0x34aa5))return true;
 for(unsigned i=0;i<sizeof(doa3_camera_period_helpers)/sizeof(doa3_camera_period_helpers[0]);i++)if(a>=doa3_camera_period_helpers[i].address&&a-doa3_camera_period_helpers[i].address<doa3_camera_period_helpers[i].size)return true;
 if(a>=0x93303&&a<0x93307)return true;
 for(unsigned i=0;i<sizeof(doa3_contact_helpers)/sizeof(doa3_contact_helpers[0]);i++)if(a>=doa3_contact_helpers[i].address&&a-doa3_contact_helpers[i].address<doa3_contact_helpers[i].size)return true;
 return false;
}
static void contact_pristine_fixture(void)
{
 for(unsigned i=0;i<sizeof(doa3_contact_helpers)/sizeof(doa3_contact_helpers[0]);i++)for(unsigned j=0;j<doa3_contact_helpers[i].size;j++)fixture_word(doa3_contact_helpers[i].address+j,0x90,1);
 for(unsigned i=0;i<sizeof(doa3_camera_period_helpers)/sizeof(doa3_camera_period_helpers[0]);i++)for(unsigned j=0;j<doa3_camera_period_helpers[i].size;j++)fixture_word(doa3_camera_period_helpers[i].address+j,0x90,1);
 const uint8_t native[6]={0x8b,0x8b,0x84,0,0,0};for(unsigned i=0;i<6;i++)fixture_word(0x34a90+i,native[i],1);
 const uint8_t dispatch[7]={0xff,0x14,0x8d,0xb0,0x8c,0x2e,0};for(unsigned i=0;i<7;i++)fixture_word(0x34a9e + i,dispatch[i],1);
 fixture_word(0x93303,0x8d180u-0x93307u,4);
 assert(doa3_contact_supported(doa3_cloth_guest_read,NULL));
}
static void contact_staging(void)
{
 unsigned char *incoming=malloc(length),*before=malloc(length);assert(incoming&&before);memcpy(incoming,ram,length);
 unsigned stages=0,faults=0;
 for(unsigned fps=90;fps<=120;fps+=30){
  memcpy(ram,incoming,length);contact_pristine_fixture();bool seen_install=false,seen_high=false;
  for(unsigned stage=0;stage<12;stage++){
   Doa3AdoptionPlan p;counters();assert(doa3_adoption_sources(doa3_cloth_guest_read,NULL));
   assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));assert(p.count<=DOA3_ADOPTION_BYTES&&DOA3_ADOPTION_BYTES<=8191);
   assert(sizeof(p.index)/sizeof(p.index[0])==16384);
#ifdef DOA3_PERIOD_UNCANONICAL_NEGATIVE
   if(!doa3_adoption_proposed_sources(&p)){
    assert(fps==120&&!p.effective_fps&&p.rate==60);
    bool targets_period=false;for(unsigned i=0;i<p.count;i++)targets_period|=p.bytes[i].address==0x34a90;
    assert(targets_period);memcpy(before,ram,length);counters();unsigned effective=999;
    assert(!xemu_doa3_adopt_transaction(fps,&effective));
    assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!memcmp(ram,before,length));
    memcpy(ram,incoming,length);free(before);free(incoming);
    puts("PASS missing period checkpoint canonicalization rejects whole proposed install before stores");return;
   }
#endif
   assert(doa3_adoption_proposed_sources(&p));
   unsigned cb=0;for(unsigned i=0;i<p.count;i++)cb+=is_contact_byte(p.bytes[i].address);
   bool installed=false,hooked=false;assert(doa3_contact_profile(doa3_cloth_guest_read,NULL,&installed,&hooked));
   if(!installed||!hooked){
    assert(!p.effective_fps&&p.rate==60);
    if(cb){
     unsigned expected=DOA3_CONTACT_BYTES+(fps==120?DOA3_CAMERA_PERIOD_BYTES:0);
     assert(!seen_install&&cb==expected&&p.count==expected);seen_install=true;
     assert(!p.water.active||p.water.rate==60);assert(!p.snow.active||p.snow.rate==60);memcpy(before,ram,length);
     p.bytes[0].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[0].value^=1;assert(doa3_adoption_proposed_sources(&p));
     if(fps==120){bool changed=false;
      for(unsigned j=0;j<p.count;j++)if(p.bytes[j].address==doa3_camera_period_helpers[0].address){p.bytes[j].value^=1;assert(!doa3_adoption_proposed_sources(&p));p.bytes[j].value^=1;changed=true;break;}
      assert(changed&&doa3_adoption_proposed_sources(&p));
     }
     counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);unsigned required=translates;
     assert(stores&&invalidations==1&&!conversions);memcpy(ram,before,length);
     for(unsigned fault=1;fault<=required;fault++){
      counters();doa3_fps_validated=false;fail_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
      assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated);assert(!memcmp(ram,before,length));faults++;
     }
     for(unsigned fault=2;fault<=required;fault++){
      counters();doa3_fps_validated=false;alias_map=fault;effective=999;assert(!xemu_doa3_adopt_transaction(fps,&effective));
      assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!doa3_fps_validated);assert(!memcmp(ram,before,length));faults++;
     }
    }else assert(!seen_install);
   }else if(p.effective_fps==fps)seen_high=true;
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));stages++;
   assert(doa3_adoption_sources(doa3_cloth_guest_read,NULL));
   if(seen_high){assert(seen_install);counters();assert(xemu_doa3_probe_adoption(fps,&effective)==XEMU_DOA3_ADOPTION_CLEAN);assert(!stores&&!dirty&&!conversions&&!invalidations);break;}
  }
  assert(seen_high&&seen_install);
  /* Start again with actual old high-rate data, including live wave velocity
   * domains when this supplied stage owns them. Code installation must wait. */
  contact_pristine_fixture();
  {Doa3AdoptionPlan p;assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));
   assert(!p.effective_fps&&p.rate==60&&p.changed);
   for(unsigned i=0;i<p.count;i++)assert(!is_contact_byte(p.bytes[i].address));
   bool needs_conversion=(p.water.active&&p.water.rate!=60)||(p.snow.active&&p.snow.rate!=60);
   memcpy(before,ram,length);counters();fail_map=1;unsigned effective=999;
   assert(!xemu_doa3_adopt_transaction(fps,&effective));assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!memcmp(ram,before,length));
   counters();assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);stages++;
   if(needs_conversion)assert(conversions);
   bool installed=false,hooked=false;assert(doa3_contact_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&!installed&&!hooked);
   assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));
   assert(p.count==DOA3_CONTACT_BYTES+(fps==120?DOA3_CAMERA_PERIOD_BYTES:0));
   assert(!p.water.active||p.water.rate==60);assert(!p.snow.active||p.snow.rate==60);
   counters();assert(xemu_doa3_adopt_transaction(fps,&effective)&&!effective);stages++;
   counters();assert(xemu_doa3_adopt_transaction(fps,&effective)&&effective==fps);stages++;
  }
  for(unsigned j=0;j<3;j++){
   counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);bool installed=false,hooked=false;
   assert(doa3_contact_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);assert(doa3_contact_supported(doa3_cloth_guest_read,NULL));
   counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);assert(!stores&&!dirty&&!conversions&&!invalidations);
  }
 }
 /* Existing broad tests begin after real native cleanup and standalone install. */
 memcpy(ram,incoming,length);contact_pristine_fixture();
 for(unsigned i=0;i<12;i++){
  bool installed=false,hooked=false;assert(doa3_contact_profile(doa3_cloth_guest_read,NULL,&installed,&hooked));if(installed&&hooked)break;
  unsigned effective=999;assert(xemu_doa3_adopt_transaction(120,&effective)&&!effective);
 }
 unsigned effective=999;assert(xemu_doa3_adopt_transaction(0,&effective)&&!effective);counters();assert(xemu_doa3_probe_adoption(0,&effective)==XEMU_DOA3_ADOPTION_CLEAN);
 printf("PASS contact/period%u/%u staged: %u cleanup/install/high transactions, %u missing-map/alias refusals, retained OFF and index8191\n",(unsigned)DOA3_CONTACT_BYTES,(unsigned)DOA3_CAMERA_PERIOD_BYTES,stages,faults);
 free(before);free(incoming);
}
#if defined(DOA3_MODE4_UNCANONICAL_NEGATIVE) || defined(DOA3_PERIOD_UNCANONICAL_NEGATIVE)
static bool restored_checkpoint_negative(void)
{
    if (doa3_adoption_sources(doa3_cloth_guest_read,NULL)) return false;
    /* A supplied save may already own the very caller this mutant omits.
     * Prove that restoring only the omitted canonicalizer repairs every
     * checkpoint fingerprint, rather than expecting a pristine first install. */
    static const struct { uint32_t address,size;uint64_t hash; } spans[]={
#define DOA3_CHECKPOINT_CODE(a,n,h) {a,n,h},
#include "../../patches/doa3/xemu-doa3-checkpoint-code.inc"
#undef DOA3_CHECKPOINT_CODE
    };
    unsigned repaired=0;
    for(unsigned i=0;i<sizeof(spans)/sizeof(spans[0]);i++) {
        uint8_t bytes[128];assert(spans[i].size<=sizeof(bytes));
        assert(doa3_cloth_guest_read(NULL,spans[i].address,bytes,spans[i].size));
        doa3_checkpoint_canonical(spans[i].address,bytes,spans[i].size);
        uint64_t omitted=doa3_fps_fingerprint(bytes,spans[i].size);
#ifdef DOA3_MODE4_UNCANONICAL_NEGATIVE
        doa3_mode4_canonical(spans[i].address,bytes,spans[i].size);
#else
        doa3_camera_period_canonical(spans[i].address,bytes,spans[i].size);
#endif
        assert(doa3_fps_fingerprint(bytes,spans[i].size)==spans[i].hash);
        repaired+=omitted!=spans[i].hash;
    }
    assert(repaired);
    unsigned char *before=malloc(length);assert(before);memcpy(before,ram,length);
    counters();unsigned effective=999;
    assert(!xemu_doa3_adopt_transaction(120,&effective));
    assert(effective==999&&!stores&&!dirty&&!conversions&&!invalidations&&!memcmp(ram,before,length));
    free(before);
    printf("PASS restored owned checkpoint needs omitted canonicalizer (%u source spans); no stores\n",repaired);
    return true;
}
#endif
static void actual(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    length = ftell(f);
    rewind(f);
    ram = malloc(length);
    assert(ram);
    assert(fread(ram, 1, length, f) == length);
    fclose(f);
    virtual_pages = true;
    for (unsigned known = 0; known < 2; known++) {
        doa3_fps_validated = known;
        answer_actual();
    }
    doa3_fps_validated = false;
#ifdef DOA3_FX_AGGREGATE_ONLY
    fixture_retained_cloth();fixture_retained_iron();fixture_retained_blink();
    fx_immutable_staging();free(ram);return;
#endif
#if !defined(DOA3_MODE4_UNCANONICAL_NEGATIVE) && !defined(DOA3_PERIOD_UNCANONICAL_NEGATIVE)
#ifndef DOA3_CLOTH_UNCANONICAL_NEGATIVE
    blink_staging();
    iron_staging();
#endif
    cloth_staging();
#endif
#ifdef DOA3_CLOTH_UNCANONICAL_NEGATIVE
    free(ram);return;
#endif
    fixture_retained_cloth();
    fixture_retained_iron();
    fixture_retained_blink();
#if !defined(DOA3_MODE4_UNCANONICAL_NEGATIVE) && !defined(DOA3_PERIOD_UNCANONICAL_NEGATIVE)
    debris_staging();
    bubble_staging();
    fog_staging();
    glass_staging();
    tank_staging();
    genra_staging();
    fx_immutable_staging();
#endif
    fixture_retained_debris();
    fixture_retained_bubble();
    fixture_retained_fog();
    fixture_retained_glass();
    fixture_retained_tank();
    fixture_retained_genra();
    fixture_retained_fx();
#if !defined(DOA3_MODE4_UNCANONICAL_NEGATIVE) && !defined(DOA3_PERIOD_UNCANONICAL_NEGATIVE)
    retained_source_repair();
#endif
#if defined(DOA3_MODE4_UNCANONICAL_NEGATIVE) || defined(DOA3_PERIOD_UNCANONICAL_NEGATIVE)
    if(restored_checkpoint_negative()){free(ram);return;}
#endif
    contact_staging();
#ifdef DOA3_PERIOD_UNCANONICAL_NEGATIVE
    free(ram);return;
#endif
    unsigned char *original = malloc(length);
    assert(original);
    memcpy(original, ram, length);
    /* Force only the scene owner's selector tuple in a private executable RAM
     * fixture. No claim is made about gameplay produced by this synthetic tuple. */
    fixture_word(0x480b70,1,1);fixture_word(0x4a0474,0,4);fixture_word(0x3c7ed8,0,4);
    fixture_word(DOA3_MODE4_BASE+0xaf4,1,1);fixture_word(DOA3_MODE4_BASE+0xaf7,4,1);
    fixture_word(DOA3_MODE4_BASE+0xafa,0,1);fixture_word(DOA3_MODE4_BASE+0xb02,0,1);
    fixture_word(DOA3_MODE4_BASE+0x806,0,2);fixture_word(DOA3_MODE4_BASE+0x73c,0x24f6e4,4);
    fixture_word(DOA3_MODE4_BASE+0x7fc,60,4);fixture_word(DOA3_MODE4_BASE+0x800,18,4);
    /* A complete expired KO owner can meet the first camera install after a
     * restored/skipped scene. Its43 cleanup bytes must commit before the305
     * fresh camera bytes; a refused retry must not leave the owner stuck. */
    for(unsigned i=0;i<(sizeof(doa3_mode4_helpers)/sizeof(doa3_mode4_helpers[0]));i++)
        for(unsigned j=0;j<doa3_mode4_helpers[i].size;j++)
            fixture_word(doa3_mode4_helpers[i].address+j,0x90,1);
    fixture_word(DOA3_MODE4_MARKER,0x90909090,4);
    for(unsigned i=0;i<(sizeof(doa3_mode4_callers)/sizeof(doa3_mode4_callers[0]));i++)
        for(unsigned j=0;j<6;j++)
            fixture_word(doa3_mode4_callers[i].address+j,doa3_mode4_callers[i].bytes[0][j],1);
    for(unsigned i=0;i<(sizeof(doa3_ko_helpers)/sizeof(doa3_ko_helpers[0]));i++)
        for(unsigned j=0;j<doa3_ko_helpers[i].size;j++)
            fixture_word(doa3_ko_helpers[i].address+j,doa3_ko_helpers[i].bytes[j],1);
    for(unsigned i=0;i<(sizeof(doa3_ko_sites)/sizeof(doa3_ko_sites[0]));i++)
        for(unsigned j=0;j<doa3_ko_sites[i].size;j++)
          if(doa3_ko_sites[i].address!=0x533c3)
            fixture_word(doa3_ko_sites[i].address+j,doa3_ko_sites[i].owned[j],1);
    fixture_word(0x4917c8,20,4);fixture_word(0x4917cc,0xffffffff,4);
    fixture_word(0x4705c2,20,1);
    Doa3AdoptionPlan cleanup;counters();
    assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,120,&cleanup));
    assert(cleanup.effective_fps==0 && cleanup.count<DOA3_ADOPTION_BYTES);
    assert(doa3_adoption_proposed_sources(&cleanup));
    unsigned cleaned=999;
    assert(xemu_doa3_adopt_transaction(120,&cleaned)&&cleaned==0);
    bool ko_owned=false,ko_helpers=false;
    assert(doa3_ko_profile(doa3_cloth_guest_read,NULL,&ko_owned,&ko_helpers));
    assert(!ko_owned&&ko_helpers);
    puts("expired KO cleanup precedes fresh camera install without increasing index PASS");
    Doa3AdoptionPlan proposal;counters();
    assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,120,&proposal));
#ifdef DOA3_MODE4_UNCANONICAL_NEGATIVE
    assert(!doa3_adoption_proposed_sources(&proposal));
    unsigned refused=999;assert(!xemu_doa3_adopt_transaction(120,&refused));
    assert(refused==999&&!stores&&!dirty&&!conversions&&!invalidations);
    puts("old uncanonicalized mode4 proposal refused before publication PASS");
    free(original);free(ram);return;
#else
    assert(doa3_adoption_proposed_sources(&proposal));
    unsigned accepted=999;assert(xemu_doa3_adopt_transaction(120,&accepted)&&accepted==120);
    fixture_word(DOA3_MODE4_BASE+0xaf7,1,1);counters();
    assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,120,&proposal));
    assert(doa3_adoption_proposed_sources(&proposal));
    assert(xemu_doa3_adopt_transaction(120,&accepted));
    uint32_t mask;bool installed;assert(doa3_mode4_profile(doa3_cloth_guest_read,NULL,&mask,&installed)&&!mask&&installed);
    puts("proposed checkpoint identity accepts owned and retained-native mode4 forms PASS");
    memcpy(ram,original,length);
#endif
    /* A fresh high-rate request during winner must first publish only the
     * legacy immutable bodies at native cadence, then install the complete
     * split-wait epoch. This exercises the aggregate, not just its subplanner. */
    counters();
    unsigned staged=999;
    assert(xemu_doa3_adopt_transaction(0,&staged)&&staged==0);
    for(unsigned i=0;i<sizeof(doa3_wait_helpers)/sizeof(doa3_wait_helpers[0]);i++)
        for(unsigned j=0;j<15;j++)fixture_word(doa3_wait_helpers[i].address+j,0x90,1);
    for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++)
        for(unsigned j=0;j<doa3_winner_helpers[i].size;j++)
            fixture_word(doa3_winner_helpers[i].address+j,0x90,1);
    for(unsigned i=0;i<3;i++)
        fixture_word(doa3_wait_callers[i].address,doa3_wait_callers[i].original,4);
    fixture_word(0x480b70,1,1);fixture_word(0x4a0474,3,4);
    fixture_word(0x4705c2,20,1);fixture_word(0x4917c8,20,4);
    fixture_word(0x4917cc,0xffffffff,4);
    uint32_t winner_fiber=0,winner_sp=0;
    assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,0x5e5a30,&winner_fiber));
    assert(doa3_wait_u32(doa3_cloth_guest_read,NULL,winner_fiber+12,&winner_sp));
    fixture_word(0x5e5a28,1,4);fixture_word(0x5e5a2c,1,4);
    fixture_word(0x5e5a34,0x79ce0,4);
    fixture_word(winner_sp+20,0x9e560,4);fixture_word(winner_sp+32,0x9e595,4);
    fixture_word(winner_sp+40,0x5e5a28,4);fixture_word(winner_sp+44,100,4);
    fixture_word(winner_sp+48,0x71cb7,4);fixture_word(winner_sp+52,1,4);
    counters();
    assert(xemu_doa3_adopt_transaction(120,&staged)&&staged==0);
    assert(doa3_wait_supported(doa3_cloth_guest_read,NULL));
    counters();
    assert(xemu_doa3_adopt_transaction(120,&staged)&&staged==120);
    assert(doa3_wait_supported(doa3_cloth_guest_read,NULL));
    puts("aggregate fresh winner native preparation then complete high upgrade PASS");
    memcpy(ram,original,length);
    Doa3AdoptionPlan stable;
    counters();
    assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,120,&stable));
    stage_observations=0;
    assert(!doa3_adoption_prepare(changing_stage_read,NULL,120,&stable));
    assert(stage_observations>4 && !stores && !dirty && !conversions && !invalidations);
    assert(!memcmp(ram,original,length));
    puts("changing-stage reader refused before stores");
    for (unsigned fps = 0; fps <= 120; fps = fps ? fps + 30 : 60) {
        memcpy(ram, original, length);
        counters();
        doa3_fps_validated = false;
        if (fps == 90) {
            Doa3AdoptionPlan proposed;
            Doa3AdoptionReadContext reads = {0};
            assert(doa3_adoption_prepare(doa3_adoption_guest_read, &reads, fps, &proposed));
            assert(doa3_adoption_proposed_sources(&proposed));
            proposed.full_overlay = true;
            assert(doa3_command_rate(doa3_adoption_read, &proposed) == fps);
            assert(doa3_locomotion_command_ready(doa3_adoption_read, &proposed));
            proposed.full_overlay = false;
            bool changed = false;
            for (unsigned i = 0; i < proposed.count; i++)
                if (proposed.bytes[i].address == doa3_locomotion_helpers[0].address) {
                    proposed.bytes[i].value ^= 1;
                    assert(!doa3_adoption_proposed_sources(&proposed));
                    proposed.bytes[i].value ^= 1;
                    changed = true;
                    break;
                }
            if (!changed) {
                /* Native preparation legitimately retained this body. Inject
                 * one corrupt intent to test the complete proposed image. */
                uint32_t a=doa3_locomotion_helpers[0].address;uint8_t b;
                assert(doa3_cloth_guest_read(NULL,a,&b,1));b^=1;
                proposed.code=true;doa3_adoption_write(&proposed,a,&b,1);assert(!proposed.failed);proposed.code=false;
                assert(!doa3_adoption_proposed_sources(&proposed));
                for(unsigned i=0;i<proposed.count;i++)if(proposed.bytes[i].address==a){proposed.bytes[i].value^=1;changed=true;break;}
                assert(doa3_adoption_proposed_sources(&proposed));
            }
            assert(changed);
            uint8_t saved[4];
            for (unsigned j = 0; j < 4; j++) {
                changed = false;
                for (unsigned i = 0; i < proposed.count; i++)
                    if (proposed.bytes[i].address == doa3_locomotion_callers[0].address + j) {
                        saved[j] = proposed.bytes[i].value;
                        proposed.bytes[i].value = doa3_locomotion_callers[0].original >> (8*j);
                        changed = true;
                        break;
                    }
                assert(changed);
            }
            assert(!doa3_adoption_proposed_sources(&proposed));
            for (unsigned j = 0; j < 4; j++)
                for (unsigned i = 0; i < proposed.count; i++)
                    if (proposed.bytes[i].address == doa3_locomotion_callers[0].address + j)
                        proposed.bytes[i].value = saved[j];
            assert(doa3_adoption_proposed_sources(&proposed));
            assert(!stores && !dirty && !conversions && !invalidations);
            puts("joint final-overlay source proof rejects dangling targets and corrupted helper intents before stores");
            counters();
        }
        unsigned effective = 999;
        XemuDoa3AdoptionStatus status =
            xemu_doa3_probe_adoption(fps, &effective);
        assert(status != XEMU_DOA3_ADOPTION_REFUSED);
        assert(!stores && !dirty && !conversions &&
               !invalidations && !doa3_fps_validated);
        counters();
        assert(xemu_doa3_adopt_transaction(fps, &effective));
        unsigned required = translates;
        assert(invalidations == 1 && doa3_fps_validated);
        counters();
        assert(xemu_doa3_probe_adoption(fps, &effective) ==
               XEMU_DOA3_ADOPTION_CLEAN);
        assert(!stores && !dirty && !conversions && !invalidations);
        assert(doa3_adoption_sources(doa3_cloth_guest_read, NULL));
        if (fps == 0) {
            hwaddr a, b;
            assert(!virt_to_phys(0x2fd558, &a) && !virt_to_phys(0x30a420, &b));
            uint32_t special = 0x3e99999a;
            memcpy(ram + a, &special, 4);
            memcpy(ram + b, &special, 4);
            counters();
            effective = 999;
            assert(xemu_doa3_probe_adoption(120, &effective) ==
                       XEMU_DOA3_ADOPTION_CLEAN &&
                   effective == 0);
            uint32_t ordinary = 0x3f800000;
            memcpy(ram + a, &ordinary, 4);
            effective = 999;
            assert(xemu_doa3_probe_adoption(120, &effective) ==
                       XEMU_DOA3_ADOPTION_CLEAN &&
                   effective == 0);
            special = 0x3e99999a;
            memcpy(ram + a, &special, 4);
            memcpy(ram + b, &ordinary, 4);
            effective = 999;
            assert(xemu_doa3_probe_adoption(120, &effective) ==
                       XEMU_DOA3_ADOPTION_CLEAN &&
                   effective == 0);
        }
        /* Every mapping failure must precede all stores, grid conversion, dirty
         * marking, ownership publication, and host-key invalidation. */
        memcpy(ram, original, length);
        for (unsigned fault = 1; fault <= required; fault++)
            for (unsigned flags = 0; flags <= 4;
                 flags = flags ? flags * 2 : 1) {
                counters();
                doa3_fps_validated = false;
                fail_map = fault;
                bad_flags = flags;
                effective = 999;
                assert(!xemu_doa3_adopt_transaction(fps, &effective));
                assert(effective == 999 && !stores && !dirty &&
                       !conversions && !invalidations && !doa3_fps_validated);
            }
        for (unsigned fault = 2; fault <= required; fault++) {
            counters();
            doa3_fps_validated = false;
            alias_map = fault;
            effective = 999;
            assert(!xemu_doa3_adopt_transaction(fps, &effective));
            assert(effective == 999 && !stores && !dirty &&
                   !conversions && !invalidations && !doa3_fps_validated);
        }
        assert(!memcmp(ram, original, length));
        printf("actual target%u: %u map points, mapping and alias refusals "
               "atomic\n",
               fps, required);
    }
    free(original);
    free(ram);
}
#define PACKET_COUNT(a) (sizeof(a) / sizeof((a)[0]))
static void exact_packet_ceilings(void)
{
    unsigned immutable_bytes=0, owner_bytes=0;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_tank_helpers);i++)owner_bytes+=doa3_tank_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_tank_sites);i++)owner_bytes+=doa3_tank_sites[i].size;
    assert(owner_bytes==265);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_cloth_tick_helpers);i++)owner_bytes+=doa3_cloth_tick_helpers[i].size;
    owner_bytes+=6; /* Exact original JLE/CS CALL instruction. */
    assert(owner_bytes==190);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_iron_helpers);i++)owner_bytes+=doa3_iron_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_iron_sites);i++)owner_bytes+=doa3_iron_sites[i].size;
    assert(owner_bytes==1397);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_glass_helpers);i++)owner_bytes+=doa3_glass_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_glass_sites);i++)owner_bytes+=doa3_glass_sites[i].size;
    assert(owner_bytes==711);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_fog_helpers);i++)owner_bytes+=doa3_fog_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_fog_sites);i++)owner_bytes+=doa3_fog_sites[i].size;
    assert(owner_bytes==699);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_genra_helpers);i++)owner_bytes+=doa3_genra_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_genra_sites);i++)owner_bytes+=doa3_genra_sites[i].size;
    assert(owner_bytes==322);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_blink_helpers);i++)owner_bytes+=doa3_blink_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_blink_sites);i++)owner_bytes+=doa3_blink_sites[i].size;
    assert(owner_bytes==956);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_debris_helpers);i++)owner_bytes+=doa3_debris_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_debris_sites);i++)owner_bytes+=doa3_debris_sites[i].size;
    assert(owner_bytes==590);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_bubble_helpers);i++)owner_bytes+=doa3_bubble_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_bubble_sites);i++)owner_bytes+=doa3_bubble_sites[i].size;
    assert(owner_bytes==89);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_oscillator_helpers);i++)owner_bytes+=doa3_oscillator_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_oscillator_sites);i++)owner_bytes+=doa3_oscillator_sites[i].size;
    assert(owner_bytes==394);immutable_bytes+=owner_bytes;
    owner_bytes=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_radial_helpers);i++)owner_bytes+=doa3_radial_helpers[i].size;
    for(unsigned i=0;i<PACKET_COUNT(doa3_radial_sites);i++)owner_bytes+=doa3_radial_sites[i].size;
    assert(owner_bytes==2193);immutable_bytes+=owner_bytes;
    assert(immutable_bytes==7806 && immutable_bytes<=DOA3_ADOPTION_BYTES);

    unsigned n = 0;
    for (unsigned i = 0; i < PACKET_COUNT(doa3_command_words); i++)
        n += doa3_command_words[i].size;
    assert(n == DOA3_COMMAND_WORD_BYTES);
    assert(15 * PACKET_COUNT(doa3_follow_helpers) +
           4 * PACKET_COUNT(doa3_follow_callers) == DOA3_FOLLOW_BYTES);
    n = 0;
    for (unsigned i = 0; i < PACKET_COUNT(doa3_ambient_helpers); i++)
        n += doa3_ambient_helpers[i].size;
    for (unsigned i = 0; i < PACKET_COUNT(doa3_ambient_callers); i++)
        n += doa3_ambient_callers[i].size;
    assert(n == DOA3_AMBIENT_BYTES);
    assert(DOA3_CAMERA_BYTES==4*(DOA3_CAMERA_WRITES-2)+2);
    n=0;for(unsigned i=0;i<PACKET_COUNT(doa3_crowd_sites);i++)n+=doa3_crowd_sites[i].size;
    assert(n==DOA3_CROWD_BYTES);
    unsigned changing=0;
    for(unsigned i=0;i<PACKET_COUNT(doa3_reticle_sites);i++) {
        bool changes=doa3_reticle_word(i,60)!=doa3_reticle_word(i,90)||
                     doa3_reticle_word(i,60)!=doa3_reticle_word(i,120);
        changing+=changes;
        if(!changes)assert(doa3_reticle_sites[i].kind==3);
    }
    assert(changing==11);
    n=4*changing+6*2;
    for(unsigned i=0;i<PACKET_COUNT(doa3_reticle_helpers);i++)n+=doa3_reticle_helpers[i].size;
    assert(n==DOA3_RETICLE_BYTES);

    n = 6;
    for (unsigned i = 0; i < PACKET_COUNT(doa3_hair_helpers); i++)
        n += doa3_hair_helpers[i].size;
    assert(n == DOA3_HAIR_BYTES);
    assert(15 * PACKET_COUNT(doa3_blend_helpers) + 8 == DOA3_BLEND_BYTES);
    n = 5; /* conservative caller ceiling: actual CALL operand is four */
    for (unsigned i = 0; i < PACKET_COUNT(doa3_wind_helpers); i++)
        n += doa3_wind_helpers[i].size;
    assert(n == DOA3_WIND_BYTES);
    n = 11; /* five-byte CALL and six-byte threshold instruction */
    for (unsigned i = 0; i < PACKET_COUNT(doa3_snow_ambient_helpers); i++)
        n += doa3_snow_ambient_helpers[i].size;
    assert(n == DOA3_SNOW_AMBIENT_BYTES);
    n = 17;
    for (unsigned i = 0; i < PACKET_COUNT(doa3_wind_scene_helpers); i++)
        n += doa3_wind_scene_helpers[i].size;
    assert(n == DOA3_WIND_SCENE_BYTES);
    n = 10;
    for (unsigned i = 0; i < PACKET_COUNT(doa3_wind_wisps_helpers); i++)
        n += doa3_wind_wisps_helpers[i].size;
    assert(n == DOA3_WIND_WISPS_BYTES);
}
int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    exact_packet_ceilings();
    assert(DOA3_ADOPTION_BYTES < 8192);
    basic();
    if (argc == 2)
        actual(argv[1]);
    return 0;
}
