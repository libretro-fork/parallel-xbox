/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Execute only owned instructions and synthetic call/return scaffolding. */
typedef unsigned u32;
static u32 host_stack __attribute__((used));
static volatile u32 snapshot[9];
static volatile float top,below;
static volatile unsigned short status;
static u32 entry_address __attribute__((used)),before __attribute__((used)),initial_flags __attribute__((used));
/* HELPERS */
static int sys(u32 n,u32 a,u32 b,u32 c){int v;__asm__ volatile("int $0x80":"=a"(v):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return v;}
static void finish(int bad){static const char yes[]="PASS25944 tank constructor/countdown ABI cases\n";static const char no[]="FAIL tank wrapper execution\n";sys(4,1,(u32)(bad?no:yes),bad?sizeof(no)-1:sizeof(yes)-1);sys(1,bad,0,0);__builtin_unreachable();}
static void copy(u32 a,const unsigned char*b,u32 n){for(u32 i=0;i<n;i++)((volatile unsigned char*)a)[i]=b[i];}
extern void invoke(void);
__asm__(".text\ninvoke: pushal\n movl %esp,host_stack\n movl before,%eax\n"
"movl $0x23456789,%ecx\n movl $0x3456789a,%edx\n movl $0x456789ab,%ebx\n"
"movl $0x56789abc,%ebp\n movl $0x6789abcd,%esi\n movl $0x789abcde,%edi\n"
"fninit\n fld1\n fldz\n movl $0x500000,%esp\n pushl $observe\n pushl initial_flags\n popfl\n jmp *entry_address\n"
"observe: pushfl\n pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n"
"fstps top\n fstps below\n fnstsw status\n movl host_stack,%esp\n popal\n ret\n");
void _start(void){u32 map[6]={0x10000,0x910000,7,0x32,(u32)-1,0};if((u32)sys(90,(u32)map,0,0)!=map[0])finish(1);
 /* INSTALL */
 for(u32 rate=60;rate<=120;rate+=30)for(u32 v=0;v<=1080;v++)for(u32 owned=0;owned<2;owned++)for(u32 cf=0;cf<2;cf++)for(u32 form=0;form<2;form++){
  before=0x12340000|v;*(volatile unsigned short*)0x890bc4=v|(owned?0x8000:0);*(volatile unsigned char*)0x2fd55c=rate;
  initial_flags=0x246|cf;entry_address=form==0?STORE:TICK;invoke();
  u32 step=rate==90?4:rate==120?3:6;
  u32 want=form==0?((v*6)|0x8000)&65535:owned?(v>step?0x8000+v-step:0):(v-1)&65535;
  if(snapshot[0]!=0x789abcde||snapshot[1]!=0x6789abcd||snapshot[2]!=0x56789abc||snapshot[3]!=0x4ffffc||snapshot[4]!=0x456789ab||snapshot[5]!=0x3456789a||snapshot[6]!=0x23456789||snapshot[7]!=before||top!=0||below!=1||status)finish(1);
  if(*(volatile unsigned short*)0x890bc4!=want)finish(1);
  if(form==0){if(snapshot[8]!=initial_flags)finish(1);}else{
   u32 flags;unsigned short predecessor=(want+1)&65535;
   __asm__ volatile("pushl %2;popfl;decw %1;pushfl;popl %0":"=r"(flags),"+r"(predecessor):"r"(initial_flags):"cc");
   if((snapshot[8]&0x8d5)!=(flags&0x8d5))finish(1);
  }
 }
 finish(0);
}
