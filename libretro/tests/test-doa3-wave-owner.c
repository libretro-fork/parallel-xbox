#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../patches/doa3/xemu-doa3-fps.h"
#define TARGET_PAGE_SIZE 4096u
#define TARGET_PAGE_MASK (~(hwaddr)(TARGET_PAGE_SIZE-1))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define g_assert assert
#define g_assert_not_reached() assert(0)
typedef uint64_t hwaddr;
typedef unsigned MemTxResult;
#define MEMTX_OK 0
#define MEMTXATTRS_UNSPECIFIED 0
static uint8_t ram[0xd00000], before[DOA3_WAVE_BYTES];
typedef struct MemoryRegion { unsigned dummy; } MemoryRegion;
static MemoryRegion region;
static int address_space_memory;
static unsigned maps, dirty, code_writes, fail_map, reject_kind;
static uint32_t fail_address;
static int virt_to_phys(uint32_t address, hwaddr *physical)
{
    maps++;
    if (maps == fail_map || address == fail_address) return -1;
    *physical = address;
    return 0;
}
static MemoryRegion *address_space_translate(int *space, hwaddr physical,
    hwaddr *offset, hwaddr *length, bool write, unsigned attrs)
{
    (void)space; (void)write; (void)attrs;
    *offset = reject_kind == 4 && maps > 1 ? 0x900000 : physical;
    if (reject_kind == 3) (*length)--;
    assert(*offset + *length <= sizeof(ram));
    return &region;
}
static bool memory_region_is_ram(MemoryRegion *r) { (void)r; return true; }
static bool memory_region_is_rom(MemoryRegion *r) { (void)r; return reject_kind == 1; }
static bool memory_region_is_ram_device(MemoryRegion *r) { (void)r; return reject_kind == 2; }
static void *memory_region_get_ram_ptr(MemoryRegion *r) { (void)r; return ram; }
static void lr_dsp_ownership_callback(void *opaque,MemoryRegion *region,hwaddr address,
                                       hwaddr length,bool write)
{ (void)opaque;(void)region;(void)address;(void)length;(void)write; }
#define LR_DSP_EXTERNAL_GUARD ((void)0)
static void memory_region_set_dirty(MemoryRegion *r, hwaddr offset, unsigned length)
{ (void)r; assert(offset + length <= sizeof(ram)); dirty++; }
static MemTxResult address_space_write(int *space, hwaddr physical, unsigned attrs,
                                        const void *data, unsigned length)
{
    (void)space; (void)attrs;
    assert(physical + length <= sizeof(ram));
    memcpy(ram + physical, data, length);
    code_writes++;
    return MEMTX_OK;
}
static bool doa3_fps_validated=true;
static bool xemu_doa3_fps_supported(void) { return true; }
static bool doa3_fps_quick_guard(void) { return true; }
static bool doa3_guest_read(void *opaque,uint32_t address,void *data,unsigned length)
{
    (void)opaque;
    if (address>sizeof(ram)-length) return false;
    memcpy(data,ram+address,length);
    return true;
}
static bool owner_camera_plan(Doa3Read read,void *opaque,unsigned fps,Doa3CameraPlan *plan)
{ (void)read; (void)opaque; (void)fps; memset(plan,0,sizeof(*plan));return true; }
static void stl_le_p(void *p,uint32_t value)
{ for(unsigned i=0;i<4;i++) ((uint8_t*)p)[i]=value>>(8*i); }
#include "doa3-wave-owner.inc"
int main(void)
{
    Doa3WaveClock clock = {.active=true, .rate=120, .base=0x900630, .points=DOA3_WAVE_POINTS};
    memset(ram + clock.base, 0x35, DOA3_WAVE_BYTES);
    for (unsigned i=0; i<DOA3_WAVE_POINTS; i++) {
        float value=(float)((int)(i%31)-15)/64;
        memcpy(ram+clock.base+i*DOA3_WAVE_STRIDE+4,&value,4);
    }
    memcpy(before,ram+clock.base,sizeof(before));
    Doa3WaveMemory memory;
    assert(doa3_wave_reserve(&memory,&clock,60));
    assert(memory.pages==21 && maps==21);
    doa3_wave_convert(&memory,120,60);
    assert(dirty==21);
    for (unsigned i=0; i<DOA3_WAVE_BYTES; i++) {
        unsigned within=i%DOA3_WAVE_STRIDE;
        if (within<4 || within>=8) assert(ram[clock.base+i]==before[i]);
    }
    for (unsigned i=0; i<DOA3_WAVE_POINTS; i++) {
        float old,now;
        memcpy(&old,before+i*DOA3_WAVE_STRIDE+4,4);
        memcpy(&now,ram+clock.base+i*DOA3_WAVE_STRIDE+4,4);
        assert(now==old*2);
    }
    memcpy(ram+clock.base,before,sizeof(before));
    for (unsigned page=1; page<=21; page++) {
        maps=dirty=0;fail_map=page;
        assert(!doa3_wave_reserve(&memory,&clock,60));
        assert(!dirty && !memcmp(ram+clock.base,before,sizeof(before)));
    }
    fail_map=0;
    for (reject_kind=1; reject_kind<=4; reject_kind++) {
        maps=dirty=0;
        assert(!doa3_wave_reserve(&memory,&clock,60));
        assert(!dirty && !memcmp(ram+clock.base,before,sizeof(before)));
    }
    reject_kind=0;
    float bad=INFINITY;
    memcpy(ram+clock.base+(DOA3_WAVE_POINTS-1)*DOA3_WAVE_STRIDE+4,&bad,4);
    maps=dirty=0;
    assert(!doa3_wave_reserve(&memory,&clock,60) && !dirty);
    memcpy(ram+clock.base,before,sizeof(before));
    maps=dirty=0;
    assert(doa3_wave_reserve(&memory,&clock,120) && !maps && !memory.pages);
    doa3_wave_convert(&memory,120,120);
    assert(!dirty && !memcmp(ram+clock.base,before,sizeof(before)));
    clock.base++;
    assert(!doa3_wave_reserve(&memory,&clock,60) && !maps);
    clock.base--;
    clock.active=false;
    assert(doa3_wave_reserve(&memory,&clock,60) && !maps && !memory.pages);
    Doa3FpsMemory fixed={0};
    const uint32_t addresses[]={0x2fd55c,0x480d5e,0x2fd558,0x30a420,0x48e613,
                               0x85ceae,0x3393bf,0x3393cb,0x3a1220,0x3a140c,0x8fa7e2,0x8fa826,0x8fa86a,0x87cd0c,0x1048af};
    fixed.count=15;
    for (unsigned i=0;i<15;i++) {
        fixed.address[i]=addresses[i];fixed.size[i]=4;fixed.code[i]=(i==14);
        fixed.ram[i]=ram+addresses[i];fixed.region[i]=&region;
        fixed.offset[i]=fixed.physical[i]=addresses[i];
    }
    uint32_t interval=20;
    code_writes=dirty=0;
    doa3_guest_write(&fixed,0x1048af,&interval,4);
    assert(code_writes==1 && !dirty && !memcmp(ram+0x1048af,&interval,4));
    interval=0x3f7f5bf4;
    doa3_guest_write(&fixed,0x87cd0c,&interval,4);
    assert(code_writes==1 && dirty==1 && !memcmp(ram+0x87cd0c,&interval,4));
    /* Execute the real public adapter: an optional wave refusal restores
     * recognizable main ownership instead of leaving half speed at60Hz. */
    ram[0x2fd55c]=ram[0x480d5e]=120;
    ram[0x48e613]=1;ram[0x85ceae]=98;
    ram[0x3393bf]=ram[0x3393cb]=38;
    for (unsigned i=0;i<DOA3_COMMAND_SITES;i++) {
        ram[doa3_command_sib[i]]=0x80;
        stl_le_p(ram+doa3_command_magic[i],0x2aaaaaab);
        ram[doa3_command_sib[i]+1]=3;
    }
    for (unsigned i=0;i<DOA3_COMMAND_GATES;i++)
        ram[doa3_command_gates[i].address]=doa3_command_gate_value(i,60);
    stl_le_p(ram+DOA3_COMMAND_SCALE_ADDRESS,doa3_command_scale_value(60));
    ram[DOA3_COMMAND_AGE_LIMIT_ADDRESS]=doa3_command_age_limit(60);
    ram[DOA3_COMMAND_AGE_LIMIT_ADDRESS+1]=doa3_command_age_limit(60)>>8;
    for (unsigned i=0;i<DOA3_COMMAND_WORDS;i++) {
        uint32_t value=doa3_command_words[i].native;
        for (unsigned b=0;b<doa3_command_words[i].size;b++)
            ram[doa3_command_words[i].address+b]=value>>(8*b);
    }
    uint32_t half=0x3f000000;
    memcpy(ram+0x2fd558,&half,4);memcpy(ram+0x30a420,&half,4);
    uint32_t invalid=11;
    memcpy(ram+0x1048af,&invalid,4);
    for(unsigned i=0;i<18;i++) stl_le_p(ram+0x3a1220+i*4,doa3_fish_duration(i,60));
    stl_le_p(ram+0x3a140c,0);stl_le_p(ram+0x3a1410,200);stl_le_p(ram+0x3a1414,500);
    maps=dirty=code_writes=0;
    assert(!xemu_doa3_apply_fps(120,0));
    uint32_t unity=0x3f800000;
    assert(!memcmp(ram+0x2fd558,&unity,4) && !memcmp(ram+0x30a420,&unity,4));
    assert(ram[0x2fd55c]==60 && ram[0x480d5e]==60 && ram[0x85ceae]==49);
    assert(ram[0x3393bf]==16 && ram[0x3393cb]==16);
    assert(!memcmp(ram+0x1048af,&invalid,4) && !code_writes);
    ram[0x2fd55c]=ram[0x480d5e]=120;
    ram[0x48e613]=1;ram[0x85ceae]=98;
    ram[0x3393bf]=ram[0x3393cb]=38;
    memcpy(ram+0x2fd558,&half,4);memcpy(ram+0x30a420,&half,4);
    stl_le_p(ram+0x1048af,10);
    ram[0x484d74]=0x40;ram[0x48e611]=0;ram[0x8774d0]=1;
    stl_le_p(ram+0x87cd08,0x3e970a3d);
    for(unsigned i=0;i<3;i++) stl_le_p(ram+0x87cd0c+i*4,doa3_wave_coefficients[0][i]);
    uint32_t arena=0x900000;
    const uint32_t header[]={0x20,0x8800,0x18850,0x2401c,0x28630,0x3c160,0x3de40,0x40554};
    for(unsigned i=0;i<8;i++) stl_le_p(ram+arena+4*i,header[i]);
    stl_le_p(ram+0x488a3c,arena);stl_le_p(ram+arena+0x40554,1681);
    maps=dirty=code_writes=0;fail_address=0x87cd0c;
    assert(!xemu_doa3_apply_fps(120,0));
    assert(!memcmp(ram+0x2fd558,&unity,4) && !memcmp(ram+0x30a420,&unity,4));
    assert(ram[0x85ceae]==49 && !code_writes);
    fail_address=0;
    /* A real PAL tuple owns its original speed and fractional flag. Only
     * the known high-rate parser operands are restored when rate admission
     * refuses it. This exercises the public adapter's code-store route. */
    ram[0x484d74]=0;
    ram[0x2fd55c]=ram[0x480d5e]=50;
    ram[0x48e613]=1;ram[0x85ceae]=0;
    uint32_t pal=0x3f99999a;
    stl_le_p(ram+0x2fd558,pal);stl_le_p(ram+0x30a420,pal);
    ram[0x3393bf]=ram[0x3393cb]=16;
    for (unsigned i=0;i<DOA3_COMMAND_SITES;i++) {
        ram[doa3_command_sib[i]]=0xc0;
        stl_le_p(ram+doa3_command_magic[i],0x38e38e39);
        ram[doa3_command_sib[i]+1]=doa3_command_round(i,120);
    }
    for (unsigned i=0;i<DOA3_COMMAND_GATES;i++)
        ram[doa3_command_gates[i].address]=doa3_command_gate_value(i,120);
    stl_le_p(ram+DOA3_COMMAND_SCALE_ADDRESS,doa3_command_scale_value(120));
    ram[DOA3_COMMAND_AGE_LIMIT_ADDRESS]=doa3_command_age_limit(120);
    ram[DOA3_COMMAND_AGE_LIMIT_ADDRESS+1]=doa3_command_age_limit(120)>>8;
    for (unsigned i=0;i<DOA3_COMMAND_WORDS;i++) {
        uint32_t value=doa3_command_word_value(i,120,true);
        for (unsigned b=0;b<doa3_command_words[i].size;b++)
            ram[doa3_command_words[i].address+b]=value>>(8*b);
    }
    code_writes=0;
    assert(!xemu_doa3_apply_fps(120,0));
    assert(ram[0x2fd55c]==50 && ram[0x480d5e]==50 && ram[0x48e613]==1);
    assert(!memcmp(ram+0x2fd558,&pal,4) && !memcmp(ram+0x30a420,&pal,4));
    assert(doa3_command_rate(doa3_guest_read,NULL)==60);
    assert(code_writes==3*DOA3_COMMAND_SITES+DOA3_COMMAND_GATES+DOA3_COMMAND_WORDS+2);
    puts("PASS actual wave owner:21 pages,1681 bounded velocities,26 failed preflights,empty idle,ordinary code write");
    return 0;
}
