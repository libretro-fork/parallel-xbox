/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
#include <sys/types.h>
#define MIN(a,b) ((a)<(b)?(a):(b))
enum {NV_PFIFO_CACHE1_DMA_GET,NV_PFIFO_CACHE1_DMA_STATE,NV_PFIFO_CACHE1_DMA_DCOUNT};
#define NV_PFIFO_CACHE1_DMA_STATE_METHOD 0x00001FFCu
#define NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT 0x1FFC0000u
#define NV_PFIFO_CACHE1_DMA_STATE_METHOD_TYPE_INC 0
/* the rest of the register, kept as it is */
#define STATE_REST 0xE000E001u
#define SET_MASK(v,m,x) ((v)=((v)&~(m))|(((uint32_t)(x)<<__builtin_ctz(m))&(m)))
struct Device {uint32_t get,method,count,dcount;unsigned calls,writes;ssize_t result;};
static uint32_t pfifo_reg_r(struct Device*d,unsigned reg){
    if(reg==NV_PFIFO_CACHE1_DMA_STATE)return STATE_REST|d->method<<2|d->count<<18;
    assert(reg==NV_PFIFO_CACHE1_DMA_DCOUNT);return d->dcount;}
static void pfifo_reg_w(struct Device*d,unsigned reg,uint32_t value){
    d->writes++;
    if(reg==NV_PFIFO_CACHE1_DMA_GET)d->get=value;
    else if(reg==NV_PFIFO_CACHE1_DMA_DCOUNT)d->dcount=value;
    else {assert(reg==NV_PFIFO_CACHE1_DMA_STATE&&(value&STATE_REST)==STATE_REST);
        d->method=(value&NV_PFIFO_CACHE1_DMA_STATE_METHOD)>>2;
        d->count=(value&NV_PFIFO_CACHE1_DMA_STATE_METHOD_COUNT)>>18;}}
static ssize_t pfifo_run_puller(struct Device*d,uint32_t entry,uint32_t word,uint32_t*ptr,size_t available,size_t lookahead){d->calls++;return d->result;}
static void run(struct Device*d,unsigned method_type)
{
    for(unsigned pass=0;pass<4;pass++) {
        uint32_t dma_get_v=d->get+4,dma_state=pfifo_reg_r(d,NV_PFIFO_CACHE1_DMA_STATE);
        uint32_t method=d->method<<2,method_count=d->count;
        uint32_t method_entry=0,word=0,*word_ptr=&word;
        size_t num_words_available=d->count;
/* PRODUCTION */
        pfifo_reg_w(d,NV_PFIFO_CACHE1_DMA_GET,dma_get_v);
        if(d->result>0)break;
    }
}
int main(void)
{
 unsigned cases=0;
 for(unsigned inc=0;inc<2;inc++)
 for(unsigned count=1;count<=64;count++)
 for(int n=-1;n<=(int)count;n++) {
    struct Device d={.get=0x100,.method=0x40,.count=count,.dcount=7,.result=n};
    run(&d,inc);
    assert(d.calls==1);
    assert(d.get==(n>0?0x100+4*(unsigned)n:0x100));
    assert(d.count==(n>0?count-(unsigned)n:count));
    assert(d.dcount==(n>0?7+(unsigned)n:7));
    assert(d.method==(n>0&&!inc?0x40+(unsigned)n:0x40));
    assert(d.writes==(n>0?3u:0u));
    if(n==0){d.result=1;run(&d,inc);assert(d.calls==2&&d.get==0x104&&d.count==count-1);}
    cases++;
 }
 printf("PASS: %u PFIFO no-progress/retry/accounting cases\n",cases);
 return 0;
}
