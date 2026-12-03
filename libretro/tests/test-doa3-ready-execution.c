/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Execute only owned instructions and synthetic call/return scaffolding. */
typedef unsigned u32;
static u32 host_stack __attribute__((used));
static volatile u32 snapshot[9];
static volatile float top,below;
static volatile unsigned short status;
static u32 entry_address __attribute__((used)),before __attribute__((used));
/* HELPERS */
static int sys(u32 n,u32 a,u32 b,u32 c){int v;__asm__ volatile("int $0x80":"=a"(v):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return v;}
static void finish(int bad){static const char yes[]="PASS3024 Get Ready/KO delegation, terminal and constructor ABI cases\n";static const char no[]="FAIL Get Ready wrapper execution\n";sys(4,1,(u32)(bad?no:yes),bad?sizeof(no)-1:sizeof(yes)-1);sys(1,bad,0,0);__builtin_unreachable();}
static void copy(u32 a,const unsigned char*b,u32 n){for(u32 i=0;i<n;i++)((volatile unsigned char*)a)[i]=b[i];}
extern void invoke(void);
__asm__(".text\ninvoke: pushal\n movl %esp,host_stack\n movl before,%eax\n"
"movl $0x23456789,%ecx\n movl $0x3456789a,%edx\n movl $0x456789ab,%ebx\n"
"movl $0x56789abc,%ebp\n movl $0x6789abcd,%esi\n movl $0x789abcde,%edi\n"
"fninit\n fld1\n fldz\n movl $0x500000,%esp\n pushl $observe\n pushl $0x247\n popfl\n jmp *entry_address\n"
"observe: pushfl\n pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n"
"fstps top\n fstps below\n fnstsw status\n movl host_stack,%esp\n popal\n ret\n");
void _start(void){u32 map[6]={0x10000,0x510000,7,0x32,(u32)-1,0};if((u32)sys(90,(u32)map,0,0)!=map[0])finish(1);
 /* INSTALL */
 for(u32 kind=0;kind<21;kind++)for(u32 rate=60;rate<=120;rate+=30)for(u32 v=0;v<8;v++)for(u32 ko=0;ko<2;ko++)for(u32 form=0;form<3;form++){
  const u32 remaining[]={1,2,3,4,5,6,120,360};before=remaining[v]-1;
  *(volatile u32*)0x4917c8=kind;*(volatile unsigned char*)0x2fd55c=rate;
  *(volatile unsigned char*)0x52e52=ko?0x67:0x0f;
  entry_address=form==0?STORE:form==1?0x52e3e:0x52fa5;invoke();
  u32 step=(kind==4||kind==20||(kind==5&&ko))?(rate==90?4:rate==120?3:6):1;
  u32 eax=form==0?remaining[v]-step:before;
  u32 edx=form==2?360:0x3456789a;u32 ecx=form==1?360:0x23456789;
  if(snapshot[0]!=0x789abcde||snapshot[1]!=0x6789abcd||snapshot[2]!=0x56789abc||snapshot[3]!=0x4ffffc||snapshot[4]!=0x456789ab||snapshot[5]!=edx||snapshot[6]!=ecx||snapshot[7]!=eax||snapshot[8]!=0x247||top!=0||below!=1||status)finish(1);
  if(form==0&&*(volatile u32*)0x4917cc!=eax)finish(1);
 }
 finish(0);
}
