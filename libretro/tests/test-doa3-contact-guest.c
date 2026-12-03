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
static void zero(B *d, U n) {
    while (n--)
        *d++ = 0;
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

#include "../../patches/doa3/xemu-doa3-contact-code.h"
static void put32(U a,U v){*(U*)a=v;}
static void stub(U a,U tag){*(B*)a=0xc7;*(B*)(a+1)=5;put32(a+2,0x910000);put32(a+6,tag);*(B*)(a+10)=0xc3;}
static void __attribute__((naked,noinline)) abi_call(void){
 __asm__ volatile("pushfl;pushal;mov $0x11223344,%eax;mov $0x22334455,%ecx;mov $0x33445566,%edx;mov $0x44556677,%ebx;mov $0x55667788,%ebp;mov $0x66778899,%esi;mov $0x778899aa,%edi;push $0x647;popfl;call 0x93302;popal;popfl;ret");
}
static void capture_stub(U a,U tag){
 B code[]={0x9c,0x8f,5,0,0x10,0x91,0,0xa3,4,0x10,0x91,0,0x89,0x0d,8,0x10,0x91,0,0x89,0x15,12,0x10,0x91,0,0x89,0x1d,16,0x10,0x91,0,0x89,0x2d,20,0x10,0x91,0,0x89,0x35,24,0x10,0x91,0,0x89,0x3d,28,0x10,0x91,0};
 copy((B*)a,code,sizeof(code));stub(a+sizeof(code),tag);
}
static void scope(U rate,float clock){
 zero((B*)0x470000,0x50000);
 *(B*)0x48e613=1;*(B*)0x480b70=1;put32(0x4a0474,1);*(B*)0x2fd55c=rate;
 put32(0x2fd558,rate==120?0x3f000000:rate==90?0x3f2aaaab:0x3f800000);
 *(B*)0x484c7b=6;*(B*)0x484ce3=11;
 for(U i=0;i<2;i++){put32(0x484c58+i*0x68,0x3f800000);put32(0x4badf8+i*4,0x3f800000);put32(0x4bb8d0+i*0x34,0x3f800000);put32(0x4bb8cc+i*0x34,bits(clock));}
}
static U run(void){put32(0x910000,0);((void(*)(void))0x93302)();return *(U*)0x910000;}
static int probe(void){
 U map[6]={0x10000,0x9f0000,7,0x32,(U)-1,0};CHECK(syscall3(90,(int)map,0,0)==0x10000);
 for(U i=0;i<sizeof(doa3_contact_helpers)/sizeof(doa3_contact_helpers[0]);i++)copy((B*)doa3_contact_helpers[i].address,doa3_contact_helpers[i].bytes,doa3_contact_helpers[i].size);
 *(B*)0x93302=0xe8;put32(0x93303,DOA3_CONTACT_ENTRY-0x93307);*(B*)0x93307=0xc3;
 stub(0x8d180,1);stub(0xa40e0,2);
 for(U rate=60;rate<=120;rate+=30){for(U n=0;n<6000;n++){
 float dt=rate==120?0.5f:rate==90?0.6666666865348816f:1.0f;
 float clock=1.0f+n/100.0f;scope(rate,clock);
 U whole=(U)clock;float frac=clock-whole;U want=rate==60||frac<dt?1:2;
 CHECK(run()==want);
 }}
 scope(120,54.5f);CHECK(run()==2);scope(120,55.0f);CHECK(run()==1);scope(120,.5f);CHECK(run()==2);scope(90,.6666666865348816f);CHECK(run()==2);scope(120,54.5f);*(B*)0x4b838a=1;CHECK(run()==1);scope(120,54.5f);*(B*)0x48e613=0;CHECK(run()==1);
 for(U k=0;k<12;k++){
 scope(120,54.5f);
 switch(k){case 0:*(B*)0x47e795=1;break;case 1:*(B*)0x480b70=2;break;case 2:put32(0x4a0474,2);break;case 3:put32(0x4bcf80,1);break;case 4:*(B*)0x484ce3=3;break;case 5:*(unsigned short*)0x4bb820=1;break;case 6:*(unsigned short*)0x4bc2f2=1;break;case 7:put32(0x4bb8d8,1);break;case 8:put32(0x484cc0,0x3f000000);break;case 9:put32(0x4badfc,0);break;case 10:put32(0x4bb904,0);break;case 11:put32(0x4bb900,bits(55.0f));break;}
 CHECK(run()==1);
 }
 capture_stub(0x8d180,1);capture_stub(0xa40e0,2);
 for(U mode=0;mode<3;mode++){
 scope(mode?120:60,mode==1?54.5f:55.0f);abi_call();
 CHECK((*(U*)0x911000&0xcd5)==0x445);
 const U registers[]={0x11223344,0x22334455,0x33445566,0x44556677,0x55667788,0x66778899,0x778899aa};
 for(U i=0;i<7;i++)CHECK(*(U*)(0x911004+i*4)==registers[i]);
 }
 output("PASS contact actual scattered i386: 18021 cases\n");return 0;
}
void _start(void){syscall3(1,probe(),0,0);}
