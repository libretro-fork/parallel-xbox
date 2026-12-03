/* Exercise the actual generated i386 code; no game executable is needed. */
typedef unsigned U;
typedef unsigned char B;
static int syscall3(int call, int a, int b, int c) {
    int r;
    __asm__ volatile("int $0x80"
                     : "=a"(r)
                     : "a"(call), "b"(a), "c"(b), "d"(c)
                     : "memory");
    return r;
}
static void output(const char *s) {
    int n = 0;
    while (s[n])
        n++;
    syscall3(4, 1, (int)s, n);
}
static void fail(int line) {
    char s[12];
    int n = 11;
    s[n--] = '\n';
    do {
        s[n--] = '0' + line % 10;
        line /= 10;
    } while (line);
    output("FAIL ");
    syscall3(4, 1, (int)(s + n + 1), 11 - n);
    syscall3(1, 1, 0, 0);
}
#define CHECK(x)                                                                       \
    do {                                                                               \
        if (!(x))                                                                      \
            fail(__LINE__);                                                            \
    } while (0)
static void copy(B *d, const B *s, U n) {
    while (n--)
        *d++ = *s++;
}
static U bits(float f) {
    union {
        float f;
        U u;
    } v;
    v.f = f;
    return v.u;
}
static float absolute(float f) { return f < 0 ? -f : f; }


#include "../../patches/doa3/xemu-doa3-iron-code.h"
static void put32(U a,U v){*(U*)a=v;}
static void install(U enabled){
 for(U i=0;i<sizeof(doa3_iron_helpers)/sizeof(doa3_iron_helpers[0]);i++)copy((B*)doa3_iron_helpers[i].address,doa3_iron_helpers[i].bytes,doa3_iron_helpers[i].size);
 for(U i=0;i<sizeof(doa3_iron_sites)/sizeof(doa3_iron_sites[0]);i++)copy((B*)doa3_iron_sites[i].address,enabled?doa3_iron_sites[i].owned:doa3_iron_sites[i].original,doa3_iron_sites[i].size);
}
static void scope(U rate,U present){
 *(B*)0x480b70=1;put32(0x4a0474,1);*(B*)0x47e727=1;put32(0x8688f8,0);*(B*)0x48e613=1;*(B*)0x48e611=0;*(B*)0x484d74=0x3b;put32(0x8ec220,0x868860);*(B*)0x8688f4=0;*(unsigned short*)0x36aff8=0x3b;put32(0x1c3390,0x1c0800);put32(0x2fd55c,rate);put32(0x2fd558,rate==120?0x3f000000:rate==90?0x3f2aaaab:0x3f800000);put32(0x1c3360,present);*(B*)0x47e795=0;
}
static void return_stub(U a){*(B*)a=0xc3;}
static void count_stub(U a,U counter){B b[]={0xff,5,0,0,0,0,0xc3};put32((U)b+2,counter);copy((B*)a,b,sizeof(b));}
static void call_piston(void){__asm__ volatile("call 0x12a2a0":::"eax","ecx","edx","memory");}
static void call_flicker(void){((void(*)(void))0x12cbf7)();}
static void call_draw(void){__asm__ volatile("mov $0x970000,%%eax;call 0x12c060":::"eax","ecx","edx","memory");}
static U direct_clock(void){U result;__asm__ volatile("xorl %%esi,%%esi;call *%1":"=a"(result):"r"(DOA3_IRON_CLOCK):"ecx","edx","esi","memory");return result;}
static float ref_height(U clock,float fraction){float a=*(float*)(0x39c8c0+clock*4),b=*(float*)(0x39c8c0+((clock+1)%230)*4);return a+(b-a)*fraction;}
static void brightness_stub(void){B b[]={0x50,0x51,0x8b,0x0d,0,0,0x98,0,0x8b,0x44,0x24,12,0x89,4,0x8d,0,1,0x98,0,0xff,5,0,0,0x98,0,0x59,0x58,0xc2,4,0};copy((B*)0x1579e0,b,sizeof(b));}
static int probe(void){
 U map[6]={0x10000,0x9f0000,7,0x32,(U)-1,0};CHECK(syscall3(90,(int)map,0,0)==0x10000);
 install(1);
 for(U rate=60;rate<=120;rate+=30)for(U p=0;p<6000;p++){
 scope(rate,p);put32(0x8eafac,100);
 U want=(rate==60||((rate==120)?!(p%2):(p%3)!=0))?100:99;
 CHECK(direct_clock()==want);
 }
 scope(120,1);put32(0x8eafac,100);*(B*)0x48e611=1;*(B*)0x484d75=0x3e;CHECK(direct_clock()==99);
 put32(0x8ec220,0);CHECK(direct_clock()==100);
 output("PASS Iron Hell scattered i386 phase controls:18000 cases\n");
#ifdef IRON_PRIVATE_FIXTURE
 int fd=syscall3(5,(int)IRON_PRIVATE_FIXTURE,0,0);CHECK(fd>=0);U done=0;while(done<0x9f0000){int z=syscall3(3,fd,0x10000+done,0x9f0000-done);CHECK(z>0);done+=z;}syscall3(6,fd,0,0);
#else
 output("SKIP original-callee execution: provide own private fixture\n");return 0;
#endif
#ifdef IRON_REAL_RAM
 /* Preserve every actual frozen guard byte; vary only verified Present phase. */
 {U rate=*(U*)0x2fd55c,index=*(B*)0x48e611;
 if(index<2&&*(B*)(0x484d74+index)==0x3b&&(rate==90||rate==120)){
 install(1);U p=*(U*)0x1c3360,value=*(U*)0x8eafac;put32(0x1c3360,rate==120?p|1:p-p%3);CHECK(direct_clock()==value-1);put32(0x1c3360,p);
 output("PASS Iron exact frozen guard tuple admission (no scope normalization)\n");
 }}
#endif
 const U stubs[]={0x154690,0x154680,0x154420,0x1557a0,0x1544d0,0x1543d0,0x155e10};for(U i=0;i<sizeof(stubs)/sizeof(stubs[0]);i++)return_stub(stubs[i]);
 count_stub(0xde3d0,0x980800);count_stub(0x25860,0x980804);brightness_stub();
 put32(0x970088,0x971000);put32(0x8eb214,0x972000);
 /* The original update-call return is kept intact for source-loop testing. */
 *(B*)0x12cbfc=0xc3;
 U initial[51],durations[51];for(U i=0;i<51;i++){U a=0x39ced8+i*44;initial[i]=*(U*)a;durations[i]=*(U*)(a+4)+*(U*)(a+8)+*(U*)(a+12)+*(U*)(a+16);CHECK(durations[i]>0);}
 float native_height[2];U native_phase[2],native_clocks[51];
 /* Native original versus retained OFF is exactly identical for real RAM. */
 for(U owned=0;owned<2;owned++){
 install(owned);scope(60,0);put32(0x8eafac,113);put32(0x8eafb0,228);for(U i=0;i<51;i++)put32(0x39ced8+i*44,initial[i]);
 for(U n=0;n<1000;n++){put32(0x1c3360,n);call_piston();call_flicker();}
 for(U i=0;i<2;i++){if(!owned){native_phase[i]=*(U*)(0x8eafac+4*i);native_height[i]=*(float*)(0x8eb1c4+4*i);}else{CHECK(native_phase[i]==*(U*)(0x8eafac+4*i));CHECK(bits(native_height[i])==*(U*)(0x8eb1c4+4*i));}}
 for(U i=0;i<51;i++){if(!owned)native_clocks[i]=*(U*)(0x39ced8+i*44);else CHECK(native_clocks[i]==*(U*)(0x39ced8+i*44));}
 }
 /* Repeated source execution across native periods, phase15 and wrap. */
 for(U rate=60;rate<=120;rate+=30){for(U first=0;first<6;first++){
 install(1);scope(rate,first);put32(0x8eafac,113);put32(0x8eafb0,228);put32(0x980800,0);put32(0x980804,0);for(U i=0;i<51;i++)put32(0x39ced8+i*44,initial[i]);U steps=0,sounds=0,shakes=0;
 for(U n=0;n<rate*20;n++){
 U p=first+n;put32(0x1c3360,p);U opportunity=rate==60?1:rate==120?!(p%2):(p%3)!=0;steps+=opportunity;
 float frac=rate==60?0:rate==120?(p%2)*.5f:p%3==0?.6666666865348816f:p%3==1?.3333333432674408f:0;
 call_piston();call_flicker();
 for(U i=0;i<2;i++){U expected=((i?228:113)+steps)%230;CHECK(*(U*)(0x8eafac+4*i)==expected);CHECK(absolute(*(float*)(0x8eb1c4+4*i)-ref_height(expected,frac))<.00002f);if(opportunity&&expected==15)sounds++;if(opportunity&&(expected==91||expected==100))shakes++;}
 CHECK(*(U*)0x980800==sounds);CHECK(*(U*)0x980804==shakes);
 for(U i=0;i<51;i++)CHECK(*(U*)(0x39ced8+i*44)==(initial[i]+steps)%durations[i]);
 }
 }}
 /* Invalid/non-battle/paused tuples take the unchanged native instruction. */
 for(U test=0;test<13;test++){
 scope(120,1);put32(0x8eafac,100);
 switch(test){case 0:scope(0,1);break;case 1:scope(50,1);break;case 2:scope(60,1);break;case 3:*(B*)0x47e795=1;break;case 4:*(B*)0x480b70=2;break;case 5:put32(0x4a0474,0);break;case 6:*(B*)0x47e727=3;break;case 7:put32(0x8688f8,1);break;case 8:*(B*)0x48e613=0;break;case 9:*(B*)0x8688f4=2;break;case 10:*(unsigned short*)0x36aff8=0x44;break;case 11:put32(0x1c3390,0);break;case 12:put32(0x2fd558,0x3f800000);break;}
 CHECK(direct_clock()==100);
 }
 scope(120,1);put32(0x8eafac,0);CHECK(direct_clock()==(U)-1);
 scope(120,2);CHECK(direct_clock()==0);
 /* Restoring native callers retains every helper for an in-flight return. */
 install(0);scope(120,1);put32(0x8eafac,7);CHECK(direct_clock()==6);install(1);
 /* A suspended retained height helper must skip its consumed original FADD
  * even if OFF has restored the source instruction while it was suspended. */
 {B saved[8];copy(saved,(B*)0x12a309,8);B store[]={0xd9,0x1d,0,9,0x98,0,0xc3};copy((B*)0x12a309,store,sizeof(store));
 for(U rate=60;rate<=120;rate+=30){install(0);scope(rate,1);U n=10;float next=*(float*)(0x39c8c0+4*(n+1));U helper=DOA3_IRON_HEIGHT;
 __asm__ volatile("mov $0,%%esi;mov $10,%%edi;flds %0;push $1f;push $0x12a302;jmp *%1;1:"::"m"(next),"r"(helper):"eax","ecx","edx","esi","edi","memory");
 float fraction=rate==60?0:rate==90?.3333333432674408f:.5f;CHECK(absolute(*(float*)0x980900-ref_height(n,fraction))<.00002f);
 }
 copy((B*)0x12a309,saved,8);install(1);}
 /* Actual original full renderer: float-clock source control supplies the
  * same fractional native time independently of the retained dispatch hooks. */
 for(U rate=60;rate<=120;rate+=30)for(U p=0;p<6;p++)for(U n=0;n<550;n++){
 float reference[51];float frac=rate==60?0:rate==120?(p%2)*.5f:p%3==0?.6666666865348816f:p%3==1?.3333333432674408f:0;
 install(0);scope(rate,p);*(B*)0x12c0a2=0xd9;
 for(U i=0;i<51;i++)put32(0x39ced8+i*44,bits((n%durations[i])+frac));
 put32(0x980000,0);call_draw();CHECK(*(U*)0x980000==51);
 for(U i=0;i<51;i++)reference[i]=*(float*)(0x980100+4*i);
 *(B*)0x12c0a2=0xdb;install(1);
 for(U i=0;i<51;i++)put32(0x39ced8+i*44,n%durations[i]);
 put32(0x980000,0);call_draw();CHECK(*(U*)0x980000==51);
 for(U i=0;i<51;i++)CHECK(absolute(reference[i]-*(float*)(0x980100+4*i))<.00002f);
 }
 output("PASS Iron Hell original full-callee repeated native/high clocks and event wraps\n");return 0;
}
void _start(void){syscall3(1,probe(),0,0);}
