/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual invalidator and computed-cache generation functions. Transport and
 * hash-table primitives are bounded single-thread adapters, not a VM model. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "xd-translate.h"
#define XD_AVAILABLE 1
#define XD_RET_BITS 16
#define XEMU_TB_CF_ANY 0x80000000u
#define CF_INVALID 0x4000u
#define CF_PCREL 0x20000u
#define XD_RET_W(id) xd_ret_cache[2*XD_RET_IDS-1-(id)]
#define XD_RET_T(i) xd_ret_cache[2*XD_RET_IDS+(i)]
#define XD_TCG_W(id) XD_RET_W(XD_RET_IDS+(id))
typedef uint64_t vaddr;
typedef uint64_t tb_page_addr_t;
typedef int64_t retro_atomic_64_t;
typedef struct TranslationBlock {
    uint32_t cflags,flags;uint64_t pc,cs_base,page0;
    uint16_t xd_entry; uint8_t xd_fp,xd_ret; unsigned jmp_lock;
    struct {void *ptr;} tc;
} TranslationBlock;
static retro_atomic_64_t xd_ret_cache[2*XD_RET_IDS+4*(1u<<XD_RET_BITS)];
static uint8_t xd_ret_pages[1u<<17];
static uint32_t xd_ret_flags[XD_RET_IDS];
static int xd_ret_ids,xd_active;
static struct {unsigned purges,tcg_purges,forgets;} xd_stats;
static struct {int htable,inv_htable;} tb_ctx;
static unsigned removes,inserts,unlinks,page_removes,jmp_removes,ordinary_invalidations;
static int remove_present=1;
#define retro_atomic_fetch_add_64(p,v) __atomic_fetch_add((p),(v),__ATOMIC_SEQ_CST)
#define retro_atomic_store_relaxed_64(p,v) __atomic_store_n((p),(v),__ATOMIC_RELAXED)
#define retro_atomic_store_release_64(p,v) __atomic_store_n((p),(v),__ATOMIC_RELEASE)
#define retro_atomic_load_acquire_64(p) __atomic_load_n((p),__ATOMIC_ACQUIRE)
static void (*fence_hook)(void);
#define retro_atomic_thread_fence_seq_cst() do { \
 __atomic_thread_fence(__ATOMIC_SEQ_CST); \
 if (fence_hook) { void (*hook)(void)=fence_hook; fence_hook=NULL; hook(); } \
} while (0)
#define retro_atomic_store_relaxed_int(p,v) (*(p)=(v))
static uint32_t xd_block_pc(const TranslationBlock*t){return (uint32_t)t->pc;}
static uint32_t tb_cflags(const TranslationBlock*t){return t->cflags;}
static tb_page_addr_t tb_page_addr0(const TranslationBlock*t){return t->page0;}
static void assert_memory_lock(void){}
static void qemu_spin_lock(unsigned*p){assert(!*p);*p=1;}
static void qemu_spin_unlock(unsigned*p){assert(*p);*p=0;}
static uint32_t tb_hash_func(tb_page_addr_t p,uint64_t pc,uint32_t flags,uint64_t cs,uint32_t cf){(void)p;(void)pc;(void)flags;(void)cs;assert(!(cf&CF_INVALID));return 17;}
static bool qht_remove(int*h,TranslationBlock*t,uint32_t hash){assert(h==&tb_ctx.htable&&hash==17&&(t->cflags&CF_INVALID));removes++;return remove_present;}
static void qht_insert(int*h,TranslationBlock*t,uint32_t hash,void**old){assert(h==&tb_ctx.inv_htable&&t&&hash==17);inserts++;*old=NULL;}
static void tb_kept_twice(TranslationBlock*a,void*b){(void)a;(void)b;assert(0);}
static void tb_remove(TranslationBlock*t){assert(t->cflags&CF_INVALID);page_removes++;}
static void tb_jmp_cache_inval_tb(TranslationBlock*t,bool*flush){(void)flush;assert(t->cflags&CF_INVALID);ordinary_invalidations++;}
static void tb_remove_from_jmp_list(TranslationBlock*t,int n){assert(t&&(n==0||n==1));jmp_removes++;}
static void tb_jmp_unlink(TranslationBlock*t){assert(t);unlinks++;}
void xd_tcg_cache_forget(const TranslationBlock *tb);
/* PRODUCTION */
static TranslationBlock *race_tb;
static void invalidate_at_fence(void){do_tb_phys_invalidate(race_tb,false,false,NULL);}
static void publish_at_fence(void){xd_tcg_cache_put(XD_TCG_W(0),race_tb->pc,xd_ret_flags[0],race_tb);}
static void reset(void){
 fence_hook=NULL;
 memset(xd_ret_cache,0,sizeof(xd_ret_cache));memset(xd_ret_pages,0,sizeof(xd_ret_pages));
 memset(&xd_stats,0,sizeof(xd_stats));xd_ret_ids=2;xd_ret_flags[0]=0x1234;xd_ret_flags[1]=0x5678;
 for(unsigned i=0;i<2*XD_RET_IDS;i++)XD_RET_W(i)=((uint64_t)(i%XD_RET_IDS)<<56)|((uint64_t)7<<32);
 removes=inserts=unlinks=page_removes=jmp_removes=ordinary_invalidations=0;remove_present=1;xd_active=1;
}
static int64_t *pair(uint32_t pc,unsigned id,int second){return &XD_RET_T(2*((second?1u<<XD_RET_BITS:0)+XD_RET_INDEX(pc,id,XD_RET_BITS)));}
static bool second_hit(uint32_t pc,unsigned id){return (uint64_t)pair(pc,id,1)[0]==(pc|(uint64_t)XD_TCG_W(id));}
/* a direct block's entry, which the other half's retirement leaves */
static void first_put(uint32_t pc,void*code){int64_t*e=pair(pc,0,0);e[0]=pc|(uint64_t)XD_RET_W(0);e[1]=(uintptr_t)code;}
static bool first_hit(uint32_t pc){return (uint64_t)pair(pc,0,0)[0]==(pc|(uint64_t)XD_RET_W(0));}
int main(void){
 unsigned cases=0;uint8_t code[64]={0};
 for(unsigned relative=0;relative<2;relative++)for(unsigned reusable=0;reusable<2;reusable++){
  reset();TranslationBlock tcg={.pc=0x3f0ffe,.page0=0x390ffe,.cflags=relative?CF_PCREL:0,.tc={code}};
  uint32_t aliases[2]={0x3f0ffe,0x2f0ffe};
  for(unsigned i=0;i<2;i++){xd_tcg_cache_put((uint64_t)XD_TCG_W(0),aliases[i],xd_ret_flags[i],&tcg);assert(second_hit(aliases[i],i));assert((uintptr_t)pair(aliases[i],i,1)[1]==(uintptr_t)code);}
  int64_t old_pointer=pair(aliases[0],0,1)[1];uint64_t gen=(uint64_t)XD_TCG_W(0),kept_gen=(uint64_t)XD_RET_W(0);bool flush=false;
  first_put(0x1b7ffa,code);
  /* The full-ROM test supplies actual physical-page selection. */
  do_tb_phys_invalidate(&tcg,true,reusable,&flush);
  assert(tcg.cflags&CF_INVALID);assert(xd_stats.tcg_purges==1&&!xd_stats.purges&&xd_stats.forgets==0);
  assert((uint64_t)XD_RET_W(0)==kept_gen&&first_hit(0x1b7ffa));
  assert((uint64_t)XD_TCG_W(0)!=gen&&!second_hit(aliases[0],0)&&!second_hit(aliases[1],1));
  /* Bytes/pointers need not be overwritten: generation retires their lends. */
  assert(pair(aliases[0],0,1)[1]==old_pointer);
  assert(removes==1&&inserts==reusable&&page_removes==1&&ordinary_invalidations==1&&jmp_removes==2&&unlinks==1);cases++;
 }
 reset();TranslationBlock direct={.pc=0x1b7ffa,.page0=0x1b7ffa,.xd_entry=8,.xd_ret=0,.tc={code}};
 int64_t *first=pair((uint32_t)direct.pc,0,0);first[0]=direct.pc|(uint64_t)XD_RET_W(0);first[1]=(uintptr_t)code+8+XD_FLAGS_SIZE;
 uint64_t gen=(uint64_t)XD_RET_W(0);do_tb_phys_invalidate(&direct,false,false,NULL);
 assert(xd_stats.forgets==1&&!xd_stats.purges&&!xd_stats.tcg_purges&&!first[0]&&(uint64_t)XD_RET_W(0)==gen);cases++;
 reset();xd_active=0;TranslationBlock inactive={.pc=0x1000,.page0=0x1000,.xd_ret=0xFE,.tc={code}};gen=(uint64_t)XD_TCG_W(0);
 do_tb_phys_invalidate(&inactive,false,false,NULL);assert(!xd_stats.purges&&!xd_stats.tcg_purges&&(uint64_t)XD_TCG_W(0)==gen);cases++;
 reset();TranslationBlock tcg={.pc=0x3f0ffe,.page0=0x390ffe,.cflags=CF_PCREL,.tc={code}};
 tcg.xd_ret=0xFE;
 for(unsigned i=0;i<2*XD_RET_IDS;i++)XD_RET_W(i)=((uint64_t)(i%XD_RET_IDS)<<56)|UINT64_C(0xffffff00000000);
 pair(0x3f0ffe,0,1)[0]=UINT64_C(0xffffff003f0ffe);pair(0x1b7ffa,0,0)[0]=UINT64_C(0xffffff001b7ffa);
 do_tb_phys_invalidate(&tcg,false,false,NULL);
 for(unsigned i=0;i<XD_RET_IDS;i++)assert((uint64_t)XD_TCG_W(i)==(uint64_t)i<<56);
 assert(!pair(0x3f0ffe,0,1)[0]&&first_hit(0x1b7ffa));
 /* ... and the whole table's: the wrapped half starts again, the other goes on */
 xd_ret_cache_purge();
 for(unsigned i=0;i<XD_RET_IDS;i++)assert((uint64_t)XD_RET_W(i)==(uint64_t)i<<56&&(uint64_t)XD_TCG_W(i)==((uint64_t)i<<56|(uint64_t)1<<32));
 assert(!pair(0x1b7ffa,0,0)[0]);cases++;
 /* Never-published active TCG owners must leave every generation intact. */
 reset();TranslationBlock never={.pc=0x2222,.xd_ret=0xFF,.tc={code}};
 gen=XD_TCG_W(0);do_tb_phys_invalidate(&never,false,false,NULL);
 assert(!xd_stats.tcg_purges && (uint64_t)XD_TCG_W(0)==gen);cases++;
 /* Publication after completed invalidation must never expose a usable key. */
 reset();TranslationBlock late={.pc=0x3333,.xd_ret=0xFF,.xd_fp=0xA5,.tc={code}};
 do_tb_phys_invalidate(&late,false,false,NULL);
 xd_tcg_cache_put(XD_TCG_W(0),late.pc,xd_ret_flags[0],&late);
 assert(!second_hit(late.pc,0)&&late.xd_ret==0xFE&&late.xd_fp==0xA5);cases++;
 /* Publication completes its key before invalidator runs at paired fence. */
 reset();TranslationBlock racing={.pc=0x6633,.xd_ret=0xFF,.tc={code}};
 race_tb=&racing;fence_hook=invalidate_at_fence;
 xd_tcg_cache_put(XD_TCG_W(0),racing.pc,xd_ret_flags[0],&racing);
 assert(!fence_hook&&(racing.cflags&CF_INVALID)&&!second_hit(racing.pc,0));cases++;
 /* CF_INVALID is already set when publication interleaves at retire fence. */
 reset();racing=(TranslationBlock){.pc=0x7733,.xd_ret=0xFF,.tc={code}};
 race_tb=&racing;fence_hook=publish_at_fence;
 do_tb_phys_invalidate(&racing,false,false,NULL);
 assert(!fence_hook&&racing.xd_ret==0xFE&&!second_hit(racing.pc,0)&&xd_stats.tcg_purges==1);cases++;
 /* Retained resurrection preserves marker and invalidates subsequent aliases. */
 reset();TranslationBlock kept={.pc=0x4444,.xd_ret=0xFF,.tc={code}};
 xd_tcg_cache_put(XD_TCG_W(0),kept.pc,xd_ret_flags[0],&kept);
 do_tb_phys_invalidate(&kept,false,true,NULL);assert(kept.xd_ret==0xFE);
 kept.cflags &= ~CF_INVALID;gen=XD_TCG_W(0);
 xd_tcg_cache_put(gen,0x554444,xd_ret_flags[1],&kept);
 assert(second_hit(0x554444,1));do_tb_phys_invalidate(&kept,false,true,NULL);
 assert(xd_stats.tcg_purges==2&&!second_hit(0x554444,1));cases++;
 /* An already-stale generation cannot become a live lookup. */
 reset();TranslationBlock stale={.pc=0x5555,.xd_ret=0xFF,.tc={code}};
 gen=XD_TCG_W(0);xd_ret_cache_purge();
 xd_tcg_cache_put(gen,stale.pc,xd_ret_flags[0],&stale);
 assert(!second_hit(stale.pc,0));cases++;
 printf("TCG_CACHE_INVALIDATION_PASS actual_invalidator_raw_pointer_generation cases=%u\n",cases);
 return 0;
}
