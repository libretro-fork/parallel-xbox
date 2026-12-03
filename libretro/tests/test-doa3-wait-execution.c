/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Execute only owned helper bytes and an owned native-yield ABI stub. */
typedef unsigned u32;
static volatile u32 snapshot[9], saved_return, saved_argument, final_stack;
static u32 host_stack __attribute__((used));
static u32 entry_address __attribute__((used)), argument __attribute__((used));
static u32 countdown __attribute__((used));
/* HELPERS */
static int system_call(u32 n,u32 a,u32 b,u32 c){int r;__asm__ volatile("int $0x80":"=a"(r):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return r;}
static void finish(int failure){static const char pass[]="PASS actual x86 wait calls: tail counts, native cases, registers, flags and suspended return ABI\n";static const char fail[]="FAIL actual x86 wait calls\n";system_call(4,1,(u32)(failure?fail:pass),failure?sizeof(fail)-1:sizeof(pass)-1);system_call(1,failure,0,0);__builtin_unreachable();}
static void copy(u32 target,const unsigned char*src,u32 size){for(u32 i=0;i<size;i++)((volatile unsigned char*)target)[i]=src[i];}
extern void invoke(void),capture(void),completed(void);
__asm__(".text\n"
"invoke: pushal\n movl %esp,host_stack\n"
"movl $0x12345678,%eax\n movl $0x23456789,%ecx\n movl $0x3456789a,%edx\n"
"movl $0x456789ab,%ebx\n movl countdown,%ebp\n movl countdown,%esi\n movl $0x789abcde,%edi\n"
"movl $0x500000,%esp\n pushl argument\n pushl $0x246\n popfl\n jmp *entry_address\n"
"capture: pushfl\n pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n"
"movl 36(%esp),%eax\n movl %eax,saved_return\n movl 40(%esp),%eax\n movl %eax,saved_argument\n"
/* Retained helper has returned to the native yield entry; preserve an actual
 * suspended return/argument pair while returning to the host fixture. */
"movl host_stack,%esp\n popal\n ret\n"
"resume_wait: pushal\n movl %esp,host_stack\n movl $0x4fffd4,%esp\n popal\n popfl\n ret $4\n"
"completed: movl %esp,final_stack\n movl host_stack,%esp\n popal\n ret\n");
extern void resume_wait(void);
void _start(void){
 u32 mapping[6]={0x10000,0x910000,7,0x32,(u32)-1,0};
 if((u32)system_call(90,(u32)mapping,0,0)!=mapping[0])finish(1);
 /* INSTALL */
 *(volatile unsigned char*)0x9e562=0xe9;*(volatile u32*)0x9e563=(u32)capture-0x9e567;
 const u32 calls[]={0x79519,0x7170f,0x71cb2},phases[]={0,2,3},counts[]={0,1,2,3,60,300,301};
 for(u32 c=0;c<3;c++){
  entry_address=calls[c];u32 ret=calls[c]+5;*(volatile unsigned char*)ret=0xe9;*(volatile u32*)(ret+1)=(u32)completed-ret-5;
  for(u32 rate=60;rate<=120;rate+=30)for(u32 flag=0;flag<2;flag++)for(u32 state=0;state<2;state++)for(u32 phase=0;phase<7;phase++)for(u32 n=0;n<7;n++)for(u32 counter=0;counter<6;counter++)for(u32 arg=0;arg<3;arg++)for(u32 validstep=0;validstep<2;validstep++){
   countdown=counts[n];argument=arg;
   *(volatile unsigned char*)0x2fd55c=rate;*(volatile unsigned char*)0x48e613=flag;*(volatile unsigned char*)0x480b70=state;
   *(volatile u32*)0x2fd558=validstep?(rate==90?0x3f2aaaab:rate==120?0x3f000000:0x3f800000):0x3f800001;
   *(volatile u32*)0x4a0474=phase;*(volatile u32*)0x4a04dc=countdown;*(volatile u32*)0x1c3360=counter;
   invoke();
   u32 extend=arg==1&&flag&&state==1&&phase==phases[c]&&countdown>=1&&countdown<=300&&validstep&&((rate==90&&counter%3==2)||(rate==120&&counter%2==1));
   if(saved_argument!=arg+extend||saved_return!=ret||snapshot[3]!=0x4ffff4||snapshot[0]!=0x789abcde||snapshot[1]!=countdown||snapshot[2]!=countdown||snapshot[4]!=0x456789ab||snapshot[5]!=0x3456789a||snapshot[6]!=0x23456789||snapshot[7]!=0x12345678||(snapshot[8]&0xcd5)!=0x44)finish(1);
   resume_wait();if(final_stack!=0x500000)finish(1);
  }
 }
 finish(0);
}
