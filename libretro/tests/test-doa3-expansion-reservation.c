/* Firmware-free transport tests; optional original XBE enables the exact
 * retail source/allocator-call fixture. No allocator implementation is mocked
 * as an ownership proof: the kernel call still needs native qualification. */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#define DOA3_RESERVATION_TEST
#define CPU_NB_REGS 8
#define R_EAX 0
#define R_ESP 4
#define R_CS 1
#define R_SS 2
#define CR0_PG_MASK 0x80000000u
#define CR4_PAE_MASK 32
#define CR4_PSE_MASK 16
#define HF_CPL_MASK 3
#define HF_CS32_MASK 16
#define HF_SS32_MASK 32
#define HF_FPU_PC_MASK 0x100
#define MEMTXATTRS_UNSPECIFIED 0
#define MEMTX_OK 0
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MACHINE(x) (x)
typedef uint32_t target_ulong;
typedef struct CPUX86State {
    uint32_t regs[8],cr[5],hflags,eip,eflags;
    struct { uint32_t base; } segs[6];
    uint32_t fpstt; uint8_t fpbytes[800]; uint32_t xemu_host_mxcsr;
    uint64_t opmask_regs[8];
} CPUX86State;
typedef struct CPUState { CPUX86State env; } CPUState;
#include "patches/doa3/xemu-doa3-expansion-reservation.h"
/* Transport fixture uses its existing synthetic allocator target; genuine
 * private-MM ownership is proved separately by native-kernel fixtures. */
uint32_t xemu_doa3_kernel_allocator(void) { return 0x80011000; }
bool xemu_doa3_kernel_pending(void) { return false; }
bool xemu_doa3_kernel_allocation(uint32_t physical,uint32_t bytes)
{ return physical==0x04000000 && bytes==0x01010000; }
static CPUState *first_cpu;
#define X86_CPU(x) (x)
typedef struct MemoryRegion { unsigned dummy; } MemoryRegion;
typedef struct { MemoryRegion *mr; uint64_t size; } MemoryRegionSection;
static uint8_t *ram;
static MemoryRegion mr;
static bool ram_device;
static struct { uint32_t ram_size; } machine;
static int address_space_memory;
static jmp_buf escaped;
static unsigned writes;
static unsigned publications;
static bool publish(uint32_t p,uint32_t n)
{
    assert(p==0x04000000 && n==0x01010000);
    assert(!xemu_doa3_expansion_pending());
    publications++;return true;
}
static uint32_t ldl_le_p(const void *p) { const uint8_t *b=p;return b[0]|b[1]<<8|b[2]<<16|(uint32_t)b[3]<<24; }
static uint16_t lduw_le_p(const void *p) { const uint8_t *b=p;return b[0]|b[1]<<8; }
static void stl_le_p(void *p,uint32_t x) { uint8_t *b=p;for(unsigned i=0;i<4;i++)b[i]=x>>(8*i); }
static __typeof__(machine) *qdev_get_machine(void) { return &machine; }
static MemoryRegion *get_system_memory(void) { return &mr; }
static MemoryRegionSection memory_region_find(MemoryRegion *m,uint32_t p,size_t n)
{ (void)m;return (MemoryRegionSection){p<=0x08000000 && n<=0x08000000-p?&mr:NULL,n}; }
static bool memory_region_is_ram(MemoryRegion *m) { return m==&mr; }
static bool memory_region_is_rom(MemoryRegion *m) { (void)m;return false; }
static bool memory_region_is_ram_device(MemoryRegion *m) { (void)m;return ram_device; }
static void memory_region_unref(MemoryRegion *m) { (void)m; }
static uint64_t int128_get64(uint64_t n) { return n; }
static int address_space_read(void *s,uint32_t p,int a,void *b,size_t n)
{ (void)s;(void)a;memcpy(b,ram+p,n);return 0; }
static int address_space_write(void *s,uint32_t p,int a,const void *b,size_t n)
{ (void)s;(void)a;memcpy(ram+p,b,n);writes++;return 0; }
static uint32_t cpu_compute_eflags(CPUX86State *e) { return e->eflags; }
static void cpu_load_eflags(CPUX86State *e,uint32_t f,uint32_t mask)
{ e->eflags=(e->eflags&~mask)|(f&mask); }
static void cpu_loop_exit_noexc(CPUState *c) { (void)c;longjmp(escaped,1); }
/* Standalone reservation transport has no motion suspension owner. The
 * motion-runtime fixture includes its real implementation instead. */
#ifndef DOA3_MOTION_RUNTIME_FIXTURE
bool xemu_doa3_motion_asset_suspended(void){return false;}
#endif
#include "patches/doa3/xemu-doa3-expansion-reservation.inc"

static void setup(CPUState *c)
{
    memset(ram,0,0x08000000);memset(c,0,sizeof(*c));
    xemu_doa3_expansion_reset();machine.ram_size=0x08000000;
    ram_device=false;
    first_cpu=c;xemu_doa3_expansion_set_reservation_required(true);
    c->env.cr[0]=CR0_PG_MASK;c->env.cr[3]=0xf000;c->env.cr[4]=CR4_PSE_MASK;
    c->env.hflags=HF_CS32_MASK|HF_SS32_MASK|HF_FPU_PC_MASK;
    for(unsigned i=0;i<32;i++)stl_le_p(ram+0xf000+i*4,i*0x400000+0x83);
    stl_le_p(ram+0xf000+512*4,0x02000083);
    for(unsigned i=0;i<16;i++)stl_le_p(ram+0xf000+(528+i)*4,0x04000083+i*0x400000);
    c->env.regs[R_ESP]=0x03fff008;c->env.eflags=0x246;
    memset(c->env.fpbytes,0xa7,sizeof(c->env.fpbytes));
}
static void load_xbe(const char *path)
{
    if (!path) {
        uint8_t *h=ram+0x10000;
        stl_le_p(h,0x48454258);stl_le_p(h+0x104,0x10000);
        stl_le_p(h+0x108,0xa3c);stl_le_p(h+0x10c,0xc21500);
        stl_le_p(h+0x118,0x10178);stl_le_p(h+0x128,0xa8ea060e);
        stl_le_p(ram+0x10178+8,0x54430001);
        const uint8_t entry[]={
            0xa1,0x14,0x59,0x21,0,0x2b,0x05,0x04,0x59,0x21,0,0x8b,0x0d,0x08,
            0x59,0x21,0,0x56,0x8d,0x44,0x08,0x0f,0x57,0x83,0xe0,0xf0,0x6a,
            0xfc,0x59,0x83,0xc0,0x04};
        const uint8_t wrapper[]={
            0x55,0x8b,0xec,0x8b,0x45,0x0c,0x83,0xf8,0xff,0x8b,0x4d,0x08,
            0x74,0x0c,0x83,0x65,0x10,0,0x8b,0xd0,0x8d,0x44,0x01,0xff,0xeb,
            0x05,0x33,0xd2,0x83,0xc8,0xff,0x56,0xff,0x75,0x14,0xff,0x75,
            0x10,0x50,0x52,0x51,0xff,0x15,0x64,0xd1,0x1e,0,0x8b,0xf0,
            0x85,0xf6,0x75,0x07,0x6a,0x08,0xe8,0xf5,0x11,0,0,0x8b,0xc6,
            0x5e,0x5d,0xc2,0x10,0};
        memcpy(ram+DOA3_EXPANSION_ENTRY,entry,sizeof(entry));
        memcpy(ram+0x163e5b,wrapper,sizeof(wrapper));
    } else {
    FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long z=ftell(f);
    assert(z>0 && z<0x02000000);rewind(f);uint8_t *b=malloc(z);assert(b);
    assert(fread(b,1,z,f)==(size_t)z);fclose(f);
    uint32_t n=ldl_le_p(b+0x11c),t=ldl_le_p(b+0x120)-0x10000;
    assert(n<64 && t+n*56< (unsigned long)z);
    memcpy(ram+0x10000,b,ldl_le_p(b+0x108));
    for(unsigned i=0;i<n;i++) {
        uint8_t *s=b+t+i*56;uint32_t va=ldl_le_p(s+4),raw=ldl_le_p(s+12),len=ldl_le_p(s+16);
        assert(raw+len<=(unsigned long)z && va+len<0x02000000);memcpy(ram+va,b+raw,len);
    }
    free(b);
    }
    uint8_t *k=ram+0x02010000;
    k[0]='M';k[1]='Z';stl_le_p(k+0x3c,0x80);stl_le_p(k+0x80,0x4550);
    k[0x80+24]=0x0b;k[0x80+25]=1;
    stl_le_p(k+0x80+24+56,0x10000);stl_le_p(k+0x80+24+96,0x200);
    stl_le_p(k+0x200+16,1);stl_le_p(k+0x200+20,366);stl_le_p(k+0x200+28,0x300);
    stl_le_p(k+0x300+165*4,0x1000);stl_le_p(ram+0x1ed164,0x80011000);
}
static bool enter(CPUState *c)
{
    if(!setjmp(escaped)) {
        xemu_doa3_expansion_entry(c,DOA3_EXPANSION_ENTRY);return false;
    }
    return true;
}
int main(int argc,char **argv)
{
    ram=malloc(0x08000000);assert(ram);static CPUState c;setup(&c);uint32_t pa;
    assert(translate(&c.env,0x84000000,true,&pa) && pa==0x04000000);
    stl_le_p(ram+0xf000+528*4,0x04000081);
    assert(translate(&c.env,0x84000000,false,&pa));
    assert(!translate(&c.env,0x84000000,true,&pa));
    stl_le_p(ram+0xf000+528*4,0x1000|3);
    stl_le_p(ram+0x1000,0x04000001);
    assert(!translate(&c.env,0x84000000,true,&pa));
    c.env.cr[4]|=CR4_PAE_MASK;assert(!translate(&c.env,0x84000000,false,&pa));
    const char *xbe=argc>1?argv[1]:NULL;
    {
        setup(&c);load_xbe(xbe);uint32_t target=0;
        assert(identity(&c.env,&target) && target==0x80011000);
        uint8_t oldstack[24];memset(ram+c.env.regs[R_ESP]-24,0x96,24);
        memcpy(oldstack,ram+c.env.regs[R_ESP]-24,24);
        CPUX86State before=c.env;
        xemu_doa3_expansion_configure(true,0x08000000);writes=0;
        xemu_doa3_expansion_set_publisher(publish);publications=0;
        if(!setjmp(escaped)) {xemu_doa3_expansion_entry(&c,DOA3_EXPANSION_ENTRY);assert(0);}
        assert(xemu_doa3_expansion_pending() && writes==24);
        assert(c.env.eip==0x80011000 && c.env.regs[R_ESP]==before.regs[R_ESP]-24);
        uint8_t *a=ram+c.env.regs[R_ESP];
        assert(ldl_le_p(a)==DOA3_EXPANSION_ENTRY && ldl_le_p(a+4)==DOA3_EXPANSION_BYTES);
        assert(ldl_le_p(a+8)==0x04000000 && ldl_le_p(a+12)==0x07ffffff);
        assert(ldl_le_p(a+16)==4096 && ldl_le_p(a+20)==4);
        /* Simulate the real STDCALL result and collateral volatile FP state. */
        c.env.regs[R_ESP]+=24;c.env.regs[R_EAX]=0x84000000;
        memset(c.env.fpbytes,0x51,sizeof(c.env.fpbytes));c.env.eflags=0x202;
        if(!setjmp(escaped)) {xemu_doa3_expansion_entry(&c,DOA3_EXPANSION_ENTRY);assert(0);}
        assert(!xemu_doa3_expansion_pending() && xemu_doa3_expansion_active());
        assert(!memcmp(c.env.regs,before.regs,sizeof(before.regs)));
        assert(!memcmp(c.env.fpbytes,before.fpbytes,sizeof(before.fpbytes)));
        assert(c.env.eflags==before.eflags && !memcmp(oldstack,ram+before.regs[R_ESP]-24,24));
        uint32_t length;assert(xemu_doa3_expansion_reservation(&pa,&length));
        assert(pa==0x04000000 && length==0x01010000);
        assert(publications==1);
        assert(xemu_doa3_expansion_restore(pa,length));
        assert(publications==1); /* Restored cache payload must not be reinitialized. */
        assert(!xemu_doa3_expansion_restore(pa+1,length));
        assert(!xemu_doa3_expansion_restore(pa,length-4096));
        assert(!xemu_doa3_expansion_restore(0x07000000,length));
        assert(xemu_doa3_expansion_restore(0,0));
        assert(!xemu_doa3_expansion_active());
        assert(xemu_doa3_expansion_restore(pa,length));
        stl_le_p(ram+0xf000+528*4,0x04000081);
        assert(!xemu_doa3_expansion_restore(pa,length));
        assert(publications==1);
        puts("source + simulated real-call handoff/return PASS (not kernel allocation qualification)");
        for(unsigned fault=0;fault<10;fault++) {
            setup(&c);load_xbe(xbe);
            xemu_doa3_expansion_configure(true,0x08000000);writes=0;
            if(fault==0)ram[DOA3_EXPANSION_ENTRY]^=1;
            if(fault==1)stl_le_p(ram+0x1ed164,0x80011004);
            if(fault==2)machine.ram_size=0x04000000;
            if(fault==3)xemu_doa3_expansion_configure(false,0x08000000);
            if(fault==4)stl_le_p(ram+0xf000+15*4,0x03c00081); /* RO stack */
            if(fault==5)c.env.regs[R_ESP]=DOA3_EXPANSION_ENTRY+24; /* source alias */
            if(fault==6)c.env.regs[R_ESP]=0xf000+24; /* page-directory alias */
            if(fault==7)c.env.hflags&=~HF_SS32_MASK;
            if(fault==8)xemu_doa3_expansion_set_reservation_required(false);
            if(fault==9)ram_device=true;
            assert(!enter(&c));assert(!writes && !xemu_doa3_expansion_pending());
        }
        for(unsigned fault=0;fault<4;fault++) {
            setup(&c);load_xbe(xbe);xemu_doa3_expansion_configure(true,0x08000000);
            CPUX86State initial=c.env;assert(enter(&c));
            c.env.regs[R_ESP]+=24;c.env.regs[R_EAX]=fault?0x84000000:0;
            if(fault==1)stl_le_p(ram+0xf000+529*4,0x04000083); /* physical alias */
            if(fault==2)stl_le_p(ram+0xf000+529*4,0x04400081); /* RO result */
            if(fault==3) {
                stl_le_p(ram+0xf000+15*4,0x03800083); /* stack remapped */
                c.env.regs[R_EAX]=0x84000000;c.env.regs[1]=0xabcdef;
                c.env.eflags=0x202;memset(c.env.fpbytes,0x51,sizeof(c.env.fpbytes));
                writes=0;
            }
            assert(enter(&c));assert(!xemu_doa3_expansion_pending());
            assert(!xemu_doa3_expansion_active());
            assert(!memcmp(c.env.regs,initial.regs,sizeof(initial.regs)));
            assert(c.env.eflags==initial.eflags);
            assert(!memcmp(c.env.fpbytes,initial.fpbytes,sizeof(initial.fpbytes)));
            if(fault==3)assert(!writes);
        }
        assert(publications==1);
        puts("10 no-write admission faults + 4 bounded return failures + publisher/restore controls PASS");
    }
    free(ram);puts("RW/PSE/PAE translation controls PASS");return 0;
}
