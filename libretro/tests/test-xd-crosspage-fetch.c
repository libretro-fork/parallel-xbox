/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual source fetch/lock helper, actual decoder and actual translator.
 * Transport stubs expose admission, page ownership and restart ordering. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include <sys/mman.h>
#include "xd-translate.h"
typedef uint64_t vaddr;
typedef int64_t tb_page_addr_t;
typedef struct {int unused;} CPUState;
typedef struct {uint64_t pc;} TCGTBCPUState;
typedef struct {tb_page_addr_t pages[2];} TranslationBlock;
static struct {sigjmp_buf jmp_trans;} context,*tcg_ctx=&context;
static XDConfig cfg;
static unsigned probes,fetches,locks,unlocks,mode;
static void *second;
static tb_page_addr_t physical2;
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_BITS 12
#define TARGET_PAGE_MASK (~UINT64_C(4095))
#define MMU_INST_FETCH 2
#define unlikely(x) (x)
#define cpu_env(x) (x)
static const XDConfig *xd_config(void){return &cfg;}
static tb_page_addr_t tb_page_addr0(TranslationBlock*t){return t->pages[0];}
static tb_page_addr_t tb_page_addr1(TranslationBlock*t){return t->pages[1];}
static void tb_set_page_addr1(TranslationBlock*t,tb_page_addr_t p){t->pages[1]=p;}
static void tb_unlock_page1(tb_page_addr_t a,tb_page_addr_t b)
{(void)a;assert(b!=-1);unlocks++;}
static void tb_lock_page1(tb_page_addr_t a,tb_page_addr_t b)
{(void)a;(void)b;locks++;if(mode==3)siglongjmp(tcg_ctx->jmp_trans,-3);}
static int cpu_mmu_index(CPUState*c,bool fetch){(void)c;assert(fetch);return 0;}
static int xd_tlb_probe(CPUState*c,vaddr p,int access,int mmu,void **host)
{(void)c;assert(p==0x20002000 && access==MMU_INST_FETCH && mmu==0);probes++;*host=second;return mode==1;}
static tb_page_addr_t get_page_addr_code_hostp(CPUState*c,vaddr p,void **host)
{(void)c;assert(p==0x20002000);fetches++;*host=second;return mode==2?-1:physical2;}
static uint64_t xxh3_64(const void *p,unsigned n,unsigned seed)
{const uint8_t*b=p;uint64_t h=seed;for(unsigned i=0;i<n;i++)h=h*131+b[i];return h;}
/* PRODUCTION */
int main(void)
{
    CPUState cpu={0};uint8_t first[15],output[XD_CODE_BOUND(1)];
    const uint8_t mov[]={0x89,0x50,0x24},fmul[]={0xd8,0x0c,0x85,0x48,0xf5,0x1b,0};
    unsigned positives=0,negatives=0;
    cfg.fp_fill.lo=1;cfg.tb_ret.lo=0x1000;cfg.fill.lo=0x2000;cfg.spill.lo=0x3000;
    second=mmap(NULL,8192,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);assert(second!=MAP_FAILED);
    assert(!mprotect((uint8_t*)second+4096,4096,PROT_NONE));
    for(unsigned kind=0;kind<2;kind++)for(unsigned cut=1;cut<(kind?sizeof(fmul):sizeof(mov));cut++)
    for(unsigned layout=0;layout<3;layout++)for(unsigned fault=0;fault<4;fault++) {
        const uint8_t *ins=kind?fmul:mov;unsigned len=kind?sizeof(fmul):sizeof(mov);
        memcpy(first,ins,cut);memcpy(second,ins+cut,len-cut);
        assert(!mprotect(second,4096,PROT_READ));
        TranslationBlock tb={{0x5000,-1}};TCGTBCPUState s={0x20002000-cut};
        XDBlock b={0};uint64_t hash=0;mode=fault;physical2=layout==0?0x6000:layout==1?0x4000:0x5000;
        probes=fetches=locks=unlocks=0;b.code=first;b.code_len=cut;b.pc=s.pc;b.fp=XD_FP_X87;
        b.max_insns=1;b.out=output;b.out_addr.lo=0x100000;b.same_page_only=1;
        int n=xd_gen_code_cross_page(&cpu,&tb,s,&b,&hash);
        if(layout==2 && (fault==0||fault==3)) {
            assert(n==0 && tb.pages[1]==-1 && probes==1 && fetches==1 && !locks&&!unlocks);
            negatives++;
        } else if(!fault) {
            assert(n==1 && b.guest_len==len && b.code==first && b.code_len==cut);
            assert(tb.pages[1]==physical2 && probes==1 && fetches==1 && locks==1 && !unlocks);
            assert(hash==xxh3_64(ins,len,0));positives++;
            xd_drop_code_page1(&tb);assert(tb.pages[1]==-1 && unlocks==1);
        } else if(fault==3) {
            assert(n==-3 && tb.pages[1]==physical2 && locks==1);negatives++;
            /* Stock restart owns the dependency after the ordering longjmp. */
            mode=0;assert(xd_gen_code_cross_page(&cpu,&tb,s,&b,&hash)==1);
            assert(locks==1);xd_drop_code_page1(&tb);
        } else {assert(n==0 && tb.pages[1]==-1);assert(fault!=1 || !fetches);negatives++;}
        assert(!mprotect(second,4096,PROT_READ|PROT_WRITE));
    }
    /* Unsupported first byte never probes an optional second code page. */
    for(unsigned byte=0;byte<256;byte++) {
        unsigned length=0;uint8_t op=byte;
        if(xd_first_insn_probe(&cfg,&op,1,0x20001fff,XD_FP_X87,&length)!=XD_DECODE_UNSUPPORTED)continue;
        TranslationBlock tb={{0x5000,0x6000}};TCGTBCPUState s={0x20001fff};XDBlock b={0};uint64_t hash=0;
        b.code=&op;b.code_len=1;b.pc=s.pc;mode=1;probes=fetches=locks=unlocks=0;
        assert(!xd_gen_code_cross_page(&cpu,&tb,s,&b,&hash));
        assert(!probes&&!fetches&&tb.pages[1]==-1&&unlocks==1);negatives++;
    }
    /* No wrapped next-page access, even if an incomplete opcode is present. */
    for(unsigned bad=0;bad<2;bad++) {
        uint8_t bytes[]={bad?0xd8:0xc7,bad?0x0c:0xc8};
        unsigned length=0xdead;int caps=0;
        assert(xd_first_insn_probe(&cfg,bytes,2,0x20001ffe,caps,&length)==XD_DECODE_UNSUPPORTED);
        assert(length==0xdead);
        TranslationBlock tb={{0x5000,-1}};TCGTBCPUState s={0x20001ffe};XDBlock b={0};uint64_t hash=0;
        b.code=bytes;b.code_len=2;b.pc=s.pc;b.fp=caps;probes=fetches=locks=unlocks=0;
        assert(!xd_gen_code_cross_page(&cpu,&tb,s,&b,&hash));
        assert(!probes&&!fetches&&!locks&&!unlocks);negatives++;
    }
    {
        uint8_t op=0x89;TranslationBlock tb={{0x5000,0x6000}};
        TCGTBCPUState s={UINT32_MAX};XDBlock b={0};uint64_t hash=0;
        b.code=&op;b.code_len=1;b.pc=UINT32_MAX;probes=fetches=locks=unlocks=0;
        assert(!xd_gen_code_cross_page(&cpu,&tb,s,&b,&hash));
        assert(!probes&&!fetches&&tb.pages[1]==-1&&unlocks==1);negatives++;
    }
    /* Architectural 15-byte limit: sixteen prefixes never request byte16. */
    {
        uint8_t prefix[16];unsigned length=0;memset(prefix,0x66,sizeof(prefix));
        assert(xd_first_insn_probe(&cfg,prefix,15,0x20001fff,0,&length)==XD_DECODE_UNSUPPORTED);
        assert(xd_first_insn_probe(&cfg,prefix,16,0x20001fff,0,&length)==XD_DECODE_UNSUPPORTED);
        prefix[14]=0x90;
        assert(xd_first_insn_probe(&cfg,prefix,15,0x20001fff,0,&length)==XD_DECODE_SUPPORTED&&length==15);
        negatives+=3;
    }
    printf("CROSSPAGE_FETCH_PASS positive=%u refusal_restart=%u actual_source_helpers=2\n",positives,negatives);
    munmap(second,8192);
}
