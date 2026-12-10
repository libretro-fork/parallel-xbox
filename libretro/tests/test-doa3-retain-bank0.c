/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifndef RETAIN_POLICY_HEADER
#define RETAIN_POLICY_HEADER "../../patches/doa3/xemu-doa3-retain-profiles.h"
#endif
#include RETAIN_POLICY_HEADER
static unsigned checks;
static bool legacy(unsigned bank,unsigned id,const uint8_t keys[4][8])
{
 if(!keys || bank>=4 || !doa3_retain_profile(id) || keys[bank][0]!=2 ||
    keys[bank][1]>=26 || keys[bank][3]>=4 || doa3_retain_ids[keys[bank][3]][keys[bank][1]]!=id)return false;
 for(unsigned i=0;i<4;i++)if(i!=bank && keys[i][0]==1 && keys[i][1]<26 && keys[i][3]<4 && doa3_retain_ids[keys[i][3]][keys[i][1]]==id)return true;
 return false;
}
int main(void)
{
 uint8_t k[4][8];const unsigned modes[]={0,1,2,3,4,5,255,259};
 for(unsigned bank=0;bank<4;bank++)for(unsigned m=0;m<8;m++)
 for(unsigned state=0;state<4;state++)for(unsigned cat=0;cat<6;cat++)
 for(unsigned ch=0;ch<28;ch++)for(unsigned duplicate=0;duplicate<2;duplicate++){
  memset(k,0,sizeof(k));k[bank][0]=state;k[bank][1]=ch;k[bank][3]=cat;
  unsigned id=cat<4 && ch<26?doa3_retain_ids[cat][ch]:293;
  unsigned other=(bank+1)%4;k[other][0]=duplicate;k[other][1]=ch;k[other][3]=cat;
  bool old=legacy(bank,id,k);
  bool first=modes[m]==3 && bank==0 && state==2 && ch<26 && cat<4 && doa3_retain_profile(id);
  assert(!!doa3_retain_admit(bank,id,k)==old);
  assert(!!doa3_retain_admit_mode(bank,id,k,modes[m])==(old||first));checks++;
 }
 memset(k,0,sizeof(k));k[0][0]=2;k[0][1]=5;
 assert(doa3_retain_admit_mode(0,293,k,3));
 assert(!doa3_retain_admit_mode(0,293,NULL,3));
 assert(!doa3_retain_admit_mode(4,293,k,3));
 assert(!doa3_retain_admit_mode(0,262,k,3));
 k[0][3]=4;assert(!doa3_retain_admit_mode(0,293,k,3));
 printf("PASS %u independent bank/mode/current/queued policy controls\n",checks+5);
 return 0;
}
