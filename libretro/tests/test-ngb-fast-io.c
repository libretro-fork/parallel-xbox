/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual planner against private original source, not a mirrored model. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../patches/ngb/xemu-ngb-fast-io.h"
#include "../../patches/ngb/xemu-ngb-fps.h"
#define SITES NGB_FAST_IO_SITES
#define RAM_BYTES 0x1000000u
static uint8_t *ram;
static unsigned reads, writes, fail_read;
static bool readmem(void *opaque,uint32_t address,void *out,unsigned size)
{
    (void)opaque;
    if (++reads==fail_read || address>RAM_BYTES || size>RAM_BYTES-address) return false;
    memcpy(out,ram+address,size);return true;
}
static int fps_read(void *o,unsigned long a,void *out,unsigned n)
{return a<=UINT32_MAX && readmem(o,(uint32_t)a,out,n);}
static int fps_write(void *o,unsigned long a,const void *in,unsigned n)
{(void)o;if(a>RAM_BYTES||n>RAM_BYTES-a)return 0;memcpy(ram+a,in,n);return 1;}
static bool apply(bool enable)
{
    NgbFastIoPlan plan;
    if (!ngb_fast_io_plan(readmem,NULL,enable,&plan)) return false;
    for (unsigned i=0;i<plan.count;i++) {
        NgbFastIoIntent *p=&plan.writes[i];
        assert(p->address<=RAM_BYTES && p->size<=RAM_BYTES-p->address);
        memcpy(ram+p->address,p->bytes,p->size);writes++;
    }
    return true;
}
static void sites(bool owned)
{
    for (unsigned i=0;i<SITES;i++) memcpy(ram+ngb_fast_io_sites[i].address,
        owned?ngb_fast_io_sites[i].owned:ngb_fast_io_sites[i].original,
        ngb_fast_io_sites[i].size);
}
static void file_read(FILE *f,uint32_t offset,void *out,unsigned size)
{
    assert(!fseek(f,(long)offset,SEEK_SET));assert(fread(out,1,size,f)==size);
}
static void check_probe(void)
{
    uint8_t *h=ram+0x10000,*c=ram+0x10184;
    assert(ngb_fast_io_probe(h,0x178,c,0x1dc));
    assert(!ngb_fast_io_probe(h,0x177,c,0x1dc));
    assert(!ngb_fast_io_probe(h,0x178,c,0x1db));
    const unsigned header_fields[]={0,0x104,0x108,0x10c,0x118,0x11c,0x120,0x128};
    const unsigned cert_fields[]={0,4,8,0xa0,0xac};
    for (unsigned i=0;i<sizeof(header_fields)/sizeof(header_fields[0]);i++)
        for (unsigned j=0;j<4;j++) {unsigned at=header_fields[i]+j;h[at]^=1;assert(!ngb_fast_io_probe(h,0x178,c,0x1dc));h[at]^=1;}
    for (unsigned i=0;i<sizeof(cert_fields)/sizeof(cert_fields[0]);i++)
        for (unsigned j=0;j<4;j++) {unsigned at=cert_fields[i]+j;c[at]^=1;assert(!ngb_fast_io_probe(h,0x178,c,0x1dc));c[at]^=1;}
    uint8_t encoded[4];memcpy(encoded,h+0x128,4);
    uint32_t entry=NGB_FAST_IO_ENTRY;
    for (unsigned i=0;i<4;i++)h[0x128+i]=(uint8_t)(entry>>(8*i));
    assert(ngb_fast_io_probe(h,0x178,c,0x1dc));memcpy(h+0x128,encoded,4);
}
int main(int argc,char **argv)
{
    assert(argc==2 || argc==3);
    ram=calloc(1,RAM_BYTES);assert(ram);
    FILE *f=fopen(argv[1],"rb");assert(f);
    uint8_t header[0x178],section[56];file_read(f,0,header,sizeof(header));
    uint32_t count=ngb_io_u32(header+0x11c),table=ngb_io_u32(header+0x120)-0x10000;
    assert(count==16);file_read(f,0,ram+0x10000,ngb_io_u32(header+0x108));
    for (unsigned i=0;i<count;i++) {
        file_read(f,table+56*i,section,sizeof(section));
        uint32_t va=ngb_io_u32(section+4),raw=ngb_io_u32(section+12),size=ngb_io_u32(section+16);
        assert(va<=RAM_BYTES && size<=RAM_BYTES-va);file_read(f,raw,ram+va,size);
    }
    fclose(f);check_probe();
    NgbFastIoPlan plan;
    reads=0;assert(ngb_fast_io_plan(readmem,NULL,true,&plan)&&plan.count==SITES);
    unsigned total_reads=reads;
    for (unsigned i=0;i<SITES;i++) {
        assert(plan.writes[i].address==ngb_fast_io_sites[i].address);
        assert(plan.writes[i].size==ngb_fast_io_sites[i].size);
        assert(!memcmp(plan.writes[i].bytes,ngb_fast_io_sites[i].owned,plan.writes[i].size));
    }
    /* Independent guest fixture compares these production bytes with assembly. */
    if (argc==3) {
        FILE *out=fopen(argv[2],"wb");assert(out);
        for(unsigned i=0;i<SITES;i++)assert(fwrite(plan.writes[i].bytes,1,plan.writes[i].size,out)==plan.writes[i].size);
        assert(!fclose(out));
    }
    reads=writes=0;assert(apply(false)&&!reads&&!writes);
    for(unsigned state=0;state<2;state++) {
        sites(state!=0);
        for(unsigned i=1;i<=total_reads;i++) {reads=writes=0;fail_read=i;assert(!apply(true)&&!writes);}
        fail_read=0;
        for(unsigned i=0;i<20;i++)for(unsigned bit=0;bit<8;bit++) {
            ram[0xc0608c+i]=(uint8_t)(1u<<bit);writes=0;assert(!apply(true)&&!writes);ram[0xc0608c+i]=0;
        }
        for(unsigned i=0;i<sizeof(ngb_fast_io_sources)/sizeof(ngb_fast_io_sources[0]);i++)
            for(unsigned j=0;j<ngb_fast_io_sources[i].size;j++) {
                uint32_t address=ngb_fast_io_sources[i].address+j;
                ram[address]^=1;writes=0;assert(!apply(true)&&!writes);ram[address]^=1;
            }
        for(unsigned i=0;i<SITES;i++)for(unsigned j=0;j<ngb_fast_io_sites[i].size;j++) {
            uint32_t address=ngb_fast_io_sites[i].address+j;
            ram[address]^=1;writes=0;assert(!apply(true)&&!writes);ram[address]^=1;
        }
    }
    for(unsigned mask=1;mask<(1u<<SITES)-1;mask++) {
        for(unsigned i=0;i<SITES;i++) memcpy(ram+ngb_fast_io_sites[i].address,
            mask&(1u<<i)?ngb_fast_io_sites[i].owned:ngb_fast_io_sites[i].original,ngb_fast_io_sites[i].size);
        writes=0;assert(!apply(true)&&!writes);
    }
    sites(false);writes=0;assert(apply(true)&&writes==SITES);
    writes=0;assert(apply(true)&&!writes);reads=0;assert(apply(false)&&!reads&&!writes);
    for(unsigned i=0;i<SITES;i++)assert(!memcmp(ram+ngb_fast_io_sites[i].address,ngb_fast_io_sites[i].owned,ngb_fast_io_sites[i].size));
    /* Fresh executable after reset uses no retained host state. */
    sites(false);writes=0;assert(apply(false)&&!writes);assert(apply(true)&&writes==SITES);
    /* Both patch orders and a rate change retain independent code ownership. */
    sites(false);assert(ngb_fps_set(fps_read,fps_write,NULL,120));
    assert(ngb_fps_state(fps_read,NULL)==NGB_FPS_PATCHED);
    assert(ngb_fps_current(fps_read,NULL)==120);
    assert(!ngb_fps_pc_inside(NGB_FAST_IO_ENTRY));
    assert(ngb_fast_io_plan(readmem,NULL,true,&plan)&&plan.count==SITES);
    assert(apply(true));assert(ngb_fps_current(fps_read,NULL)==120);
    assert(ngb_fps_set(fps_read,fps_write,NULL,0));
    assert(ngb_fast_io_plan(readmem,NULL,true,&plan)&&!plan.count);
    assert(ngb_fps_set(fps_read,fps_write,NULL,90));
    assert(ngb_fps_current(fps_read,NULL)==90);
    assert(ngb_fast_io_plan(readmem,NULL,true,&plan)&&!plan.count);
    assert(ngb_fps_set(fps_read,fps_write,NULL,0));
    free(ram);printf("PASS NGB actual planner: probe, OFF/owned/reset, %u mixed states, source/site mutations, active worker, %u read faults per state\n",(1u<<SITES)-2,total_reads);
    return 0;
}
