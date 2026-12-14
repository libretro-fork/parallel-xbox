/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <assert.h>
#include "patches/ngb/xemu-ngb-lower-owner.h"
int main(void)
{
 unsigned cases=0;
 const uint32_t physicals[]={0x1c1d000,0x1cb2000,0x3fdf000};
 for(unsigned p=0;p<3;p++)for(unsigned low=0;low<4096;low++)
 for(unsigned last=0;last<2;last++)for(unsigned settled=0;settled<2;settled++) {
  uint32_t pte=physicals[p]|low;
  unsigned canonical=low&~(0x60u|0x200u);
  bool expected=!!(low&0x200)==!!last&&(canonical==3||(settled&&canonical==0xb));
  assert(ngb_lower_owner_pte(pte,physicals[p],last,settled)==expected);cases++;
 }
 for(unsigned bit=12;bit<32;bit++) {
  assert(!ngb_lower_owner_pte(0x1cb206b^(1u<<bit),0x1cb2000,false,true));cases++;
 }
 assert(!ngb_lower_owner_pte(0x1cb206b,0x1cb2001,false,true));cases++;
 assert(ngb_lower_owner_pte(0x1cb206b,0x1cb2000,false,true));cases++;
 assert(!ngb_lower_owner_pte(0x1cb206b,0x1cb2000,false,false));cases++;
 puts("PASS exact lower-bank PFN/address/end/cache classes; fresh constructor and upper policy remain separate");
 printf("PASS %u lower-owner controls; kernel source execution qualified separately\n",cases);return 0;
}
