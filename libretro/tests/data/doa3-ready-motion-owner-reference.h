/* Frozen scalar owner reference. */
static inline bool reference_motion_owner(Doa3ReadyMapTracker*t,const Doa3UpperLayout*o)
{
 Doa3MotionBankPlan recipe;
 if(!t||t->failed||t->cpu.ram_bytes!=0x8000000||!o||!o->motion_physical||
    !doa3_kernel_layout_attest(doa3_ready_motion_upper_size_read,t,o)||
    !doa3_motion_bank_plan(doa3_ready_motion_upper_read,t,0x80000000u+o->motion_physical,&recipe)||recipe.count)return false;
 uint32_t low[4];
 for(unsigned i=0;i<4;i++){uint32_t v;
  if(!doa3_ready_motion_word(t,0x488a28+i*4,&v)||v!=0x80000000u+o->motion_physical+i*0x200000||
     !doa3_ready_motion_word(t,0x4889b8+i*28,&low[i])||(low[i]&4095)||low[i]<0x80001000u||low[i]>0x84000000u-0x298000||
     !doa3_ready_motion_word(t,0x4889bc+i*28,&v)||v!=low[i]+0x200000||
     !doa3_ready_motion_word(t,0x4889c0+i*28,&v)||v!=low[i]+0x218000)return false;
  for(unsigned j=0;j<i;j++)if(doa3_ready_map_overlap(low[i],0x298000,low[j],0x298000))return false;
  uint32_t first=(low[i]-0x80000000u)>>12;
  for(unsigned k=0;k<0x298;k++)if(!doa3_ready_motion_word(t,0x83ff0000+(first+k)*4,&v)||
    (v&0xfffff000)!=(first+k)*4096||(v&~UINT32_C(0xfffff260))!=3||!!(v&0x200)!=(k==0x297))return false;
 }
 return !t->failed;
}
