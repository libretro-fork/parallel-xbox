/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_LOWER_OWNER_H
#define XEMU_NGB_LOWER_OWNER_H
#include <stdbool.h>
#include <stdint.h>
/* Constructor publication still requires fresh PAGE_READWRITE PTEs.
 * Settled mixed native banks can also contain PAGE_READWRITE|WRITECOMBINE:
 * exact source-bound native decoder maps 4->63 and404->6B. This policy does
 * not apply to the independently strict upper CPU-only motion role.
 */
static inline bool ngb_lower_owner_pte(uint32_t pte,uint32_t physical,bool last,bool settled)
{
 if((physical&4095)||(pte&UINT32_C(0xfffff000))!=physical||
    !!(pte&0x200)!=last)return false;
 uint32_t attributes=pte&~UINT32_C(0xfffff260);
 return attributes==3||(settled&&attributes==0xb);
}
#endif
