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



#include "../../patches/doa3/xemu-doa3-glass-code.h"
static void put32(U a,U v){*(U*)a=v;}
static void install(U enabled){
 for(U i=0;i<sizeof(doa3_glass_helpers)/sizeof(doa3_glass_helpers[0]);i++)copy((B*)doa3_glass_helpers[i].address,doa3_glass_helpers[i].bytes,doa3_glass_helpers[i].size);
 for(U i=0;i<sizeof(doa3_glass_sites)/sizeof(doa3_glass_sites[0]);i++)copy((B*)doa3_glass_sites[i].address,enabled?doa3_glass_sites[i].owned:doa3_glass_sites[i].original,doa3_glass_sites[i].size);
}
static void scope(U rate,U present){
 *(B*)0x480b70=1;put32(0x4a0474,1);*(B*)0x47e727=1;put32(0x8688f8,0);*(B*)0x48e613=1;*(B*)0x48e611=0;*(B*)0x484d74=0x35;put32(0x892c74,0x47eb90);*(unsigned short*)0x36aff8=0x35;put32(0x1c3390,0x1c0800);put32(0x2fd55c,rate);put32(0x2fd558,rate==120?0x3f000000:rate==90?0x3f2aaaab:0x3f800000);put32(0x1c3360,present);*(B*)0x47e795=0;
}
static void call_update(void){((void(*)(void))0x110a20)();}
static void return_stub(U a){*(B*)a=0xc3;}
static void count_stub(U a,U counter,U pop){B b[]={0xff,5,0,0,0,0,0xc2,0,0};put32((U)b+2,counter);b[7]=pop;copy((B*)a,b,sizeof(b));}
static B initial[56000],reference[56000],current[56000];
static U ref_rng,ref_once,ref_fade;
static void save_reference(void){copy(reference,(B*)0x897d88,56000);ref_rng=*(U*)0x980014;ref_once=*(U*)0x8c3ff0;ref_fade=*(U*)0x892c7c;}
static void load_reference(void){copy((B*)0x897d88,reference,56000);put32(0x980014,ref_rng);put32(0x8c3ff0,ref_once);put32(0x892c7c,ref_fade);}
static void equal(const B*a,const B*b,U n){for(U i=0;i<n;i++)CHECK(a[i]==b[i]);}
static int probe(void){
 U map[6]={0x10000,0x9f0000,7,0x32,(U)-1,0};CHECK(syscall3(90,(int)map,0,0)==0x10000);
 /* Public synthetic caller has the real three saved registers/FPU epilogue. */
 {B entry[]={0x53,0x56,0x57,0xe9,0,0,0,0};put32((U)entry+4,0x110a80-0x110a28);copy((B*)0x110a20,entry,sizeof(entry));
 B body[]={0xff,5,0,1,0x98,0,0xe9,0,0,0,0};put32((U)body+7,0x110bdb-0x110a91);copy((B*)0x110a86,body,sizeof(body));
 B epilogue[]={0x5f,0xdd,0xd8,0x31,0xc0,0x5e,0x40,0x5b,0xc3};copy((B*)0x110bdb,epilogue,sizeof(epilogue));}
 install(1);put32(0x207780,bits(-63.5f));
 for(U rate=60;rate<=120;rate+=30){put32(0x980100,0);U expected=0;
 for(U p=0;p<6000;p++){scope(rate,p);expected+=(rate==60||((rate==120)?!(p%2):(p%3)!=0));call_update();CHECK(*(U*)0x980100==expected);}}
 for(U test=0;test<13;test++){
 scope(120,1);put32(0x980100,0);
 switch(test){case 0:scope(0,1);break;case 1:scope(50,1);break;case 2:scope(60,1);break;case 3:*(B*)0x47e795=1;break;case 4:*(B*)0x480b70=2;break;case 5:put32(0x4a0474,0);break;case 6:*(B*)0x47e727=3;break;case 7:put32(0x8688f8,1);break;case 8:*(B*)0x48e613=0;break;case 9:put32(0x892c74,0x47eb91);break;case 10:*(unsigned short*)0x36aff8=0x44;break;case 11:put32(0x1c3390,0);break;case 12:put32(0x2fd558,0x3f800000);break;}
 call_update();CHECK(*(U*)0x980100==1);
 }
 scope(120,1);put32(0x980100,0);put32(0x892c74,0x47f590);*(unsigned short*)0x36affa=0x35;*(B*)0x48e611=0;*(B*)0x484d74=0x3c;call_update();CHECK(*(U*)0x980100==0);
 put32(0x892c74,0);call_update();CHECK(*(U*)0x980100==1);
 output("PASS glass actual scattered i386 opportunity/epilogue:18000 cases\n");
#ifdef GLASS_PRIVATE_FIXTURE
 int fd=syscall3(5,(int)GLASS_PRIVATE_FIXTURE,0,0);CHECK(fd>=0);U done=0;while(done<0x9f0000){int z=syscall3(3,fd,0x10000+done,0x9f0000-done);CHECK(z>0);done+=z;}syscall3(6,fd,0,0);
#else
 output("SKIP original-callee execution: provide own private fixture\n");return 0;
#endif
#ifdef GLASS_REAL_RAM
 {U rate=*(U*)0x2fd55c,index=*(B*)0x48e611;
 if(index<2&&*(B*)(0x484d74+index)==0x35&&(rate==90||rate==120)){
 B saved[11],probe[]={0xff,5,0,1,0x98,0,0xe9,0,0,0,0};copy(saved,(B*)0x110a86,11);put32((U)probe+7,0x110bdb-0x110a91);copy((B*)0x110a86,probe,11);
 U p=*(U*)0x1c3360,once=*(U*)0x8c3ff0,fade=*(U*)0x892c7c;copy(current,(B*)0x897d88,56000);install(1);put32(0x1c3360,rate==120?p|1:p-p%3);put32(0x980100,0);call_update();CHECK(*(U*)0x980100==0);put32(0x1c3360,p);put32(0x8c3ff0,once);put32(0x892c7c,fade);copy((B*)0x897d88,current,56000);copy((B*)0x110a86,saved,11);
 output("PASS glass exact frozen guard tuple admission (no scope normalization)\n");
 }}
#endif
 /* Released tail-JMP padding must never execute in original RNG paths. */
 for(U i=0;i<11;i++)*(B*)(0x159d15+i)=0xcc;
 /* Keep the original LCG and float conversion, replacing only TLS lookup. */
 {B tls[]={0xb8,0,0,0x98,0,0xc3};copy((B*)0x1924f0,tls,sizeof(tls));}
 copy(initial,(B*)0x897d88,56000);
 const U draws[]={0x154680,0x154420,0x1557a0,0x155740,0x1544d0,0x154690,0x155e10};for(U i=0;i<sizeof(draws)/sizeof(draws[0]);i++)return_stub(draws[i]);count_stub(0x156f10,0x980100,4);put32(0x892c74,0x970000);
 for(U birth=0;birth<2;birth++){
 if(birth){scope(60,0);put32(0x980014,12345);((void(*)(void))0x110cdd)();copy(initial,(B*)0x897d88,56000);}
 for(U rate=60;rate<=120;rate+=30)for(U first=0;first<6;first++){
 copy((B*)0x897d88,initial,56000);put32(0x980014,12345);put32(0x8c3ff0,0);*(B*)0x4b838a=0;save_reference();
 for(U n=0;n<rate*14;n++){
 U p=first+n,opportunity=(rate==60||((rate==120)?!(p%2):(p%3)!=0));
 copy(current,(B*)0x897d88,56000);U rng=*(U*)0x980014,once=*(U*)0x8c3ff0,fade=*(U*)0x892c7c;
 if(opportunity){load_reference();install(0);scope(60,p);call_update();save_reference();copy((B*)0x897d88,current,56000);put32(0x980014,rng);put32(0x8c3ff0,once);put32(0x892c7c,fade);}
 install(1);scope(rate,p);call_update();equal((B*)0x897d88,reference,56000);CHECK(*(U*)0x980014==ref_rng&&*(U*)0x8c3ff0==ref_once&&*(U*)0x892c7c==ref_fade);
 put32(0x980100,0);((void(*)(void))0x110be4)();CHECK(*(U*)0x980100==1);
 }
 }
 }
 /* The frame289 cinematic handler remains before the gate on held draws. */
 copy((B*)0x897d88,initial,56000);scope(120,1);*(B*)0x4b838a=1;put32(0x4a0d70,289);put32(0x8c3ff0,0);float vy=*(float*)0x897d9c;call_update();CHECK(*(U*)0x8c3ff0==2);CHECK(bits(*(float*)0x897d9c)==bits(vy*.4f));
 /* Lower-floor source continues the shared35 pool, plus its180tick reset. */
 {const U unrelated[]={0x111917,0x1112b3,0x108280,0x108000,0x107f50};for(U i=0;i<sizeof(unrelated)/sizeof(unrelated[0]);i++)return_stub(unrelated[i]);count_stub(0x108810,0x980104,0);
 for(U rate=60;rate<=120;rate+=30)for(U first=0;first<6;first++){
 copy((B*)0x897d88,initial,56000);put32(0x980014,12345);put32(0x8c3ff0,0);put32(0x892c7c,180);*(B*)0x4b838a=0;save_reference();
 for(U n=0;n<rate*4;n++){
 U p=first+n,opportunity=(rate==60||((rate==120)?!(p%2):(p%3)!=0));copy(current,(B*)0x897d88,56000);U rng=*(U*)0x980014,once=*(U*)0x8c3ff0,fade=*(U*)0x892c7c;
 if(opportunity){load_reference();install(0);scope(60,p);((void(*)(void))0x108db0)();save_reference();copy((B*)0x897d88,current,56000);put32(0x980014,rng);put32(0x8c3ff0,once);put32(0x892c7c,fade);}
 install(1);scope(rate,p);*(B*)0x48e611=0;*(B*)0x484d74=0x3c;*(B*)0x484d75=0x35;put32(0x892c74,0x47f590);*(unsigned short*)0x36aff8=0x3c;*(unsigned short*)0x36affa=0x35;
 ((void(*)(void))0x108db0)();equal((B*)0x897d88,reference,56000);CHECK(*(U*)0x980014==ref_rng&&*(U*)0x8c3ff0==ref_once&&*(U*)0x892c7c==ref_fade);
 }
 CHECK(*(U*)0x892c7c==(U)-1);
 }
 }
 /* Exact original caller window proves paused simulation is skipped while
  * the separate batch publisher continues on every high-rate draw. */
 {const U unrelated[]={0x111917,0x1112b3,0x111d1b,0x11223e,0x1119db,0x111496,0x111e5c,0x11248e};for(U i=0;i<sizeof(unrelated)/sizeof(unrelated[0]);i++)return_stub(unrelated[i]);return_stub(0x11700a);
 scope(120,0);*(B*)0x47e795=1;copy(current,(B*)0x897d88,56000);put32(0x980100,0);
 for(U n=0;n<12;n++){put32(0x1c3360,n);__asm__ volatile("push $1f;push %%ebx;jmp 0x116fce;1:":::"eax","ecx","edx","memory");equal(current,(B*)0x897d88,56000);CHECK(*(U*)0x980100==n+1);}
 }
 /* Original stage reset owns all lifecycle fields and remains in native units. */
 ((void(*)(void))0x1147b5)();for(U i=0;i<1000;i++)CHECK(*(short*)(0x897dbc+56*i)==-1);
 copy(current,(B*)0x897d88,56000);for(U n=0;n<12;n++){scope(n%3==0?0:n%3==1?90:120,n);call_update();equal(current,(B*)0x897d88,56000);}
 output("PASS glass1000 original full recurrence/birth/RNG/bounce/life/angles, every-draw publication\n");return 0;
}
void _start(void){syscall3(1,probe(),0,0);}
