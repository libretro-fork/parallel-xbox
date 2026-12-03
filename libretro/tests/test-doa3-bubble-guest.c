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






#include "../../patches/doa3/xemu-doa3-debris-code.h"
#include "../../patches/doa3/xemu-doa3-bubble-code.h"
static void put32(U a,U v){*(U*)a=v;}
static void install(U enabled){
 for(U i=0;i<sizeof(doa3_debris_helpers)/sizeof(doa3_debris_helpers[0]);i++)copy((B*)doa3_debris_helpers[i].address,doa3_debris_helpers[i].bytes,doa3_debris_helpers[i].size);
 for(U i=0;i<sizeof(doa3_bubble_helpers)/sizeof(doa3_bubble_helpers[0]);i++)copy((B*)doa3_bubble_helpers[i].address,doa3_bubble_helpers[i].bytes,doa3_bubble_helpers[i].size);
 for(U i=0;i<sizeof(doa3_bubble_sites)/sizeof(doa3_bubble_sites[0]);i++)copy((B*)doa3_bubble_sites[i].address,enabled?doa3_bubble_sites[i].owned:doa3_bubble_sites[i].original,doa3_bubble_sites[i].size);
}
static void scope(U rate,U present){
 *(B*)0x480b70=1;put32(0x4a0474,1);*(B*)0x47e727=1;put32(0x8688f8,0);*(B*)0x48e613=1;put32(0x892c74,0x47f590);*(unsigned short*)0x36affa=0x35;put32(0x1c3390,0x1c0800);put32(0x2fd55c,rate);put32(0x2fd558,rate==120?0x3f000000:rate==90?0x3f2aaaab:0x3f800000);put32(0x1c3360,present);*(B*)0x47e795=0;
}
static void call_model(void){((void(*)(void))0x114f0d)();}
static void call_draw(void){__asm__ volatile("push $0x868860;call 0x114fce;add $4,%%esp":::"eax","ecx","edx","memory");}
static void count_jump(U a,U counter,U target){B b[]={0xff,5,0,0,0,0,0xe9,0,0,0,0};put32((U)b+2,counter);put32((U)b+7,target-a-sizeof(b));copy((B*)a,b,sizeof(b));}
static void return_stub(U a,U args){B b[]={0xc2,0,0};b[1]=args;copy((B*)a,b,sizeof(b));}
static void count_stub(U a,U counter,U args){B b[]={0xff,5,0,0,0,0,0xc2,0,0};put32((U)b+2,counter);b[7]=args;copy((B*)a,b,sizeof(b));}
static B initial[2400],reference[2400],current[2400];
static U ref_rng;
static void pool_save(B*p){for(U g=0;g<6;g++)copy(p+g*400,(B*)(0x890bec+g*420),400);}
static void pool_load(const B*p){for(U g=0;g<6;g++)copy((B*)(0x890bec+g*420),p+g*400,400);}
static void equal(const B*a,const B*b,U n){for(U i=0;i<n;i++)CHECK(a[i]==b[i]);}
static U opportunity(U rate,U p){return rate==60||((rate==120)?!(p%2):(p%3)!=0);}
static int probe(void){
 U map[6]={0x10000,0x9f0000,7,0x32,(U)-1,0};CHECK(syscall3(90,(int)map,0,0)==0x10000);
 /* Handwritten ABI model uses the original saved frame, no x87 assumptions. */
 {B model[]={0x55,0x89,0xe5,0x83,0xec,0x14,0x53,0x56,0x57,0x31,0xdb,0xe9,0,0,0,0};put32((U)model+12,0x114f18 - 0x114f1d);copy((B*)0x114f0d,model,sizeof(model));B epilogue[]={0x5f,0x5e,0x5b,0xc9,0xc3};copy((B*)0x114fc9,epilogue,sizeof(epilogue));count_jump(0x114f1d,0x980100,0x114fc9);}
 install(1);
 for(U rate=60;rate<=120;rate+=30){put32(0x980100,0);U expected=0;
 for(U p=0;p<6000;p++){scope(rate,p);*(B*)0x892c4e=0;expected+=opportunity(rate,p);call_model();CHECK(*(U*)0x980100==expected);}}
 for(U test=0;test<13;test++){
 scope(120,1);put32(0x980100,0);switch(test){case 0:scope(0,1);break;case 1:scope(50,1);break;case 2:scope(60,1);break;case 3:*(B*)0x47e795=1;break;case 4:*(B*)0x480b70=2;break;case 5:put32(0x4a0474,0);break;case 6:*(B*)0x47e727=3;break;case 7:put32(0x8688f8,1);break;case 8:*(B*)0x48e613=0;break;case 9:put32(0x892c74,0);break;case 10:*(unsigned short*)0x36affa=0x44;break;case 11:put32(0x1c3390,0);break;case 12:put32(0x2fd558,0x3f800000);break;}
 call_model();CHECK(*(U*)0x980100==1);}
 output("PASS bubble actual scattered i386 opportunity/stack/shared phase:18000 cases\n");
#ifdef BUBBLE_PRIVATE_FIXTURE
 int fd=syscall3(5,(int)BUBBLE_PRIVATE_FIXTURE,0,0);CHECK(fd>=0);U done=0;while(done<0x9f0000){int z=syscall3(3,fd,0x10000+done,0x9f0000-done);CHECK(z>0);done+=z;}syscall3(6,fd,0,0);
#else
 output("SKIP original-callee execution: provide own private fixture\n");return 0;
#endif
#ifdef BUBBLE_REAL_RAM
 {U rate=*(U*)0x2fd55c,gfx=*(U*)0x892c74,bank=gfx==0x47eb90?0:gfx==0x47f590?1:2;if(bank<2&&*(unsigned short*)(0x36aff8+2*bank)==0x35&&(rate==90||rate==120)&&*(U*)0x4a0474==1){pool_save(current);U p=*(U*)0x1c3360;put32(0x1c3360,rate==120?p|1:p-p%3);install(1);call_model();pool_save(reference);equal(current,reference,2400);put32(0x1c3360,p);output("PASS bubble exact frozen guard tuple admission (no scope normalization)\n");}}
#endif
 /* Released tail-JMP padding must never execute in original RNG paths. */
 for(U i=0;i<11;i++)*(B*)(0x159d15+i)=0xcc;
 /* Original RNG/float conversion; only TLS lookup points at private RW. */
 {B tls[]={0xb8,0,0,0x98,0,0xc3};copy((B*)0x1924f0,tls,sizeof(tls));}
 *(B*)0x892c4e=0; /* Intact-lab mode must share the same cadence. */
 /* The original point renderer fills a private vertex buffer. Graphics APIs
  * are isolated with their exact source argument cleanup; no image claim. */
 {B lock[]={0x8b,0x44,0x24,0x10,0xc7,0,0,0,0x97,0,0xff,5,0x10,1,0x98,0,0xc2,0x14,0};copy((B*)0x1b22e0,lock,sizeof(lock));}
 const U noargs[]={0x154680,0x1558a0,0x155e10,0x1b2390,0x1b23c0};for(U i=0;i<sizeof(noargs)/sizeof(noargs[0]);i++)return_stub(noargs[i],0);
 const U four[]={0x1b2520,0x1b2440,0x1b45f0};for(U i=0;i<sizeof(four)/sizeof(four[0]);i++)return_stub(four[i],4);
 const U eight[]={0x1b0ec0,0x1b1cc0,0x1b2930,0x1b1be0};for(U i=0;i<sizeof(eight)/sizeof(eight[0]);i++)return_stub(eight[i],8);
 return_stub(0x1b4230,12);count_stub(0x1b38a0,0x980114,12);
 pool_save(initial);
 for(U birth=0;birth<2;birth++){
 if(birth){for(U g=0;g<6;g++)for(U i=0;i<10;i++)put32(0x890bec+g*420+i*40+36,(U)-1);pool_save(initial);}
 for(U rate=60;rate<=120;rate+=30)for(U first=0;first<6;first++){
 pool_load(initial);copy(reference,initial,2400);put32(0x980014,0x12345678);ref_rng=*(U*)0x980014;
 for(U n=0;n<rate*20;n++){
 U p=first+n;pool_save(current);U rng=*(U*)0x980014;
 if(opportunity(rate,p)){pool_load(reference);put32(0x980014,ref_rng);install(0);scope(60,p);call_model();pool_save(reference);ref_rng=*(U*)0x980014;pool_load(current);put32(0x980014,rng);}
 install(1);scope(rate,p);call_model();pool_save(current);equal(current,reference,2400);CHECK(*(U*)0x980014==ref_rng);
 put32(0x980110,0);call_draw();CHECK(*(U*)0x980110==1);
 }
 }
 }
 pool_load(initial);copy(reference,initial,2400);ref_rng=*(U*)0x980014;
 for(U n=0;n<600;n++){
 U rates[]={60,120,90,60},rate=rates[(n/37)%4];pool_save(current);U rng=*(U*)0x980014;
 if(opportunity(rate,n)){pool_load(reference);put32(0x980014,ref_rng);install(0);scope(60,n);call_model();pool_save(reference);ref_rng=*(U*)0x980014;pool_load(current);put32(0x980014,rng);}
 install(1);scope(rate,n);*(B*)0x48e611=0;*(B*)0x484d74=0x3c;call_model();pool_save(current);equal(reference,current,2400);CHECK(*(U*)0x980014==ref_rng);
 }
 /* Restore the caller while a PC is retained inside the dependency wrapper. */
 {U entry=doa3_bubble_sites[0].address+5+*(U*)(doa3_bubble_sites[0].owned+1);install(0);scope(120,1);pool_save(current);U rng=*(U*)0x980014;
 __asm__ volatile("push $1f;push %%ebp;mov %%esp,%%ebp;sub $20,%%esp;push %%ebx;push %%esi;push %%edi;push $0x114f1d;jmp *%0;1:"::"S"(entry):"eax","ecx","edx","memory");pool_save(reference);equal(current,reference,2400);CHECK(*(U*)0x980014==rng);
 scope(60,1);call_model();pool_save(reference);ref_rng=*(U*)0x980014;pool_load(current);put32(0x980014,rng);
 __asm__ volatile("push $1f;push %%ebp;mov %%esp,%%ebp;sub $20,%%esp;push %%ebx;push %%esi;push %%edi;xor %%ebx,%%ebx;push $0x114f1d;jmp *%0;1:"::"S"(entry):"eax","ecx","edx","memory");pool_save(current);equal(reference,current,2400);CHECK(*(U*)0x980014==ref_rng);
 }
 /* Exact original pause window still publishes the original point renderer. */
 {B end[]={0x83,0xc4,4,0xc9,0xc2,4,0};copy((B*)0x1168fe,end,sizeof(end));}install(1);scope(120,0);*(B*)0x47e795=1;pool_save(reference);ref_rng=*(U*)0x980014;
 for(U n=0;n<12;n++){put32(0x1c3360,n);put32(0x980110,0);__asm__ volatile("push $0x868860;push $1f;push %%ebp;mov %%esp,%%ebp;jmp 0x1168e8;1:":::"eax","ecx","edx","memory");pool_save(current);equal(current,reference,2400);CHECK(*(U*)0x980014==ref_rng&&*(U*)0x980110==1);}
 output("PASS bubble60 full original birth/RNG/acceleration/lifetime20s, every-draw point renderer, pause and retained PC\n");return 0;
}
void _start(void){syscall3(1,probe(),0,0);}
