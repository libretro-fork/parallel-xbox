/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_RETIRE_POLICY_H
#define XEMU_NGB_RETIRE_POLICY_H
#include <stdbool.h>
#include <stdint.h>
enum NgbMmBootPolicy {NGB_MM_NATIVE,NGB_MM_ASSETS,NGB_MM_RETIRE_ONLY};
/* Presence includes an installed empty pool. Actual typed source/pool proof
 * remains mandatory in the selected native bootstrap consumer. */
static inline enum NgbMmBootPolicy ngb_mm_boot_policy(bool assets,bool known_target,
    bool other_owner,uint64_t ram,bool retirement_present)
{
    if(!known_target||other_owner||ram!=UINT64_C(0x08000000))return NGB_MM_NATIVE;
    if(assets)return NGB_MM_ASSETS;
    return retirement_present?NGB_MM_RETIRE_ONLY:NGB_MM_NATIVE;
}
#endif
