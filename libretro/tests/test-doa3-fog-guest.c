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




#include "../../patches/doa3/xemu-doa3-fog-code.h"
static void put32(U a,U v){*(U*)a=v;}
static void install(U enabled){
 for(U i=0;i<sizeof(doa3_fog_helpers)/sizeof(doa3_fog_helpers[0]);i++)copy((B*)doa3_fog_helpers[i].address,doa3_fog_helpers[i].bytes,doa3_fog_helpers[i].size);
 for(U i=0;i<sizeof(doa3_fog_sites)/sizeof(doa3_fog_sites[0]);i++)copy((B*)doa3_fog_sites[i].address,enabled?doa3_fog_sites[i].owned:doa3_fog_sites[i].original,doa3_fog_sites[i].size);
}
static void scope(U rate,U present){
 *(B*)0x480b70=1;put32(0x4a0474,1);*(B*)0x47e727=1;put32(0x8688f8,0);*(B*)0x48e613=1;*(B*)0x479cd0=1;put32(0x892c74,0x47f590);*(unsigned short*)0x36affa=0x35;put32(0x1c3390,0x1c0800);put32(0x2fd55c,rate);put32(0x2fd558,rate==120?0x3f000000:rate==90?0x3f2aaaab:0x3f800000);put32(0x1c3360,present);*(B*)0x47e795=0;
}
static void call_model(void){((void(*)(void))0x1152e0)();}
static void call_contact(void){__asm__ volatile("mov $0x980200,%%edi;push $0;push $0x980210;call 0x1156f5;add $8,%%esp":::"eax","ecx","edx","edi","memory");}
static void count_jump(U a,U counter,U target){B b[]={0xff,5,0,0,0,0,0xe9,0,0,0,0};put32((U)b+2,counter);put32((U)b+7,target-a-sizeof(b));copy((B*)a,b,sizeof(b));}
static void return_stub(U a){*(B*)a=0xc3;}
static void count_stub(U a,U counter){B b[]={0xff,5,0,0,0,0,0xc3};put32((U)b+2,counter);copy((B*)a,b,sizeof(b));}
static B initial[7020],reference[7020],current[7020];
static void equal(const B*a,const B*b,U n){for(U i=0;i<n;i++)CHECK(a[i]==b[i]);}
static void __attribute__((naked,noinline)) far_publish(void){__asm__ volatile("push %ebp;mov %esp,%ebp;sub $0x34,%esp;push %ebx;push %esi;push %edi;movl $1,-8(%ebp);jmp 0x11567d");}
static int probe(void){
 U map[6]={0x10000,0x9f0000,7,0x32,(U)-1,0};CHECK(syscall3(90,(int)map,0,0)==0x10000);
 /* Public synthetic frames retain the original saved-register/epilogue ABI. */
 {B model[]={0x55,0x89,0xe5,0x51,0x56,0x57,0xe9,0,0,0,0};copy((B*)0x1152e0,model,sizeof(model));B me[]={0x5f,0x5e,0xc9,0xc3};copy((B*)0x1153d3,me,sizeof(me));count_jump(0x1152f0,0x980100,0x1153d3);
 B contact[]={0x55,0x89,0xe5,0x53,0x56,0xe9,0,0,0,0};put32((U)contact+6,0x115705-0x1156ff);copy((B*)0x1156f5,contact,sizeof(contact));count_jump(0x11570a,0x980104,0x11574a);count_jump(0x11574a,0x98010c,0x1159d2);B ce[]={0x5e,0x5b,0xc9,0xc3};copy((B*)0x1159d2,ce,sizeof(ce));}
 install(1);
 for(U rate=60;rate<=120;rate+=30){put32(0x980100,0);put32(0x980104,0);put32(0x98010c,0);U expected=0;
 for(U p=0;p<6000;p++){scope(rate,p);expected+=(rate==60||((rate==120)?!(p%2):(p%3)!=0));call_model();call_contact();CHECK(*(U*)0x980100==expected&&*(U*)0x980104==expected&&*(U*)0x98010c==p+1);}}
 for(U test=0;test<14;test++){
 scope(120,1);put32(0x980100,0);switch(test){case 0:scope(0,1);break;case 1:scope(50,1);break;case 2:scope(60,1);break;case 3:*(B*)0x47e795=1;break;case 4:*(B*)0x480b70=2;break;case 5:put32(0x4a0474,0);break;case 6:*(B*)0x47e727=3;break;case 7:put32(0x8688f8,1);break;case 8:*(B*)0x48e613=0;break;case 9:put32(0x892c74,0);break;case 10:*(unsigned short*)0x36affa=0x44;break;case 11:put32(0x1c3390,0);break;case 12:put32(0x2fd558,0x3f800000);break;case 13:*(B*)0x479cd0=0;break;}
 call_model();CHECK(*(U*)0x980100==1);}
 output("PASS fog actual scattered i386 opportunity/stack/remainder:18000 cases\n");
#ifdef FOG_PRIVATE_FIXTURE
 int fd=syscall3(5,(int)FOG_PRIVATE_FIXTURE,0,0);CHECK(fd>=0);U done=0;while(done<0x9f0000){int z=syscall3(3,fd,0x10000+done,0x9f0000-done);CHECK(z>0);done+=z;}syscall3(6,fd,0,0);
#else
 output("SKIP original-callee execution: provide own private fixture\n");return 0;
#endif
 /* Unrelated light/RNG and dust/RNG sections remain entered every draw.
  * Counting stubs isolate the195-owner proof; no global RNG parity is claimed. */
 count_stub(0x1139ba,0x980108);count_jump(0x11574a,0x98010c,0x1159d2);
#ifdef FOG_REAL_RAM
 {U rate=*(U*)0x2fd55c,gfx=*(U*)0x892c74,bank=gfx==0x47eb90?0:gfx==0x47f590?1:2;if(bank<2&&*(unsigned short*)(0x36aff8+2*bank)==0x35&&(rate==90||rate==120)&&*(U*)0x4a0474==1){copy(current,(B*)0x8a5890,7020);U p=*(U*)0x1c3360;put32(0x1c3360,rate==120?p|1:p-p%3);install(1);call_model();equal(current,(B*)0x8a5890,7020);put32(0x1c3360,p);output("PASS fog exact frozen guard tuple admission (no scope normalization)\n");}}
#endif
 copy(initial,(B*)0x8a5890,7020);put32(0x980200,*(U*)0x8a5890);put32(0x980204,*(U*)0x8a5894);put32(0x980208,*(U*)0x8a5898);
 const U gpu[]={0x10fc2b,0x10fc57,0x155e10,0x11263f,0x112691,0x1558a0,0x1b2390};for(U i=0;i<sizeof(gpu)/sizeof(gpu[0]);i++)return_stub(gpu[i]);count_stub(0x112ec1,0x980110);
 for(U rate=60;rate<=120;rate+=30)for(U first=0;first<6;first++){
 copy((B*)0x8a5890,initial,7020);copy(reference,initial,7020);
 for(U n=0;n<rate*30;n++){
 U p=first+n,opportunity=(rate==60||((rate==120)?!(p%2):(p%3)!=0));copy(current,(B*)0x8a5890,7020);
 if(opportunity){copy((B*)0x8a5890,reference,7020);install(0);scope(60,p);call_model();call_contact();copy(reference,(B*)0x8a5890,7020);copy((B*)0x8a5890,current,7020);}
 install(1);scope(rate,p);put32(0x980108,0);put32(0x98010c,0);call_model();call_contact();equal((B*)0x8a5890,reference,7020);CHECK(*(U*)0x980108==1&&*(U*)0x98010c==1);
 put32(0x980110,0);far_publish();((void(*)(void))0x1156b2)();CHECK(*(U*)0x980110==2);
 }
 }
 /* Rate switches/load continuation keep existing native-unit descriptors. */
 copy((B*)0x8a5890,initial,7020);copy(reference,initial,7020);
 for(U n=0;n<600;n++){
 U rates[]={60,120,90,60},rate=rates[(n/37)%4],opportunity=(rate==60||((rate==120)?!(n%2):(n%3)!=0));copy(current,(B*)0x8a5890,7020);
 if(opportunity){copy((B*)0x8a5890,reference,7020);install(0);scope(60,n);call_model();call_contact();copy(reference,(B*)0x8a5890,7020);copy((B*)0x8a5890,current,7020);}
 install(1);scope(rate,n);*(B*)0x48e611=0;*(B*)0x484d74=0x3c;call_model();call_contact();equal(reference,(B*)0x8a5890,7020);
 }
 /* Retained model code may return safely after the source MOV is restored. */
 {U entry=doa3_fog_sites[0].address+5+*(U*)(doa3_fog_sites[0].owned+1);install(0);scope(120,1);copy(current,(B*)0x8a5890,7020);
 __asm__ volatile("push $1f;push %%ebp;mov %%esp,%%ebp;push %%ecx;push %%esi;push %%edi;push $0x1152f0;jmp *%0;1:"::"b"(entry):"eax","ecx","edx","memory");equal(current,(B*)0x8a5890,7020);
 scope(60,1);call_model();copy(reference,(B*)0x8a5890,7020);copy((B*)0x8a5890,current,7020);
 __asm__ volatile("push $1f;push %%ebp;mov %%esp,%%ebp;push %%ecx;push %%esi;push %%edi;push $0x1152f0;jmp *%0;1:"::"b"(entry):"eax","ecx","edx","memory");equal(reference,(B*)0x8a5890,7020);
 }
 /* Native/source caller pause test: simulation and contact stay stopped while
  * the same original batch publication paths remain callable every draw. */
 count_stub(0x1161cf,0x980120);count_stub(0x112dfc,0x980124);return_stub(0x116b7c);install(1);scope(120,0);*(B*)0x47e795=1;copy(current,(B*)0x8a5890,7020);put32(0x980120,0);put32(0x980124,0);
 for(U n=0;n<12;n++){put32(0x1c3360,n);((void(*)(void))0x116b64)();equal(current,(B*)0x8a5890,7020);CHECK(!*(U*)0x980120&&!*(U*)0x980124);put32(0x980110,0);far_publish();((void(*)(void))0x1156b2)();CHECK(*(U*)0x980110==2);}
 output("PASS fog195 original sine/wrap/opacity/contact recurrence30s across all phases, both original batch caller paths everydraw\n");return 0;
}
void _start(void){syscall3(1,probe(),0,0);}
