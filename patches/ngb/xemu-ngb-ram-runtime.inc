/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "xemu-ngb-ram.h"
#include "xemu-ngb-source-profile.h"
#include "xemu-ngb-common-role.h"
#include "xemu-ngb-common-pointers.h"
#include "xemu-ngb-lower-owner.h"
#include "xemu-ngb-retire-policy.h"
static NgbUpperRole ngb_retiring;
static bool ngb_retiring_valid;
#include "xemu-ngb-ram-private.inc"
#include "xemu-ngb-ram-declarations.inc"
#include "xemu-ngb-kernel-watch.inc"
#include "xemu-ngb-expansion-reservation.inc"
#include "xemu-ngb-kernel-runtime.inc"
static bool ngb_retired_read(void *opaque,uint32_t va,void *out,size_t n)
{
    (void)opaque;uint32_t pa;
    if(va>=0x80010000 && (uint64_t)va+n<=0x80060000)pa=va-0x80000000;
    else if(va>=0x83ff0000 && (uint64_t)va+n<=0x84012000)pa=va-0x80000000;
    else if(va>=0xc0300000 && (uint64_t)va+n<=UINT64_C(0xc0301000))pa=0xf000+(va-0xc0300000);
    else return false;
    return ngb_physical_read(pa,out,n);
}
#include "xemu-ngb-ram-body.inc"
#include "xemu-ngb-common-consumer.inc"

static bool ngb_ram_live_layout(void)
{
 return xemu_ngb_kernel_ready()||xemu_ngb_expansion_pending()||
        xemu_ngb_expansion_active()||ngb_ram_bank_attempted||ngb_ram_reduced||ngb_ram_move_seen;
}
bool xemu_ngb_ram_configure(bool requested,uint32_t actual_ram)
{
 /* The frontend must retire the old graph before replacing this policy. */
 if(ngb_ram_live_layout())return false;
 xemu_ngb_retire_cancel();
 ngb_ram_requested=requested&&actual_ram==0x08000000;
 xemu_ngb_expansion_configure(ngb_ram_requested,actual_ram);
 xemu_ngb_expansion_set_publisher(NULL);
 return true;
}
void xemu_ngb_ram_disc(BlockBackend *disc,bool qualified)
{
 xemu_ngb_retire_cancel();
 ngb_ram_disc=disc;ngb_ram_media=qualified;
 if(!ngb_ram_live_layout()) {
  bool assets=ngb_ram_enable_bootstrap();
  /* The ordinary DOA3 watcher owns its own enabled bootstrap. Otherwise a
   * complete typed old owner may require native pool retirement only. */
  bool known_target=qualified||(disc&&xemu_doa3_motion_disc_eligible(disc));
  enum NgbMmBootPolicy policy=ngb_mm_boot_policy(assets,known_target,
      xemu_doa3_mm_claimed(),MACHINE(qdev_get_machine())->ram_size,
      xemu_ngb_retire_pending()||xemu_doa3_retire_pending());
  ngb_mm_cleanup_state=policy==NGB_MM_RETIRE_ONLY;
  xemu_ngb_mm_watch(policy!=NGB_MM_NATIVE);
  xemu_ngb_expansion_set_reservation_required(policy==NGB_MM_ASSETS);
 }
}
bool xemu_ngb_ram_retire(bool unloading)
{
 xemu_ngb_retire_cancel();
 if(ngb_ram_live_layout()) {
  uint32_t physical=0,bytes=0;
  xemu_ngb_expansion_reservation(&physical,&bytes);
  if(!ngb_ram_role_retire(physical,bytes,unloading))return false;
 }
 xemu_ngb_expansion_reset();xemu_ngb_mm_watch(false);
 if(unloading){ngb_ram_requested=false;ngb_ram_media=false;ngb_ram_disc=NULL;}
 return true;
}
bool xemu_ngb_ram_hook_pc(uint64_t pc)
{
 if(pc&&pc==xemu_ngb_mm_init_entry)return true;
 return !ngb_mm_empty_installed&&ngb_ram_live_layout()&&
  (pc==0x18ea10||pc==0x32b385||pc==0x32a14c||pc==0x32a152||pc==0x16c4f0||pc==0x16c60e||pc==0x16f9b4);
}
bool xemu_ngb_ram_direct_block(uint64_t pc)
{
 return xemu_ngb_ram_hook_pc(pc)||(!ngb_mm_empty_installed&&ngb_ram_live_layout()&&
  ((pc>=0x18ea0b&&pc<0x18ea1e)||(pc>=0x32a123&&pc<0x32a166)||(pc>=0x16c5f0&&pc<0x16c620)||(pc>=0x16f000&&pc<0x170000)));
}
void xemu_ngb_ram_apply(CPUState *cpu,uint64_t pc)
{
 if(!xemu_ngb_ram_hook_pc(pc))return;
 if(ngb_ram_common_consumer(cpu,pc))return;
 ngb_kernel_runtime_entry(cpu,pc);
 xemu_ngb_expansion_entry(cpu,pc);
 if(ngb_ram_exact_member(cpu,pc))return;
 if(ngb_ram_bank_transport(cpu,pc))return;
 ngb_ram_move(cpu,pc);
}

#include "xemu-ngb-handoff-provider.inc"
#include "xemu-ngb-empty-mm-runtime.inc"
#include "xemu-ngb-empty-mm-restore.inc"
#include "xemu-ngb-empty-mm-loaded.inc"
#include "xemu-ngb-empty-mm-displace.inc"
