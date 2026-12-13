/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Original movie/input/teardown code; decoder and OS APIs are explicit stubs. */
typedef unsigned u32;typedef unsigned char u8;
#include NGB_MOVIE_FIXTURE
static void copy(u32 a,const u8*b,u32 n){for(u32 i=0;i<n;i++)((volatile u8*)a)[i]=b[i];}
static void zero(u32 a,u32 n){for(u32 i=0;i<n;i++)((volatile u8*)a)[i]=0;}
static void fail(u32 line){__asm__ volatile("int $0x80"::"a"(1),"b"(line%250+1));__builtin_unreachable();}
#define CHECK(x) do{if(!(x))fail(__LINE__);}while(0)
static u32 frame,press_frame,end_frame,error_mode,held_launch,active_port,input_port,previous,button;
static u32 initially_watched;
static u32 decoder_handle,source_handle,pending,stopped,destroyed,released,finished,restored,reported,updates,active_case;
static char order[16];static u32 order_n;
static void record(char c){CHECK(order_n<15);order[order_n++]=c;order[order_n]=0;}
static int equal(const char*a,const char*b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static void jump(u32 a,void*p){*(u8*)a=0xe9;*(u32*)(a+1)=(u32)p-a-5;}
static u32 noop(void){return 0;}
static u32 __attribute__((stdcall)) event_signal(u32 event){(void)event;return 0;}
static void pump(void){CHECK(!destroyed);}
static u32 decoder_status(u32 h){CHECK(h==decoder_handle&&!destroyed);updates++;if(frame>=end_frame){if(!error_mode)pending=0;return error_mode?4:3;}return 1;}
static u32 decoder_stop(u32 h){CHECK(h==decoder_handle&&!stopped&&!destroyed&&*(u32*)0x9c2588==h);stopped=1;pending=0;record('S');return 0;}
static void decoder_destroy(u32 h){CHECK(h==decoder_handle&&!destroyed&&!pending);CHECK(stopped||*(u32*)0x9c25f8==3);destroyed=1;record('D');}
static void source_release(u32 h){CHECK(h==source_handle&&destroyed&&!released&&!*(u32*)0x9c2588);released=1;record('A');}
static void source_finish(void){CHECK(released&&!*(u32*)0x9c2718&&!finished);finished=1;record('F');}
static void graphics_restore(void){CHECK(finished&&!restored);restored=1;record('R');}
static u32 error_report(void){CHECK(restored&&destroyed&&released);reported++;record('E');return 0;}
static u32 error_display(u32 arg){CHECK(arg==1&&reported);return 0;}
/* The original edge calculation is reproduced by executing 30DD80..30DD97. */
static void edges(u32 current,u32 prior,u32 port){u32 address=0xd219a0+port*0x78;__asm__ volatile("call *%3":"+b"(current),"+d"(prior),"+S"(address):"r"(0x30dd80):"eax","ecx","memory","cc");}
static u32 __attribute__((stdcall)) scheduler(u32 fiber){
 CHECK(fiber==0x123456&&!destroyed);if(!initially_watched)CHECK(!*(u8*)0xd52b37);frame++;
 if(press_frame) {u32 current=(held_launch&&frame==1)||frame>=press_frame?button:0;edges(current,previous,input_port);previous=current;}
 else {u32 current=held_launch?button:0;edges(current,previous,input_port);previous=current;}
 CHECK(frame<=end_frame+1);return 0;
}
extern void movie_run(u32 minimum);
/* Native loop locals and nonvolatile registers belong to this caller frame. */
__asm__(".global movie_run\nmovie_run:\npush %ebp\npush %ebx\npush %esi\npush %edi\nmov 20(%esp),%eax\nsub $32,%esp\nmov %eax,24(%esp)\nmov $0x16afbe,%eax\ncall *%eax\nadd $32,%esp\npop %edi\npop %esi\npop %ebx\npop %ebp\nret\n");
static void install(void){
 copy(0x16afbe,main_loop,sizeof main_loop);*(u8*)0x16b164=0xc3;
 copy(0x16ad40,context_gate,sizeof context_gate);copy(0x16b204,context_return,sizeof context_return);
 const u8 minimum_return[]={0x8b,0x44,0x24,0x1c,0x5f,0x5e,0x5d,0x5b,0x83,0xc4,0x14,0xc3};copy(0x16ad72,minimum_return,sizeof minimum_return);
 copy(0x19a7d0,frame_wrapper,sizeof frame_wrapper);copy(0x19a8b0,finish_wrapper,sizeof finish_wrapper);
 copy(0x31da50,frame_status,sizeof frame_status);copy(0x31dc50,teardown,sizeof teardown);
 copy(0x30dd80,edge_code,sizeof edge_code);*(u8*)0x30dd97=0xc3;
 copy(0x188370,script_loop,sizeof script_loop);*(u8*)0x1883af=0xc3;
 copy(0x17cde0,event_parser,sizeof event_parser);copy(0x42a354,event_table,sizeof event_table);copy(0x42a5a4,event_pointer,sizeof event_pointer);
 copy(0x334772,helper_a,sizeof helper_a);copy(0x334792,helper_b,sizeof helper_b);copy(0x3347b5,helper_c,sizeof helper_c);
 copy(0x17b3e0,gallery,sizeof gallery);copy(0x17b506,gallery_return,sizeof gallery_return);
 const u8 stop_gallery[]={0x5f,0x5e,0xc2,4,0};copy(0x17b417,stop_gallery,sizeof stop_gallery);
 jump(0x32a293,scheduler);jump(0x31dde0,pump);jump(0x344be0,decoder_status);jump(0x344300,decoder_stop);jump(0x345d30,decoder_destroy);
 jump(0x3329c0,source_release);jump(0x3326f0,source_finish);jump(0x31de60,graphics_restore);
 jump(0x32a04a,noop);jump(0x2ff180,noop);jump(0x232030,noop);jump(0x321470,noop);jump(0x16cad0,noop);
 jump(0x3273d0,error_report);jump(0x30e380,error_display);jump(0x32a1a3,event_signal);
}
static void reset(u32 watched,u32 port){
 frame=press_frame=error_mode=held_launch=previous=stopped=destroyed=released=finished=restored=reported=updates=order_n=0;
 end_frame=210;button=0x10;initially_watched=watched;active_port=input_port=port;pending=1;order[0]=0;active_case++;
 decoder_handle=0x100000+active_case*16;source_handle=0x200000+active_case*16;
 zero(0xd219a0,5*0x78);*(u8*)0xdb932e=(u8)port;*(u8*)0xdb9888=7;*(u8*)0xdb5a60=5;
 *(u8*)0x9c270c=0;*(u8*)0xd52b37=0;*(u32*)0x9776a8=0;*(u32*)0xc060c4=0;
 *(u32*)0x44d440=0;*(u8*)0xdb9515=(u8)watched;*(u32*)0x9c2738=1;*(u32*)0x9c2588=decoder_handle;*(u32*)0x9c2718=source_handle;
 *(u32*)0xc060bc=0x400000;*(u32*)0xc060b8=0x500000;*(u32*)0x9c2590=0x600000;
 *(u32*)0x9c2708=1;*(u32*)0x9c25f8=1;*(u32*)0x44d44c=2;*(u32*)0xd21e70=1;
 *(u32*)0x44d448=7;*(u32*)0x977104=7;*(u32*)0xc06098=0;*(u32*)0xc0608c=0;
 *(u32*)0x9570f0=0x123456;*(u32*)0xd21e4c=0;*(u32*)0xd21de0=0x21;*(u32*)0xd21e00=0x21;
 *(u32*)0xc060cc=0;*(u32*)0x9c25fc=0;*(u32*)0xbb5950=0x1234;
}
static void completed(u32 was_skip){
 CHECK(destroyed&&released&&finished&&restored&&!pending);CHECK(stopped==(was_skip||error_mode));
 CHECK(equal(order,error_mode?"SDAFRE":was_skip?"SDAFR":"DAFR"));
 CHECK(!*(u32*)0x9c2588&&!*(u32*)0x9c2718&&!*(u32*)0x9c2738&&!*(u32*)0xc060bc&&!*(u32*)0xc060b8&&!*(u32*)0x9c2590);
 CHECK(*(u32*)0x44d440==0xffffffff&&*(u32*)0xd21e70==2&&*(u32*)0xc060cc==1);
 CHECK(!*(u8*)0xd52b37);CHECK(*(u32*)0xd21de0==1&&*(u32*)0xd21e00==1);
}
static void common_tests(void){
 reset(0,0);*(u8*)0xdb5a63=0;CHECK(((u32(*)(void))0x16ad40)()==90);
 *(u32*)0x9776a8=0x40;CHECK(((u32(*)(void))0x16ad40)()==180);
 for(u32 limit=90;limit<=180;limit+=90)for(u32 enabled=0;enabled<2;enabled++)for(u32 watched=0;watched<2;watched++)for(u32 port=0;port<4;port++)for(u32 delta=1;delta<=3;delta++){
  reset(watched,port);*(u8*)0x16b013=enabled?0x0f:0x25;press_frame=limit+delta;end_frame=limit+8;
  if(limit==180)*(u32*)0x9776a8=0x40;
  movie_run(limit);u32 skipped=(enabled||watched)&&delta>=2;CHECK(frame==(skipped?press_frame:end_frame));completed(skipped);CHECK(*(u8*)0xdb9515==(skipped?watched:1));
 }
 for(u32 enabled=0;enabled<2;enabled++){
  reset(0,0);*(u8*)0x16b013=enabled?0x0f:0x25;end_frame=100;movie_run(90);CHECK(frame==100);completed(0);
  reset(0,0);held_launch=1;previous=0x10;movie_run(90);CHECK(frame==end_frame);completed(0);
  reset(0,0);held_launch=1;previous=0x10;press_frame=92;movie_run(90);CHECK(frame==(enabled?92:end_frame));completed(enabled);
  reset(0,0);input_port=1;press_frame=92;movie_run(90);CHECK(frame==end_frame);completed(0);
  reset(0,0);press_frame=1;movie_run(90);CHECK(frame==end_frame);completed(0);
  for(u32 first=0;first<2;first++)for(u32 error=0;error<2;error++){
   reset(0,0);error_mode=error;end_frame=first?1:0;movie_run(90);CHECK(frame==end_frame);completed(0);CHECK(*(u8*)0xdb9515==1);
  }
 }
 /* Unsupported main-loop contexts exit natively before movie ownership changes. */
 for(u32 enabled=0;enabled<2;enabled++){reset(0,0);*(u8*)0x16b013=enabled?0x0f:0x25;*(u8*)0xdb5a63=0x28;((void(*)(void))0x16ad40)();CHECK(!frame&&!updates&&!stopped&&!destroyed&&pending);}
}
static void gallery_once(void){u32 object=0x600000;__asm__ volatile("push $0\ncall *%1":"+b"(object):"r"(0x17b3e0):"eax","ecx","edx","memory","cc");}
static void gallery_tests(void){
 for(u32 enabled=0;enabled<2;enabled++)for(u32 port=0;port<4;port++){
  *(u8*)0x17b3ff=enabled?0x30:0x20; /* little-endian 0x220 -> 0x230 */
  reset(0,port);*(u32*)0x6000b4=2;edges(0x10,0,input_port);gallery_once();
  if(enabled){CHECK(stopped&&destroyed&&released&&equal(order,"SDAFR"));}
  else{CHECK(!stopped&&!destroyed&&pending);}
  reset(0,port);*(u32*)0x6000b4=2;edges(0x10,0x10,input_port);gallery_once();CHECK(!stopped&&!destroyed&&pending);
  reset(0,port);*(u32*)0x6000b4=2;edges(0x200,0,input_port);gallery_once();CHECK(stopped&&destroyed&&released&&equal(order,"SDAFR"));
  reset(0,port);*(u32*)0x6000b4=2;edges(0x20,0,input_port);gallery_once();CHECK(stopped&&destroyed&&released&&equal(order,"SDAFR"));
 }
}
static void script_patch(u32 enabled){if(enabled)copy(0x188397,script_call,sizeof script_call);else copy(0x188397,script_loop+(0x188397-0x188370),5);}
static void scripted_tests(void){
 for(u32 enabled=0;enabled<2;enabled++)for(u32 port=0;port<4;port++){
  script_patch(enabled);reset(0,port);press_frame=1;end_frame=8;((void(*)(void))0x188370)();CHECK(frame==(enabled?1:8));CHECK(equal(order,enabled?"SDAFR":"DAFR"));CHECK(destroyed&&released&&finished&&restored&&!pending);CHECK(*(u8*)0xdb9515==(enabled?0:1));
  reset(0,port);held_launch=1;previous=0x10;end_frame=8;((void(*)(void))0x188370)();CHECK(frame==8&&equal(order,"DAFR"));
  reset(0,port);held_launch=1;previous=0x10;press_frame=3;end_frame=8;((void(*)(void))0x188370)();CHECK(frame==(enabled?3:8));CHECK(equal(order,enabled?"SDAFR":"DAFR"));
  for(u32 original=0;original<2;original++){reset(0,port);button=original?0x200:0x20;press_frame=1;end_frame=8;((void(*)(void))0x188370)();CHECK(frame==1&&equal(order,"SDAFR"));}
  reset(0,port);input_port=(port+1)%4;press_frame=1;end_frame=8;((void(*)(void))0x188370)();CHECK(frame==8&&equal(order,"DAFR"));
  reset(0,port);end_frame=1;error_mode=1;((void(*)(void))0x188370)();CHECK(frame==1&&equal(order,"SDAFRE"));
 }
 /* The new wrapper refuses Start eligibility for an invalid active port. */
 script_patch(1);reset(0,4);press_frame=1;end_frame=8;((void(*)(void))0x188370)();CHECK(frame==8&&equal(order,"DAFR"));
}
void run(void){install();common_tests();gallery_tests();scripted_tests();__asm__ volatile("int $0x80"::"a"(1),"b"(0));__builtin_unreachable();}
__asm__(".global _start\n_start:\nmov $192,%eax\nmov $65536,%ebx\nmov $16711680,%ecx\nmov $7,%edx\nmov $50,%esi\nmov $-1,%edi\nxor %ebp,%ebp\nint $0x80\ncmp $65536,%eax\njne 1f\ncall run\n1:mov $1,%eax\nmov $2,%ebx\nint $0x80\n");
