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
static void put32(U a,U v){*(U*)a=v;}
static void install(U enabled){
 for(U i=0;i<sizeof(doa3_debris_helpers)/sizeof(doa3_debris_helpers[0]);i++)copy((B*)doa3_debris_helpers[i].address,doa3_debris_helpers[i].bytes,doa3_debris_helpers[i].size);
 for(U i=0;i<sizeof(doa3_debris_sites)/sizeof(doa3_debris_sites[0]);i++)copy((B*)doa3_debris_sites[i].address,enabled?doa3_debris_sites[i].owned:doa3_debris_sites[i].original,doa3_debris_sites[i].size);
}
static void scope(U rate,U present){
 *(B*)0x480b70=1;put32(0x4a0474,1);*(B*)0x47e727=1;put32(0x8688f8,0);*(B*)0x48e613=1;put32(0x892c74,0x47f590);*(unsigned short*)0x36affa=0x35;put32(0x1c3390,0x1c0800);put32(0x2fd55c,rate);put32(0x2fd558,rate==120?0x3f000000:rate==90?0x3f2aaaab:0x3f800000);put32(0x1c3360,present);*(B*)0x47e795=0;*(B*)0x892c4e=3;
}
static void call_model(void){((void(*)(void))0x111d1b)();}
static void call_draw(void){((void(*)(void))0x111e5c)();}
static void count_jump(U a,U counter,U target){B b[]={0xff,5,0,0,0,0,0xe9,0,0,0,0};put32((U)b+2,counter);put32((U)b+7,target-a-sizeof(b));copy((B*)a,b,sizeof(b));}
static void return_stub(U a){*(B*)a=0xc3;}
static void count_stub(U a,U counter,U args){B b[]={0xff,5,0,0,0,0,0xc2,0,0};put32((U)b+2,counter);b[7]=args;copy((B*)a,b,sizeof(b));}
static B initial[3168],reference[3168],current[3168];
static void pool_save(B*p){copy(p,(B*)0x8853d0,1512);copy(p+1512,(B*)0x889108,792);copy(p+2304,(B*)0x8859b8,864);}
static void pool_load(const B*p){copy((B*)0x8853d0,p,1512);copy((B*)0x889108,p+1512,792);copy((B*)0x8859b8,p+2304,864);}
static void equal(const B*a,const B*b,U n){for(U i=0;i<n;i++)CHECK(a[i]==b[i]);}
static U opportunity(U rate,U p){return rate==60||((rate==120)?!(p%2):(p%3)!=0);}
static int probe(void){
 U map[6]={0x10000,0x9f0000,7,0x32,(U)-1,0};CHECK(syscall3(90,(int)map,0,0)==0x10000);
 /* Handwritten ABI model: two saved GPRs and two live x87 constants. */
 {B model[]={0x56,0x57,0xd9,0xee,0xd9,0xee,0xe9,0,0,0,0};put32((U)model+7,0x111d3e - 0x111d26);copy((B*)0x111d1b,model,sizeof(model));B epilogue[]={0xdd,0xd8,0x5f,0xdd,0xd8,0x5e,0xc3};copy((B*)0x111e55,epilogue,sizeof(epilogue));count_jump(0x111d43,0x980100,0x111e55);}
 install(1);
 for(U rate=60;rate<=120;rate+=30){put32(0x980100,0);U expected=0;
 for(U p=0;p<6000;p++){scope(rate,p);expected+=opportunity(rate,p);call_model();CHECK(*(U*)0x980100==expected);}}
 for(U test=0;test<13;test++){
 scope(120,1);put32(0x980100,0);switch(test){case 0:scope(0,1);break;case 1:scope(50,1);break;case 2:scope(60,1);break;case 3:*(B*)0x47e795=1;break;case 4:*(B*)0x480b70=2;break;case 5:put32(0x4a0474,0);break;case 6:*(B*)0x47e727=3;break;case 7:put32(0x8688f8,1);break;case 8:*(B*)0x48e613=0;break;case 9:put32(0x892c74,0);break;case 10:*(unsigned short*)0x36affa=0x44;break;case 11:put32(0x1c3390,0);break;case 12:put32(0x2fd558,0x3f800000);break;}
 call_model();CHECK(*(U*)0x980100==1);}
 output("PASS debris actual scattered i386 opportunity/stack/x87:18000 cases\n");
#ifdef DEBRIS_PRIVATE_FIXTURE
 int fd=syscall3(5,(int)DEBRIS_PRIVATE_FIXTURE,0,0);CHECK(fd>=0);U done=0;while(done<0x9f0000){int z=syscall3(3,fd,0x10000+done,0x9f0000-done);CHECK(z>0);done+=z;}syscall3(6,fd,0,0);
#else
 output("SKIP original-callee execution: provide own private fixture\n");return 0;
#endif
#ifdef DEBRIS_REAL_RAM
 {U rate=*(U*)0x2fd55c,gfx=*(U*)0x892c74,bank=gfx==0x47eb90?0:gfx==0x47f590?1:2;if(bank<2&&*(unsigned short*)(0x36aff8+2*bank)==0x35&&(rate==90||rate==120)&&*(U*)0x4a0474==1){pool_save(current);U p=*(U*)0x1c3360;put32(0x1c3360,rate==120?p|1:p-p%3);install(1);call_model();pool_save(reference);equal(current,reference,3168);put32(0x1c3360,p);output("PASS debris exact frozen guard tuple admission (no scope normalization)\n");}}
#endif
 /* Released tail-JMP padding must never execute in original RNG paths. */
 for(U i=0;i<11;i++)*(B*)(0x159d15+i)=0xcc;
 /* Original LCG/float conversion; only TLS lookup is redirected to private RW. */
 {B tls[]={0xb8,0,0,0x98,0,0xc3};copy((B*)0x1924f0,tls,sizeof(tls));}
 const U gpu[]={0x154420,0x1557a0,0x155740,0x157700};for(U i=0;i<sizeof(gpu)/sizeof(gpu[0]);i++)return_stub(gpu[i]);count_stub(0x154680,0x980110,0);count_stub(0x1562e0,0x980114,4);count_stub(0x1562f0,0x980114,4);
 pool_save(initial);
 for(U birth=0;birth<2;birth++){
 if(birth){put32(0x980014,0x12345678);((void(*)(void))0x111b44)();pool_save(initial);}
 for(U rate=60;rate<=120;rate+=30)for(U first=0;first<6;first++){
 pool_load(initial);copy(reference,initial,3168);
 for(U n=0;n<rate*70;n++){
 U p=first+n;pool_save(current);
 if(opportunity(rate,p)){pool_load(reference);install(0);scope(60,p);call_model();pool_save(reference);pool_load(current);}
 install(1);scope(rate,p);call_model();pool_save(current);equal(current,reference,3168);
 put32(0x980110,0);call_draw();CHECK(*(U*)0x980110>=1);
 }
 }
 }
 /* Existing native-unit data continues across OFF/high/load/rate changes. */
 pool_load(initial);copy(reference,initial,3168);
 for(U n=0;n<600;n++){
 U rates[]={60,120,90,60},rate=rates[(n/37)%4];pool_save(current);
 if(opportunity(rate,n)){pool_load(reference);install(0);scope(60,n);call_model();pool_save(reference);pool_load(current);}
 install(1);scope(rate,n);*(B*)0x48e611=0;*(B*)0x484d74=0x3c;call_model();pool_save(current);equal(reference,current,3168);
 }
 /* A saved PC in the retained body survives restoration of the original MOV. */
 {U entry=doa3_debris_sites[0].address+5+*(U*)(doa3_debris_sites[0].owned+1);install(0);scope(120,1);pool_save(current);
 __asm__ volatile("push $1f;push %%esi;push %%edi;flds 0x2075f0;flds 0x1ed8c0;push $0x111d43;mov $0x8853d8,%%eax;mov $42,%%edx;jmp *%0;1:"::"b"(entry):"eax","ecx","edx","memory");pool_save(reference);equal(current,reference,3168);
 scope(60,1);call_model();pool_save(reference);pool_load(current);
 __asm__ volatile("push $1f;push %%esi;push %%edi;flds 0x2075f0;flds 0x1ed8c0;push $0x111d43;mov $0x8853d8,%%eax;mov $42,%%edx;jmp *%0;1:"::"b"(entry):"eax","ecx","edx","memory");pool_save(current);equal(reference,current,3168);
 }
 /* Exact original pause caller window: update stopped, original draw still called. */
 {const U unrelated[]={0x111917,0x1112b3,0x110a20,0x11223e,0x1119db,0x111496,0x110be4,0x11248e};for(U i=0;i<sizeof(unrelated)/sizeof(unrelated[0]);i++)return_stub(unrelated[i]);return_stub(0x11700a);}
 install(1);scope(120,0);*(B*)0x47e795=1;pool_save(reference);
 for(U n=0;n<12;n++){put32(0x1c3360,n);put32(0x980110,0);__asm__ volatile("push $1f;push %%ebx;jmp 0x116fce;1:":::"eax","ecx","edx","memory");pool_save(current);equal(current,reference,3168);CHECK(*(U*)0x980110>=1);}
 /* Non-break mode returns before the hook and cannot advance or draw this pool. */
 *(B*)0x47e795=0;for(U mode=0;mode<5;mode++)if(mode!=3){*(B*)0x892c4e=mode;pool_save(reference);call_model();pool_save(current);equal(reference,current,3168);put32(0x980110,0);call_draw();CHECK(!*(U*)0x980110);}
 /* Original reset disables all88 records and survives subsequent high/OFF changes. */
 install(1);scope(120,1);((void(*)(void))0x1147b5)();pool_save(reference);for(U n=0;n<40;n++){scope(n%2?90:60,n);*(B*)0x892c4e=0xff;call_model();pool_save(current);equal(reference,current,3168);}
 output("PASS debris88 full original recurrence70s, birth/delay/death/damping/angles, every-draw original renderer, pause/mode and retained PC\n");return 0;
}
void _start(void){syscall3(1,probe(),0,0);}
