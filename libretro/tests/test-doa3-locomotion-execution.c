/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Own x86 wrappers and synthetic FTOL observer only; no retail game bytes. */
typedef unsigned u32;
static u32 host_stack __attribute__((used));
static volatile u32 snapshot[9];
static volatile float argument,remaining;
static volatile u32 native_args[2];
static volatile unsigned short fpu_status;
static u32 context[5];
static u32 invoke_kind __attribute__((used));
static volatile u32 old_helper_calls;
static float clock_value __attribute__((used));
static u32 entry_address __attribute__((used));
/* HELPERS */
static int syscall(u32 n,u32 a,u32 b,u32 c) { int r; __asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c):"memory"); return r; }
static void finish(int failure) {
 static const char ok[]="PASS 31680 owned x86 locomotion terminal/sampler/repeat cases, x87, GPR, flags and stack\n";
 static const char bad[]="FAIL owned x86 locomotion execution\n";
 if(failure) { char text[11]; text[8]=32; text[9]=10; for(u32 j=0;j<14;j++){u32 v=j<5?context[j]:snapshot[j-5]; for(u32 k=0;k<8;k++)text[k]="0123456789abcdef"[(v>>(28-4*k))&15]; syscall(4,2,(u32)text,10);} } syscall(4,1,(u32)(failure?bad:ok),failure?sizeof(bad)-1:sizeof(ok)-1); syscall(1,failure,0,0); __builtin_unreachable();
}
static void copy(u32 target,const unsigned char *p,u32 n) {for(u32 i=0;i<n;i++)((volatile unsigned char*)target)[i]=p[i];}
extern void invoke(u32 player);
extern void observe(void);
extern void native_init_stub(void);
extern void old_command_stub(void);
__asm__(".text\n"
"invoke: pushal\n movl %esp,host_stack\n movl 36(%esp),%edi\n"
"fninit\n flds clock_value\n flds clock_value\n"
"movl $0x12345678,%eax\n movl $0x23456789,%ecx\n movl $0x3456789a,%edx\n"
"movl $0x456789ab,%ebx\n movl $0x56789abc,%ebp\n movl $0x6789abcd,%esi\n"
"cmpl $3,invoke_kind\n jne normal_registers\n movl %edi,%esi\n imull $52,%edi,%edi\n addl $0x4bb8c8,%edi\n"
"normal_registers: movl $0x500000,%esp\n pushl $0x247\n popfl\n jmp *entry_address\n"
"old_command_stub: pushfl\n incl old_helper_calls\n popfl\n jmp observe\n"
"native_init_stub: movl $0xffffddf3,0x930b9\n pushfl\n pushal\n movl 40(%esp),%eax\n movl %eax,native_args\n"
"movl 44(%esp),%edx\n movl %edx,native_args+4\n imull $52,%eax,%ecx\n"
"movl $0x428c0000,0x4bb8cc(%ecx)\n movl $0x428c0000,0x4bb8ec(%ecx)\n"
"movl $0x428c0000,0x4bae30(,%eax,4)\n popal\n popfl\n"
"movl $0xa1234567,%eax\n movl $0xb2345678,%ecx\n movl $0xc3456789,%edx\n"
"pushl $0x202\n popfl\n ret\n"
"observe: pushfl\n pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n"
"fstps argument\n fstps remaining\n fnstsw fpu_status\n movl host_stack,%esp\n popal\n ret\n");
static void word(u32 a,u32 v) {*(volatile unsigned short*)a=v;}
static void integer(u32 a,u32 v) {*(volatile u32*)a=v;}
static void floating(u32 a,float v) {*(volatile float*)a=v;}
void _start(void) {
 u32 mapping[6]={0x10000,0x510000,7,0x32,(u32)-1,0};
 if((u32)syscall(90,(u32)mapping,0,0)!=mapping[0])finish(1);
 /* INSTALL */
 *(volatile unsigned char*)0x18db30=0xe9;integer(0x18db31,(u32)observe-0x18db35);
 floating(0x1ed554,1.0f);floating(0x1ed8b0,0.00001f);
 *(volatile unsigned char*)0x90eb0=0xe9;integer(0x90eb1,(u32)native_init_stub-0x90eb5);
 *(volatile unsigned char*)0x930bd=0xe9;integer(0x930be,(u32)observe-0x930c2);
 *(volatile unsigned char*)0x68931=0xe9;integer(0x68932,(u32)old_command_stub-0x68936);
 for(u32 tuple=0;tuple<5;tuple++)
 for(u32 player=0;player<2;player++)for(u32 rate=60;rate<=120;rate+=30)
 for(u32 kind=0;kind<4;kind++)for(u32 control=0;control<24;control++)
 for(u32 phase=0;phase<11;phase++) {
  u32 actor=player*104, ctrl=player*52, desc=player*420;
  float dt=rate==90?2.0f/3.0f:rate==120?0.5f:1.0f;
  float residue=phase<8?phase/16.0f:phase==8?dt-0.000005f:phase==9?dt+0.000005f:dt+0.00002f;
  clock_value=kind==3 ? 2.0f : kind==2 ? 51.0f+residue : 48.0f+phase*0.5f;
  *(volatile unsigned char*)0x480b70=1;
  *(volatile unsigned char*)0x48e613=rate!=60;
  *(volatile unsigned char*)0x2fd55c=rate;
  floating(0x2fd558,dt);
  static const u32 primary[5]={2,0,6,330,336},subaction[5]={1,0,2,23,22};
  word(0x484c74+actor,primary[tuple]);word(0x484c76+actor,subaction[tuple]);
  *(volatile unsigned char*)(0x484c7b+actor)=0;
  floating(0x484c58+actor,1);floating(0x4badf8+player*4,1);floating(0x4bb8d0+ctrl,1);
  integer(0x4bb8d8+ctrl,0);word(0x4bb820+player*2,0);word(0x4bc2f0+player*2,0);
  word(0x4ba8d0+player*2,0);word(0x4badec+player*2,65535);
  floating(0x4bb8cc+ctrl,clock_value);floating(0x4bb8ec+ctrl,kind==3 ? 51.0f-dt-0.00001f+residue : clock_value);
  word(0x4badf4+player*2,kind==3?1:65534);word(0x4ba898+player*2,7);word(0x4ba7cc+player*2,7);
  integer(0x500000,player);integer(0x500004,7);
  word(0x4bb844+player*2,kind==3?0:21);word(0x4bbb48+desc,0);
  word(0x4bbb4a+desc,50);word(0x4bbb4c+desc,50);word(0x4bbb4e +desc,0);
  switch(control) {
   case 1: *(volatile unsigned char*)0x480b70=0;break;
   case 2: *(volatile unsigned char*)0x48e613=0;break;
   case 3: word(0x484c74+actor,3);break;
   case 4: word(0x484c76+actor,99);break;
   case 5: *(volatile unsigned char*)(0x484c7b+actor)=2;break;
   case 6: floating(0x484c58+actor,1.5f);break;
   case 7: floating(0x4badf8+player*4,1.5f);break;
   case 8: floating(0x4bb8d0+ctrl,1.5f);break;
   case 9: integer(0x4bb8d8+ctrl,1);break;
   case 10: word(0x4bb820+player*2,1);break;
   case 11: word(0x4bc2f0+player*2,1);break;
   case 12: word(0x4ba8d0+player*2,1);break;
   case 13: word(0x4badec+player*2,0);break;
   case 14: floating(0x4bb8ec+ctrl,clock_value+1);break;
   case 15: word(0x4bb844+player*2,65535);break;
   case 16: word(0x4bbb48+desc,1);word(0x4bbb4a+desc,31);break;
   case 17: word(0x4bbb4e +desc,1);break;
   case 18: if(kind==2||kind==3)word(0x4badf4+player*2,0);break;
   case 19: if(kind==2)integer(0x500004,8);else if(kind==3)word(0x4ba7cc+player*2,8);break;
   case 20: if(kind==2) {
    clock_value=50.75f;floating(0x4bb8cc+ctrl,clock_value);floating(0x4bb8ec+ctrl,clock_value);
   }else if(kind==3)floating(0x4bb8ec+ctrl,50.0f);break;
   case 21: if(kind==2) {
    clock_value=52.0f;floating(0x4bb8cc+ctrl,clock_value);floating(0x4bb8ec+ctrl,clock_value);
   }else if(kind==3)floating(0x4bb8ec+ctrl,53.0f);break;
   case 22: *(volatile unsigned char*)(0x484c7b+actor)=2;break;
   case 23: *(volatile unsigned char*)(0x484c7b+actor)=3;break;
  }
  entry_address=kind==3 ? 0x92f8b : kind==2 ? 0x930b8 : kind ? 0x9107d : 0x910b9;
  *(volatile unsigned char*)entry_address=0xe8;
  integer(entry_address+1,0x701c1-entry_address-5);
  /* Original return address is retained even while the helper is active. */
  invoke_kind=kind;old_helper_calls=0;
  float old_pose=*(volatile float*)(0x4bb8ec+ctrl);
  context[0]=player;context[1]=rate;context[2]=kind;context[3]=control;context[4]=phase; invoke(player);
  volatile float expected=clock_value;
  if(kind<2 && rate!=60 && (control==0 || (control>=16 && control<=21))) {
   if(!kind) expected=clock_value+dt-1;
   else if((control==0 || control>=18) && clock_value>=50)expected=50;
  }
  if(kind==3) {
   double r=(double)old_pose+(double)dt+(double)(*(volatile float*)0x1ed8b0)-51.0;
   int positive=rate==90 && tuple==2 && control==0 && r>=0 && r<(double)dt+(double)(*(volatile float*)0x1ed8b0);
   if(positive)expected=(float)(2.0+r);
   if(*(volatile float*)(0x4bb8cc+ctrl)!=expected ||
      *(volatile float*)(0x4bb8ec+ctrl)!=old_pose || old_helper_calls!=(positive?0U:1U))finish(1);
  }
  if(kind==2) {
   volatile float expected_clock=70.0f;
   if(rate!=60 && control==0 && phase!=10) expected_clock=70.0f+(clock_value-51.0f);
   if(*(volatile float*)(0x4bb8cc+ctrl)!=expected_clock ||
      *(volatile float*)(0x4bb8ec+ctrl)!=expected_clock ||
      *(volatile float*)(0x4bae30+player*4)!=expected_clock ||
      native_args[0]!=player || native_args[1]!=(control==19?8:7))finish(1);
  }
  if((fpu_status & 0x3800) || argument!=expected || remaining!=((kind==1)?expected:clock_value) ||
    snapshot[0]!=(kind==3?0x4bb8c8+ctrl:player) || snapshot[1]!=(kind==3?player:0x6789abcd) || snapshot[2]!=0x56789abc ||
    snapshot[3]!=(kind==2?0x500000-4:0x500000-8) || snapshot[4]!=0x456789ab || snapshot[5]!=(kind==2?0xc3456789:0x3456789a) ||
    snapshot[6]!=(kind==2?0xb2345678:0x23456789) || snapshot[7]!=(kind==2?0xa1234567:0x12345678) || snapshot[8]!=(kind==2?0x202:0x247))finish(1);
 }
 finish(0);
}
