/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Synthetic saved-call context; no game assets or RNG stub is needed. */
typedef unsigned u32;static u32 host_stack __attribute__((used)),entry_address __attribute__((used));static volatile u32 snapshot[9];static volatile float top,below;static volatile unsigned short status;
/* HELPERS */
static int sys(u32 n,u32 a,u32 b,u32 c){int v;__asm__ volatile("int $0x80":"=a"(v):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return v;}
static void finish(int bad){static const char yes[]="PASS oscillator RXcode native/legacy/phase/OFF/ABI/flag contexts\n",no[]="FAIL oscillator context\n";sys(4,1,(u32)(bad?no:yes),bad?sizeof(no)-1:sizeof(yes)-1);sys(1,bad,0,0);__builtin_unreachable();}
static void copy(u32 a,const unsigned char*b,u32 n){for(u32 i=0;i<n;i++)((volatile unsigned char*)a)[i]=b[i];}
extern void invoke(void);extern void observe(void);
__asm__(".text\ninvoke:pushal\nmovl %esp,host_stack\nmovl $0x11111111,%eax\nmovl $0x22222222,%ecx\nmovl $0x33333333,%edx\nxorl %ebx,%ebx\nmovl $0x55555555,%ebp\nmovl $0x66666666,%esi\nmovl $0x77777777,%edi\nfninit\nfld1\nfldz\nmovl $0x500000,%esp\npushl $observe\npushl $0x247\npopfl\njmp *entry_address\nobserve:pushfl\npushal\nmovl %esp,%esi\nmovl $snapshot,%edi\nmovl $9,%ecx\ncld\nrep movsl\nfstps top\nfstps below\nfnstsw status\nmovl host_stack,%esp\npopal\nret\n");
void _start(void){u32 map[6]={0x10000,0x910000,7,0x32,(u32)-1,0};if((u32)sys(90,(u32)map,0,0)!=map[0])finish(1);
 /* INSTALL */
 unsigned char cleanup[]={0xc7,0x05,0,0,0x90,0,1,0,0,0,0xe9,0,0,0,0};u32 rel=(u32)&observe-0xebbc0;for(unsigned i=0;i<4;i++)cleanup[11+i]=rel>>(8*i);copy(0xebbb1,cleanup,sizeof(cleanup));
 /* PROTECT */
 if(sys(125,0xeb000,4096,5))finish(1);
#ifdef OSCILLATOR_TEXT_WRITE
 *(volatile u32*)TEXT_PAGE=0;finish(0);
#endif
 const u32 counters[]={0,17,0x7fffffff,0x80000000,0x80000001,0x80000002,0x80000003,0x80000004,0x80000005,0x80000000+128720591,0xffffffff};
 for(u32 config=0;config<10;config++)for(u32 rate=60;rate<=120;rate+=30)for(u32 i=0;i<11;i++)for(u32 timer=0;timer<3;timer++){
  *(volatile unsigned char*)0x480b70=config==1?0:1;*(volatile u32*)0x4a0474=config==2?1:config==8?0:config==9?4:2;*(volatile unsigned char*)0x48e611=config==3?2:0;*(volatile unsigned char*)0x484d74=config==4?0x35:0x49;*(volatile unsigned char*)0x48e613=config==5?0:1;*(volatile unsigned char*)0x2fd55c=rate;*(volatile u32*)0x2fd558=config==6?0:rate==90?0x3f2aaaab:rate==120?0x3f000000:0x3f800000;
  u32 word=counters[i],wait=timer==2?0xffffffff:timer?61:0;*(volatile u32*)0x86cd50=word;*(volatile u32*)0x86cf6c=wait;*(volatile u32*)0x900000=0;
  entry_address=ENTRY;invoke();u32 phase=word&0x80000000?(word&0x7fffffff)%6:0;u32 enabled=(config==0||config==7)&&rate!=60&&(!(word&0x80000000)||(word&0x7fffffff)<128720592);u32 held=enabled&&phase+(rate==90?4:3)<6;
  if(*(volatile u32*)0x900000!=held||*(volatile u32*)0x86cd50!=word||*(volatile u32*)0x86cf6c!=wait)finish(1);
  if(snapshot[0]!=0x77777777||snapshot[1]!=0x66666666||snapshot[2]!=0x55555555||snapshot[3]!=0x4ffffc||snapshot[4]!=0||snapshot[5]!=0x33333333||snapshot[6]!=0x22222222||snapshot[7]!=0x11111111||top!=0||below!=1||status)finish(1);
  u32 flags=0x247;if(!held)__asm__ volatile("pushl $0x247;popfl;cmpl $0,%1;pushfl;popl %0":"=r"(flags):"r"(wait):"cc");
  if((snapshot[8]&0x8d5)!=(flags&0x8d5))finish(1);
 }
 finish(0);
}
