/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Owned x87 selector instructions only: no game executable or C runtime. */
typedef unsigned u32;
static volatile u32 snapshot[9];
static u32 host_stack __attribute__((used));
static double incoming __attribute__((used)) = 0.25, result __attribute__((used));
/* HELPERS */
static int system_call(u32 n,u32 a,u32 b,u32 c){int r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return r;}
static void finish(int failed){static const char pass[]="PASS 9216 owned x87 blend selectors: actor/group/rate/speed/native/preview, flags, registers and stack\n";static const char fail[]="FAIL owned x87 blend selector\n";system_call(4,1,(u32)(failed?fail:pass),failed?sizeof(fail)-1:sizeof(pass)-1);system_call(1,failed,0,0);__builtin_unreachable();}
static void copy(u32 a,const unsigned char*b,u32 n){for(u32 i=0;i<n;i++)((volatile unsigned char*)a)[i]=b[i];}
extern void invoke(u32 actor),capture(void);
__asm__(".text\ninvoke: pushal\n movl %esp,host_stack\n movl 36(%esp),%esi\n"
"movl $0x500000,%esp\n pushl $0x8d7\n popfl\n"
"movl $0x12345678,%eax\n movl $0x23456789,%ecx\n movl $0x3456789a,%edx\n"
"movl $0x456789ab,%ebx\n movl $0x56789abc,%ebp\n movl $0x789abcde,%edi\n"
"fninit\n fldl incoming\n jmp *entry_address\n"
"capture: pushfl\n pushal\n fstpl result\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n movl host_stack,%esp\n popal\n ret\n");
static const u32 entry_address __attribute__((used))=0x8c6a4;
void _start(void)
{
 u32 m[6]={0x10000,0x900000,7,0x32,(u32)-1,0};
 if((u32)system_call(90,(u32)m,0,0)!=m[0])finish(1);
 /* INSTALL */
 *(volatile unsigned char*)0x8c6aa=0xe9;
 *(volatile u32*)0x8c6ab=(u32)capture-0x8c6af;
 *(volatile u32*)0x1ed480=0x3f000000;
 *(volatile u32*)0x1ed8b0=0x3727c5ac;
 const u32 actors[]={0,1,2,0xffffffff},groups[]={0,2,3,96,98,1};
 for(u32 rate=60;rate<=120;rate+=30)for(u32 flag=0;flag!=2;flag++)
 for(u32 scene=0;scene!=4;scene++)for(u32 menu=0;menu!=2;menu++)
 for(u32 a=0;a!=4;a++)for(u32 g=0;g!=6;g++)for(u32 mask=0;mask!=8;mask++){
  u32 actor=actors[a],group=groups[g];
  *(volatile unsigned char*)0x2fd55c=rate;*(volatile unsigned char*)0x48e613=flag;
  *(volatile unsigned char*)0x480b70=scene;*(volatile unsigned char*)0x8612ad=menu?3:0;
  if(actor<=1){
   *(volatile u32*)(0x484c58+actor*0x68)=mask&1?0x3f800000:0x3fc00000;
   *(volatile u32*)(0x4badf8+actor*4)=mask&2?0x3f800000:0x3fc00000;
   *(volatile u32*)(0x4bb8d0+actor*0x34)=mask&4?0x3f800000:0x3fc00000;
   *(volatile unsigned char*)(0x484c7b+actor*0x68)=group;
  }
  invoke(actor);
  u32 fractional=actor<=1&&flag&&rate!=60&&(mask&1)&&
   ((scene==0&&menu&&group==0)||(scene==1&&(group==2||group==3)&&mask==7));
  union{u32 bits;float value;}eps={0x3727c5ac};
  double expected=incoming+(fractional?(double)eps.value:0.5);
  if(result!=expected||snapshot[3]+4!=0x500000||snapshot[0]!=0x789abcde||snapshot[1]!=actor||
   snapshot[2]!=0x56789abc||snapshot[4]!=0x456789ab||snapshot[5]!=0x3456789a||
   snapshot[6]!=0x23456789||snapshot[7]!=0x12345678||(snapshot[8]&0x8d5)!=0x8d5)finish(1);
 }
 finish(0);
}
