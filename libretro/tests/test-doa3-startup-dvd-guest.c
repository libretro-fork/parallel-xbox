/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Freestanding i386 execution of the tester's original startup bodies. */
typedef unsigned u32;typedef unsigned char u8;
#include DOA3_STARTUP_FIXTURE
static void copy(u32 a,const u8*b,u32 n){for(u32 i=0;i<n;i++)((volatile u8*)a)[i]=b[i];}
static void fail(void){__asm__ volatile("int $0x80"::"a"(1),"b"(1));__builtin_unreachable();}
#define CHECK(x) do{if(!(x))fail();}while(0)
static u32 opens,closes,deletes,mode,mounts,starts;
static u32 __attribute__((stdcall)) op(u32 n,u32 a,u32 b,u32 c,u32 d,u32 e,u32 f){(void)n;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return ++opens==1?0x111:mode?0xffffffff:0x222;}
static u32 __attribute__((stdcall)) info(u32 h,u32*p){(void)h;for(u32 i=0;i<13;i++)p[i]=0x100+i;p[8]=0;p[9]=0x700000;return 1;}
static u32 __attribute__((stdcall)) closef(u32 h){(void)h;closes++;return 1;}
static u32 __attribute__((stdcall)) disk(u32 n,u32*a,u32*b,u32*c){(void)n;if(a){a[0]=0;a[1]=1;}if(b){b[0]=0;b[1]=1;}if(c){c[0]=0;c[1]=1;}return 1;}
static u32 __attribute__((stdcall)) timecmp(u32 a,u32 b){(void)a;(void)b;return 0;}
static u32 __attribute__((stdcall)) attr(u32 a,u32 b){(void)a;(void)b;return 1;}
static u32 __attribute__((stdcall)) del(u32 a){(void)a;deletes++;return 1;}
static u32 noop(void){return 0;}
static u32 worker(void){starts++;return 1;}
static u32 handle(void){return 0x1234;}
static u32 status(void){return 3;}
static u32 mount(u32 id,u32 name,u32 zero,u32 buf){(void)zero;(void)buf;CHECK((id==1&&name==0x1ff898)||(id==2&&name==0x1ff8b4)||(id==3&&name==0x1ff8d0));mounts++;return 1;}
static void jump(u32 a,void*p){*(u8*)a=0xe9;*(u32*)(a+1)=(u32)p-a-5;}
void run(void){
 copy(0x843d6,launch,sizeof launch);*(u8*)0x843e4=0xc3;
 copy(0x9c840,startup,sizeof startup);copy(0x9d940,checker,sizeof checker);copy(0x9db30,getter,sizeof getter);copy(0x3b392,helper,sizeof helper);
 *(u8*)0x9dafe=0xe8;*(u32*)0x9daff=0x3b392-0x9db03;*(u32*)0x9c925=0x1ff8b4;*(u32*)0x9c949=0x1ff8d0;*(u32*)0x9c96c=0x1ff898;
 jump(0x1631c0,op);jump(0x162f85,info);jump(0x162caa,closef);jump(0x163747,disk);jump(0x1644e8,timecmp);jump(0x164dd7,attr);jump(0x164e7d,del);
 jump(0x9d920,worker);jump(0x16a8d0,noop);jump(0x169660,handle);jump(0x17ec00,noop);jump(0x16a360,noop);jump(0x169680,noop);jump(0x169530,mount);jump(0x169150,status);jump(0x169d40,noop);jump(0x16a940,noop);jump(0x16a6f0,noop);
 for(mode=0;mode<2;mode++){opens=closes=deletes=mounts=0;*(u32*)0x5e56a0=0xdeadbeef;((void(*)(void))0x9c840)();CHECK(opens==2&&closes==(mode?1u:2u)&&!deletes&&mounts==3);CHECK(!*(u32*)0x5e56a0);CHECK(*(u32*)0x5e56a4==0x700000);CHECK(*(u32*)0x5e5698==0x101);CHECK(!*(u32*)0x5e5688);starts=0;((void(*)(void))0x843d6)();CHECK(!starts);}
 __asm__ volatile("int $0x80"::"a"(1),"b"(0));__builtin_unreachable();
}
__asm__(".global _start\n_start:\nmov $192,%eax\nmov $65536,%ebx\nmov $13565952,%ecx\nmov $7,%edx\nmov $50,%esi\nmov $-1,%edi\nxor %ebp,%ebp\nint $0x80\ncmp $65536,%eax\njne 1f\ncall run\n1:mov $1,%eax\nmov $2,%ebx\nint $0x80\n");
