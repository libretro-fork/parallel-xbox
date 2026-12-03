/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Execute only owned packets and independent synthetic downstream contracts. */
typedef unsigned u32;
static u32 host_stack __attribute__((used));
static volatile u32 snapshot[9], observed_color, observed_elapsed, observed_end, observed_zoom[4];
static volatile float ratio, top, below;
static volatile unsigned short status,control;
static const unsigned short initial_control __attribute__((used))=0x0a7f;
static u32 entry_address __attribute__((used)), initial_flags __attribute__((used));
static u32 argc __attribute__((used)),args[4] __attribute__((used));
/* HELPERS */
/* EXPECTATIONS */
static int sys(u32 n,u32 a,u32 b,u32 c){int v;__asm__ volatile("int $0x80":"=a"(v):"a"(n),"b"(a),"c"(b),"d"(c):"memory");return v;}
static void finish(int bad){static const char yes[]="PASS radial RXcode/RWclock curve/fade/zoom/composite physical laws\n";static const char no[]="FAIL radial wrapper execution\n";sys(4,1,(u32)(bad?no:yes),bad?sizeof(no)-1:sizeof(yes)-1);sys(1,bad,0,0);__builtin_unreachable();}
static void copy(u32 a,const unsigned char*b,u32 n){for(u32 i=0;i<n;i++)((volatile unsigned char*)a)[i]=b[i];}
extern void invoke(void),stub_curve(void),stub_curve_end(void),stub_zoom(void),stub_zoom_end(void),stub_composite(void),stub_composite_end(void);
__asm__(".text\ninvoke: pushal\n movl %esp,host_stack\n movl $0x500000,%esp\n movl argc,%ecx\n"
"testl %ecx,%ecx\n jz 2f\n1: pushl args-4(,%ecx,4)\n loop 1b\n2: pushl $observe\n"
"movl $0x12345678,%eax\nmovl $0x492334,%ecx\nmovl $0x3456789a,%edx\nmovl $0x456789ab,%ebx\n"
"movl $0x56789abc,%ebp\nmovl $0x6789abcd,%esi\nmovl $0x789abcde,%edi\n"
"fninit\n fldcw initial_control\n fld1\n fldz\n pushl initial_flags\n popfl\n jmp *entry_address\n"
"observe: pushfl\n pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n"
"fstps top\n fstps below\n fnstsw status\n fnstcw control\n movl host_stack,%esp\n popal\n ret\n"
"stub_curve: movl 4(%ecx),%eax\n movl %eax,observed_elapsed\n movl 8(%ecx),%edx\n movl %edx,observed_end\n"
"cmpl %edx,%eax\n jle 3f\n movl %edx,%eax\n movl %eax,4(%ecx)\n3: fildl 4(%ecx)\n fidivl 8(%ecx)\n fstps ratio\n"
"cmpb $0,0x47e795\n jne 4f\n incl 4(%ecx)\n4: movl $0x3f828f5c,%eax\nmovl $0x3f800000,%ecx\nmovl $4,%edx\nret $8\nstub_curve_end:\n"
"stub_zoom: movl 8(%esp),%eax\nmovl (%eax),%edx\nmovl %edx,observed_zoom\nmovl 4(%eax),%edx\nmovl %edx,observed_zoom+4\n"
"movl 12(%esp),%edx\nmovl %edx,observed_zoom+8\nmovl 16(%esp),%edx\nmovl %edx,observed_zoom+12\nret $16\nstub_zoom_end:\n"
"stub_composite: movl 4(%esp),%eax\nmovl %eax,observed_color\nret $4\nstub_composite_end:\n");
static void basics(void){if(snapshot[0]!=0x789abcde||snapshot[1]!=0x6789abcd||snapshot[2]!=0x56789abc||snapshot[3]!=0x4ffffc||snapshot[4]!=0x456789ab||top!=0||below!=1||(status&~0x20)||control!=initial_control)finish(__LINE__);}
static void set(u32 a,u32 v){*(volatile u32*)a=v;}
static u32 get(u32 a){return *(volatile u32*)a;}
void _start(void){u32 map[6]={0x10000,0x910000,7,0x32,(u32)-1,0};if((u32)sys(90,(u32)map,0,0)!=map[0])finish(__LINE__);
 /* INSTALL */
 copy(0x6b400,(const unsigned char*)stub_curve,(u32)stub_curve_end-(u32)stub_curve);
 copy(0x675e0,(const unsigned char*)stub_zoom,(u32)stub_zoom_end-(u32)stub_zoom);
 copy(0x67c10,(const unsigned char*)stub_composite,(u32)stub_composite_end-(u32)stub_composite);
 /* PROTECT */
 set(0x480b70,1);set(0x4a0474,2);*(volatile unsigned char*)0x484d74=0x49;
 set(0x492328,0);set(0x492334,0);set(0x49233c,3);set(0x492340,0);set(0x492344,0x3f800000);
 set(0x49235c,0x3f828f5c);set(0x492360,0x3f828f5c);set(0x492364,0x3f828f5c);set(0x492368,0x3f828f5c);
 *(volatile unsigned char*)0x49238c=216;*(volatile unsigned char*)0x49238d=220;
 initial_flags=0x247;
 for(u32 rate=60;rate<=120;rate+=30){*(volatile unsigned char*)0x2fd55c=rate;u32 step=rate==90?4:rate==120?3:6;
  for(u32 old=0;old<=4;old++)for(u32 pause=0;pause<2;pause++){
   set(0x492338,old);*(volatile unsigned char*)0x47e795=pause;argc=2;args[0]=0x67400;args[1]=7;entry_address=CURVE;invoke();basics();
   if(get(0x49233c)!=3||snapshot[7]!=0x3f828f5c||snapshot[6]!=0x3f800000||snapshot[5]!=4)finish(__LINE__);
   u32 v=get(0x492338);if(rate==60){u32 e=old>3?3:old;if(v!=e+!pause||observed_elapsed!=old||observed_end!=3)finish(__LINE__);}
   else {u32 e=old>3?18:old*6, p=old>3?0x100:0;if(!pause){e+=step;if(e>18){e=18;p=0x100;}}
    if(v!=(0x80000000u|e|p|((step%6)<<5))||observed_elapsed!=(old>3?19:old*6)||observed_end!=18)finish(__LINE__);}
  }
  *(volatile unsigned char*)0x47e795=0;
  for(u32 phase=0;phase<6;phase++)for(u32 a=0;a<=220;a++){
   set(0x492338,0x80000112u|(phase<<5));*(volatile unsigned char*)0x49238c=a;
   argc=0;entry_address=FADE;invoke();basics();u32 oldphase=(phase+6-step)%6;
   u32 delta=(4*(oldphase+step))/6-(4*oldphase)/6,want=a<delta?0:a-delta;
      if((snapshot[7]&255)!=want||*(volatile unsigned char*)0x49238c!=want)finish(__LINE__);
   u32 parity=0;for(u32 bit=0;bit<8;bit++)parity^=(want>>bit)&1;
   u32 flags=(want?0:0x40)|(want&0x80)|(parity?0:4);
   if((snapshot[8]&0x8c5)!=flags)finish(__LINE__);
  }
  for(u32 a=0;a<=220;a++){
   set(0x492338,0x80000112);argc=1;args[0]=(a<<24)|0xffffff;entry_address=COMPOSITE;invoke();basics();
   if(observed_color!=((u32)expected_alpha[(rate-60)/30][a]<<24|0xffffff))finish(__LINE__);
  }
  argc=4;args[0]=0x492350;args[1]=0x492364;args[2]=0x44340000;args[3]=0x43f00000;entry_address=ZOOM;invoke();basics();
  u32 got=observed_zoom[0],want=expected_zoom[(rate-60)/30];if(got>want+1||got+1<want||observed_zoom[1]!=got||observed_zoom[2]!=args[2]||observed_zoom[3]!=args[3])finish(__LINE__);
  const u32 unsupported[]={0,0xbf800000,0x7f800000,0x7fc00000};
  for(u32 axis=0;axis<2;axis++)for(u32 k=0;k<4;k++){
   set(0x492364,axis?0x3f828f5c:unsupported[k]);set(0x492368,axis?unsupported[k]:0x3f828f5c);
   invoke();basics();if(observed_zoom[0]!=get(0x492364)||observed_zoom[1]!=get(0x492368))finish(__LINE__);
  }
  set(0x492364,0x3f828f5c);set(0x492368,0x3f828f5c);
 }
 /* Retained fractional units survive OFF, pause and scene/stage transitions. */
 set(0x492338,0x80000000u);u32 elapsed=0,phase=0,past=0;
 const u32 changes[]={90,120,60,90,120,60,120,90};
 for(u32 i=0;i<8;i++){
  u32 rate=changes[i],step=rate==90?4:rate==120?3:6,pause=i%3==1;
  *(volatile unsigned char*)0x2fd55c=rate;*(volatile unsigned char*)0x47e795=pause;
  set(0x480b70,2);set(0x4a0474,5);*(volatile unsigned char*)0x484d74=1;
  u32 before=past?19:elapsed;argc=2;args[0]=0x67400;args[1]=7;entry_address=CURVE;invoke();basics();
  if(!pause){elapsed+=step;if(elapsed>18){elapsed=18;past=0x100;}}
  phase=(phase+step)%6;
  if(get(0x492338)!=(0x80000000u|elapsed|past|(phase<<5))||observed_elapsed!=before||observed_end!=18||get(0x49233c)!=3)finish(__LINE__);
 }
 /* Both source constructors use matched known zooms; mixed/nearby values
  * remain outside fresh admission rather than silently broadening scope. */
 const u32 starts[4][2]={{0x3f8147ae,0x3f8147ae},{0x3f828f5c,0x3f828f5c},{0x3f8147ae,0x3f828f5c},{0x3f81eb85,0x3f81eb85}};
 for(u32 i=0;i<4;i++){
  set(0x492338,0);set(0x480b70,1);set(0x4a0474,2);*(volatile unsigned char*)0x484d74=0x49;
  set(0x49235c,starts[i][0]);set(0x492360,starts[i][1]);*(volatile unsigned char*)0x49238c=200;*(volatile unsigned char*)0x49238d=0;
  *(volatile unsigned char*)0x2fd55c=120;*(volatile unsigned char*)0x47e795=0;entry_address=CURVE;invoke();basics();
  if(!!(get(0x492338)&0x80000000u)!=(i<2))finish(__LINE__);
 }
 /* A new unsupported alpha254 descriptor remains native and unowned. */
 set(0x492338,4);set(0x480b70,1);set(0x4a0474,2);*(volatile unsigned char*)0x484d74=0x49;
 *(volatile unsigned char*)0x49238c=254;*(volatile unsigned char*)0x49238d=254;
 *(volatile unsigned char*)0x47e795=0;entry_address=CURVE;invoke();basics();
 if(get(0x492338)!=4||observed_end!=3)finish(__LINE__);
 finish(0);
}
