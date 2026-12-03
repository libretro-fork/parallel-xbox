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
static void finish(int bad){static const char yes[]="PASS600 Genra RXcode/RWcounter ABI/reset/wrap contexts\n";static const char no[]="FAIL Genra phase wrapper execution\n";sys(4,1,(u32)(bad?no:yes),bad?sizeof(no)-1:sizeof(yes)-1);sys(1,bad,0,0);__builtin_unreachable();}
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
 {const unsigned char oldstore[]={0xa3,0xe8,0xd7,0x06,0x00,0xc3};copy(0x6da76,oldstore,6);}
 /* PROTECT */
 if(sys(125,0x6d000,4096,5))finish(1);
#ifdef GENRA_TEST_RO_WRITE
 before=0x12345678;initial_flags=0x247;entry_address=0x6da76;invoke();finish(0);
#endif
 const u32 raws[]={0,1,2808,21453431,0x7fffffff};const u32 phases[]={0,3,6,128720589,128720591};
 for(u32 rate=60;rate<=120;rate+=30)for(u32 v=0;v<5;v++)for(u32 p=0;p<5;p++)for(u32 owned=0;owned<2;owned++)for(u32 cf=0;cf<2;cf++)for(u32 form=0;form<2;form++){
  u32 raw=owned?0x80000000|phases[p]:raws[v];before=0x12345678;*(volatile u32*)0x86cd50=raw;*(volatile unsigned char*)0x2fd55c=rate;
  initial_flags=0x246|cf;entry_address=form==0?READ:ADVANCE;invoke();
  u32 eax=form?before:owned?phases[p]/6:raw;
  if(snapshot[0]!=0x789abcde||snapshot[1]!=0x6789abcd||snapshot[2]!=0x56789abc||snapshot[3]!=0x4ffffc||snapshot[4]!=0x456789ab||snapshot[5]!=0x3456789a||snapshot[6]!=0x23456789||snapshot[7]!=eax||top!=0||below!=1||status)finish(1);
  u32 flags=initial_flags,want=raw;
  if(form){u32 original=raw;__asm__ volatile("pushl %2;popfl;incl %1;pushfl;popl %0":"=r"(flags),"+r"(original):"r"(initial_flags):"cc");
   u32 base=owned?phases[p]:(raw%21453432)*6;want=0x80000000|((base+(rate==90?4:rate==120?3:6))%128720592);
  }
  if((snapshot[8]&0x8d5)!=(flags&0x8d5)||*(volatile u32*)0x86cd50!=want)finish(1);
 }
 finish(0);
}
