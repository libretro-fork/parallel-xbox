/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Owned helper instructions and synthetic call context; no game code. */
typedef unsigned u32;
static u32 host_stack __attribute__((used));
static volatile u32 snapshot[9];
static volatile float top,below;
static volatile unsigned short status;
static u32 native_duration __attribute__((used));
static u32 entry_address __attribute__((used));
/* HELPERS */
static int syscall(u32 n,u32 a,u32 b,u32 c){int v;__asm__ volatile("int $0x80":"=a"(v):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return v;}
static void finish(int bad){static const char ok[]="PASS owned mode4 counter/producer ABI, mask, rates and x87\n";static const char no[]="FAIL owned mode4 execution\n";syscall(4,1,(u32)(bad?no:ok),bad?sizeof(no)-1:sizeof(ok)-1);syscall(1,bad,0,0);__builtin_unreachable();}
static void copy(u32 a,const unsigned char*b,u32 n){for(u32 i=0;i<n;i++)((volatile unsigned char*)a)[i]=b[i];}
extern void invoke(u32 camera,u32 producer);
__asm__(".text\n"
"invoke: pushal\n movl %esp,host_stack\n movl 36(%esp),%ebp\n movl 40(%esp),%eax\n"
"movl $0x23456789,%ecx\n testl %eax,%eax\n movl $0x12345678,%eax\n jz counterregs\n movl %ebp,%eax\n movl native_duration,%ecx\n"
"counterregs: movl $0x3456789a,%edx\n movl $0x456789ab,%ebx\n movl $0x6789abcd,%esi\n movl $0x789abcde,%edi\n"
"fninit\n fld1\n fldz\n movl $0x500000,%esp\n pushl $observe\n pushl $0x247\n popfl\n jmp *entry_address\n"
"observe: pushfl\n pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n fstps top\n fstps below\n fnstsw status\n movl host_stack,%esp\n popal\n ret\n");
void _start(void){
 u32 map[6]={0x10000,0x510000,7,0x32,(u32)-1,0};if((u32)syscall(90,(u32)map,0,0)!=map[0])finish(1);
 /* INSTALL */
 for(u32 mask=0;mask<32;mask++)for(u32 camera=0;camera<7;camera++)
 for(u32 rate=60;rate<=120;rate+=30)for(u32 producer=0;producer<3;producer++)
 for(u32 d=0;d<5;d++){
  const u32 durations[]={0xffffffff,0,1,60,300};native_duration=durations[d];
  u32 a=camera<5?0x3c29c0+camera*0xcc0:camera==5?0x3c29c1:0x3c29c0+5*0xcc0;
  u32 owned=camera<5&&((mask>>camera)&1);
  *(volatile u32*)MARKER=0xd0430000|mask;*(volatile unsigned char*)0x2fd55c=rate;
  *(volatile u32*)(a+0x800)=108;*(volatile u32*)(a+0x7fc)=producer==2?0:360;
  entry_address=producer==2?RESET:producer?PRODUCER:COUNTER;invoke(a,producer);
  u32 eax=producer?a:0x12345678,ecx=producer?native_duration:0x23456789;
  u32 edx=producer?0x3456789a:108+(owned?(rate==90?3:rate==120?2:5):0);
  if(snapshot[0]!=0x789abcde||snapshot[1]!=0x6789abcd||snapshot[2]!=a||snapshot[3]!=0x4ffffc||snapshot[4]!=0x456789ab||snapshot[5]!=edx||snapshot[6]!=ecx||snapshot[7]!=eax||snapshot[8]!=0x247||top!=0||below!=1||status)finish(1);
  if(producer==1&&*(volatile u32*)(a+0x7fc)!=(owned?((int)native_duration>0?native_duration:1)*6:native_duration))finish(1);
  if(producer==2&&(*(volatile u32*)(a+0x7fc)!=(owned?6:0)||*(volatile u32*)(a+0xae8)!=0x6789abcd))finish(1);
 }
 *(volatile u32*)MARKER=0x90909090;*(volatile unsigned char*)0x74441=0xcc;
 *(volatile u32*)(0x3c29c0+0x7fc)=0;entry_address=RESET;invoke(0x3c29c0,2);
 if(*(volatile u32*)(0x3c29c0+0x7fc))finish(1);
 finish(0);
}
