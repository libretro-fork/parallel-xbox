/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Production APU dispatcher and control-write branch. DSP bodies, PCI IRQ and
 * final ACI service are observed stubs; the companion walker suite runs ACI. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/apu_regs.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "ACI owner: %s\n", #x); exit(1); } } while (0)
#define GET_MASK(v,m) (((v)&(m)) >> __builtin_ctz(m))
#define QEMU_CLOCK_VIRTUAL 0
#define APU_TICK_NS_NUM 2000000
#define APU_TICK_NS_DEN 3
#define MCPX_APU_DSP_WRITE_APU 0
#define MCPX_APU_DEVICE(p) ((MCPXAPUState *)(p))
typedef uint64_t hwaddr;
typedef struct { int unused; } PCIDevice;
typedef struct {
    uint32_t regs[0x20000];
    int set_irq;
    int64_t next_tick_ns, tick_deadline_ns;
    int tick_rem;
    bool tick_running, tick_held;
    struct { uint64_t voice_locked[4]; } vp;
    void *tick_timer;
    PCIDevice *aci;
} MCPXAPUState;
static int64_t now, services[1024];
static unsigned count, frames, silence_frames, timer_updates, depth, maximum_depth;
static bool nested_write;
static MCPXAPUState *owner;
static uint32_t apu_reg_r(MCPXAPUState *d, unsigned addr) { return d->regs[addr]; }
static void apu_reg_w(MCPXAPUState *d, unsigned addr, uint32_t value) { d->regs[addr]=value; }
static int64_t qemu_clock_get_ns(int clock) { (void)clock; return now; }
static int64_t timer_at;
static void timer_mod_ns(void *timer, int64_t deadline) { (void)timer; timer_at=deadline; timer_updates++; }
static void lr_dsp_ownership_quiesce(void) { }
static void trace_mcpx_apu_reg_write(hwaddr addr, uint64_t val, unsigned size) { (void)addr; (void)val; (void)size; }
static bool mcpx_apu_dsp_uses_reg(hwaddr addr) { (void)addr; return false; }
static void mcpx_apu_dsp_write(MCPXAPUState *d, int kind, hwaddr addr, uint64_t val) { (void)d; (void)kind; (void)addr; (void)val; abort(); }
static void retro_atomic_fetch_and_int(uint32_t *p, int value) { *p &= value; }
static void retro_atomic_store_relaxed_int(int *p, int value) { *p=value; }
static int retro_atomic_load_relaxed_int(int *p) { return *p; }
static void update_irq(MCPXAPUState *d) { (void)d; }
static int address_space_memory;
static void stl_le_phys(int *as, uint32_t addr, uint64_t value) { (void)as; (void)addr; (void)value; abort(); }
static void mcpx_apu_update_dsp_preference(MCPXAPUState *d) { (void)d; }
static void mcpx_apu_monitor_silence(MCPXAPUState *d) { (void)d; silence_frames++; }
static void mcpx_aci_service(PCIDevice *aci, int64_t deadline)
{
    CHECK(aci==owner->aci && count<1024);
    services[count++]=deadline;
}
static void apu_catch_up(MCPXAPUState *d, int64_t current);
static void mcpx_apu_tick_release(MCPXAPUState *d);
static void mcpx_apu_write(void *opaque, hwaddr addr, uint64_t val, unsigned size);
static void se_frame(MCPXAPUState *d)
{
    frames++; depth++; if(depth>maximum_depth) maximum_depth=depth;
    if(nested_write) {
        nested_write=false;
        mcpx_apu_write(d,NV_PAPU_FECTL,NV_PAPU_FECTL_FEMETHMODE_HALTED,4);
    }
    depth--;
}
/* PRODUCTION */
static MCPXAPUState state;
static PCIDevice aci;
static void reset(void)
{
    memset(&state,0,sizeof(state)); owner=&state; state.aci=&aci;
    state.next_tick_ns=666666; state.tick_rem=2;
    now=0; count=frames=silence_frames=timer_updates=maximum_depth=depth=0;
    nested_write=false;
}
int main(void)
{
    reset(); now=10000000;
    mcpx_apu_write(&state,NV_PAPU_SECTL,0,4);
    CHECK(!count && !timer_updates && state.next_tick_ns==666666);
    unsigned on=1u<<__builtin_ctz(NV_PAPU_SECTL_XCNTMODE);
    mcpx_apu_write(&state,NV_PAPU_SECTL,on,4);
    CHECK(count==1 && services[0]==now && !frames && silence_frames==15);
    CHECK(mcpx_apu_sound_engine_active((PCIDevice *)&state));
    now=12000000; count=0;
    apu_catch_up(&state,now);
    CHECK(count==3 && services[0]==10666667 && services[1]==11333334 && services[2]==12000000);
    now=13000000; count=0;
    mcpx_apu_write(&state,NV_PAPU_FECTL,NV_PAPU_FECTL_FEMETHMODE_HALTED,4);
    CHECK(count==2 && services[0]==12666667 && services[1]==13000000);
    CHECK(!mcpx_apu_sound_engine_active((PCIDevice *)&state));
    unsigned old_updates=timer_updates; count=0; now=14000000;
    mcpx_apu_write(&state,NV_PAPU_FECTL,NV_PAPU_FECTL_FEMETHMODE_HALTED,4);
    CHECK(!count && timer_updates==old_updates);
    /* the tick due at this very moment waited for the guest: it runs once
     * the engine does, not as silence */
    unsigned old_frames=frames;
    mcpx_apu_write(&state,NV_PAPU_FECTL,0,4);
    CHECK(count==2 && services[0]==now && services[1]==now);
    CHECK(frames==old_frames+1 && !state.tick_held);
    CHECK(mcpx_apu_sound_engine_active((PCIDevice *)&state));
    reset(); state.regs[NV_PAPU_SECTL]=on; now=10000000;
    nested_write=true;
    apu_catch_up(&state,now);
    CHECK(frames==1 && maximum_depth==1 && count==2);
    CHECK(services[0]==666667 && services[1]==666667);
    CHECK(!state.tick_running && state.tick_held && state.next_tick_ns<=now);
    reset(); state.regs[NV_PAPU_SECTL]=on; now=10000000;
    apu_catch_up(&state,now);
    CHECK(frames==15 && count==15);
    for(unsigned i=0;i<count;i++) CHECK(services[i]==((i+1)*INT64_C(2000000)+2)/3);
    state.regs[NV_PAPU_FECTL]=NV_PAPU_FECTL_FEMETHMODE_TRAPPED;
    CHECK(!mcpx_apu_sound_engine_active((PCIDevice *)&state));

    /* A voice that ended trapped the front end, and the guest answers a
     * little after the next tick is due: that tick is not lost */
    reset(); state.regs[NV_PAPU_SECTL]=on;
    state.regs[NV_PAPU_FECTL]=NV_PAPU_FECTL_FEMETHMODE_TRAPPED;
    now=700000; apu_catch_up(&state,now);
    CHECK(!frames && !silence_frames && state.tick_held && timer_at==666666+666666);
    now=720000; mcpx_apu_write(&state,NV_PAPU_FECTL,0,4);
    CHECK(frames==1 && !silence_frames && !state.tick_held && state.next_tick_ns>now);
    CHECK(timer_at==state.next_tick_ns);

    /* The same for a voice the guest is changing */
    reset(); state.regs[NV_PAPU_SECTL]=on; state.vp.voice_locked[3]=1;
    now=666666; apu_catch_up(&state,now);
    CHECK(!frames && state.tick_held);
    state.vp.voice_locked[3]=0; now=670000; mcpx_apu_tick_release(&state);
    CHECK(frames==1 && !state.tick_held);
    unsigned released=timer_updates; mcpx_apu_tick_release(&state);
    CHECK(frames==1 && timer_updates==released);

    /* A guest that does not let go: one tick is owed at most, ever */
    reset(); state.regs[NV_PAPU_SECTL]=on; state.vp.voice_locked[0]=1;
    for(now=1000;now<20000000;now+=1000) {
        apu_catch_up(&state,now);
        CHECK(now-state.next_tick_ns<666666);
    }
    CHECK(frames==28 && !silence_frames);
    reset(); state.regs[NV_PAPU_SECTL]=on;
    state.regs[NV_PAPU_FECTL]=NV_PAPU_FECTL_FEMETHMODE_TRAPPED;
    for(now=1000;now<20000000;now+=1000) apu_catch_up(&state,now);
    CHECK(!frames && silence_frames==28);

    /* Stopped is stopped: silence, on the tick */
    reset(); now=666666; apu_catch_up(&state,now);
    CHECK(silence_frames==1 && !state.tick_held);
    puts("ACI_OWNER_PASS production logical catch-up, no-op control writes, OFF/HALTED/TRAPPED and nested-device transitions");
    return 0;
}
