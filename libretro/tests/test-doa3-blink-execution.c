/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Synthetic ABI/RNG scaffolding. Optional source test executes original RNG. */
typedef unsigned u32;
static u32 host_stack __attribute__((used)),entry_address __attribute__((used));
static volatile u32 snapshot[9];static volatile float top,below;static volatile unsigned short status;
/* HELPERS */
static int sys(u32 n,u32 a,u32 b,u32 c){int v;__asm__ volatile("int $0x80":"=a"(v):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return v;}
static void finish(int bad){static const char yes[]="PASS blink RXcode/RWcounter ABI, inclusive countdown, reverse, RNG opportunity and OFF contexts\n",no[]="FAIL blink execution\n";sys(4,1,(u32)(bad?no:yes),bad?sizeof(no)-1:sizeof(yes)-1);sys(1,bad,0,0);__builtin_unreachable();}
static void copy(u32 a,const unsigned char*b,u32 n){for(u32 i=0;i<n;i++)((volatile unsigned char*)a)[i]=b[i];}
extern void invoke(void);
__asm__(".text\ninvoke:pushal\nmovl %esp,host_stack\nmovl $0x11111111,%eax\nmovl $0x22222222,%ecx\nmovl $0x33333333,%edx\nmovl $0x44444444,%ebx\nmovl $0x55555555,%ebp\nmovl $0x66666666,%esi\nmovl $0x77777777,%edi\nfninit\nfld1\nfldz\nmovl $0x500000,%esp\npushl $observe\njmp *entry_address\nobserve:pushfl\npushal\nmovl %esp,%esi\nmovl $snapshot,%edi\nmovl $9,%ecx\ncld\nrep movsl\nfstps top\nfstps below\nfnstsw status\nmovl host_stack,%esp\npopal\nret\n");
void _start(void){u32 map[6]={0x10000,0x910000,7,0x32,(u32)-1,0};if((u32)sys(90,(u32)map,0,0)!=map[0])finish(1);
 /* INSTALL */
 {const unsigned char rng[]={0xff,0x05,0,0,0x90,0,0xb8,7,0,0,0,0xc3};copy(0x159d10,rng,sizeof(rng));}
 /* PROTECT */
 if(sys(125,0x159000,4096,5))finish(1);
#ifdef BLINK_TEST_TEXT_WRITE
 *(volatile u32*)TEXT_PAGE=1;finish(0);
#endif
 for(u32 direction=0;direction<2;direction++)for(u32 rate=60;rate<=120;rate+=30)for(u32 phase=0;phase<6;phase++)for(u32 c=0;c<=120;c++)for(u32 state=0;state<2;state++){
  if(!state&&c>80)continue;
  *(volatile unsigned char*)0x2fd55c=rate;*(volatile u32*)0x900000=0;
  for(u32 i=0;i<8;i++){*(volatile u32*)(0x39cc98+24*i)=0x80000000|(phase<<16)|c;*(volatile u32*)(0x39cc9c+24*i)=state;}
  entry_address=direction?REVERSE:FORWARD;invoke();
  u32 p=phase+(rate==90?4:rate==120?3:6),due=p>=6,ns=state,nc=c,rng=0;if(due){p-=6;if(direction){nc+=2;if(nc>(state?120:80)){ns=1-state;nc=state?80:7;rng=state?0:8;}}else if(c)nc--;else{ns=1-state;nc=state?80:7;rng=state?0:8;}}
  u32 want=0x80000000|(p<<16)|nc;
  for(u32 i=0;i<8;i++)if(*(volatile u32*)(0x39cc98+24*i)!=want||*(volatile u32*)(0x39cc9c+24*i)!=ns)finish(1);
  if(*(volatile u32*)0x900000!=rng||snapshot[0]!=0x77777777||snapshot[1]!=0x66666666||snapshot[2]!=0x55555555||snapshot[3]!=0x4ffffc||snapshot[4]!=0x44444444||top!=0||below!=1||status)finish(1);
 }
 finish(0);
}
