/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define XD_AVAILABLE 1
#define TARGET_PAGE_BITS 12
#define TARGET_PAGE_SIZE 4096
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define TARGET_PAGE_ALIGN(x) (((x)+4095)&TARGET_PAGE_MASK)
#define CF_PCREL 1
#define CF_INVALID 2
#define MMU_INST_FETCH 2
#define BP_MEM_READ 1
typedef uint64_t vaddr;
typedef int64_t tb_page_addr_t;
typedef unsigned MMUAccessType;
typedef struct {unsigned unused;} CPUState;
typedef CPUState CPUArchState;
typedef struct {unsigned lg_page_size;} CPUTLBEntryFull;
typedef struct {uint64_t pc,cs_base;unsigned flags,cflags;} TCGTBCPUState;
typedef struct {uint64_t pc,cs_base;unsigned flags,cflags;tb_page_addr_t pages[2];} TranslationBlock;
struct tb_desc {TCGTBCPUState s;CPUArchState *env;tb_page_addr_t page_addr0;const void *host_pc;};
static unsigned mode,probes,watch,lookups;
static bool last_nonfault;
static tb_page_addr_t mapped;
static uint8_t bytes[4096];
static int cpu_mmu_index(CPUState*c,bool fetch){(void)c;assert(fetch);return 3;}
#define env_cpu(x) (x)
static unsigned tb_cflags(const TranslationBlock*t){return t->cflags;}
static tb_page_addr_t tb_page_addr0(const TranslationBlock*t){return t->pages[0];}
static tb_page_addr_t tb_page_addr1(const TranslationBlock*t){return t->pages[1];}
/* Transport flags represent RAM, readonlyRAM, MMIO, unmapped, nonexec, subpage.
 * Production helpers must preserve instruction-fetch/nonfault/watch semantics. */
static int probe_access_internal(CPUState*c,vaddr addr,unsigned size,unsigned access,
    int mmu,bool nonfault,void **host,CPUTLBEntryFull **full,unsigned ra,bool check)
{
    static CPUTLBEntryFull f;(void)c;(void)addr;
    assert(size==1&&access==MMU_INST_FETCH&&mmu==3&&!ra&&!check);probes++;last_nonfault=nonfault;
    f.lg_page_size=mode==5?11:12;*full=&f;
    *host=mode>=2&&mode<=4?NULL:bytes;
    if(nonfault)assert(!lookups);
    return mode>=2&&mode<=4?1:0;
}
static uint64_t qemu_ram_addr_from_host_nofail(void*p){assert(p==bytes);return mapped;}
static void mem_check_access_callback_ramaddr(CPUState*c,uint64_t p,unsigned n,unsigned access)
{(void)c;assert(p==((uint64_t)mapped&TARGET_PAGE_MASK)&&n==4096&&access==BP_MEM_READ);watch++;}
static tb_page_addr_t get_page_addr_code(CPUArchState *env,vaddr addr);
/* PRODUCTION */
static tb_page_addr_t get_page_addr_code(CPUArchState*env,vaddr addr)
{lookups++;return get_page_addr_code_hostp(env,addr,NULL);}
int main(void)
{
    CPUState cpu={0};unsigned cases=0;
    for(mode=0;mode<6;mode++) {
        probes=watch=lookups=0;void *p=(void*)1;mapped=0x9000;
        int flags=xd_tlb_probe(&cpu,0x20002000,MMU_INST_FETCH,3,&p);
        assert(probes==1&&!watch&&last_nonfault);
        if(mode>=2&&mode<=4){assert(flags&&!p);cases++;continue;}
        assert(!flags&&p==bytes);
        tb_page_addr_t pa=get_page_addr_code_hostp(&cpu,0x20002000,&p);
        assert(!last_nonfault);
        if(mode==5)assert(pa==-1&&!p&&!watch);
        else assert(pa==mapped&&p==bytes&&watch==1);
        cases++;
    }
    mode=0;
    for(unsigned split=0;split<8;split++)for(unsigned inverse=0;inverse<2;inverse++) {
        TranslationBlock tb={.pc=0x20002000-(split<2?split+1:split-1),.pages={0x5000,inverse?0x4000:0x9000}};
        struct tb_desc d={.s={.pc=tb.pc},.env=&cpu,.page_addr0=0x5000};
        probes=watch=lookups=0;mapped=tb.pages[1];
        assert(tb_lookup_cmp(&tb,&d)&&lookups==1&&watch==1);
        mapped^=0x10000;assert(!tb_lookup_cmp(&tb,&d));
        d.page_addr0=0x6000;lookups=0;assert(!tb_lookup_cmp(&tb,&d)&&!lookups);
        d.page_addr0=0x5000;tb.pages[1]=-1;assert(tb_lookup_cmp(&tb,&d)&&!lookups);
        cases+=4;
    }
    printf("CROSSPAGE_OWNERSHIP_PASS actual_probe_getcode_lookup cases=%u\n",cases);
}
