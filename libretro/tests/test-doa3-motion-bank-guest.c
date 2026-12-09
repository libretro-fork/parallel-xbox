/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Freestanding real i386 execution; tester supplies original USA loop bytes. */
typedef unsigned u32;typedef unsigned char u8;
#include DOA3_MOTION_FIXTURE
static void copy(u32 a,const u8 *b,u32 n){for(u32 i=0;i<n;i++)((volatile u8*)a)[i]=b[i];}
static void fail(void){__asm__ volatile("int $0x80"::"a"(1),"b"(1));__builtin_unreachable();}
#define CHECK(x) do{if(!(x))fail();}while(0)
static u32 allocations,expected_size;
static u32 __attribute__((stdcall)) alloc(u32 bytes,u32 low,u32 alignment,u32 protect)
{CHECK(bytes==expected_size&&low==0xffffffff&&alignment==0x80&&protect==4);return 0x81000000+(allocations++)*0x500000;}
static void jump(u32 a,void *p){*(u8*)a=0xe9;*(u32*)(a+1)=(u32)p-a-5;}
static void call_loop(void)
{
 __asm__ volatile("pushal\n\txorl %%ebx,%%ebx\n\tmovl $0x81c9e,%%eax\n\tcall *%%eax\n\tpopal":::"eax","ecx","edx","memory","cc");
}
/* The hook's flags differ from native ADD, but the original ADD ESI/EDI and
 * CMP overwrite them before their only branch consumer. Execute all four
 * iterations unchanged and compare every published lower partition pointer. */
void run(void)
{
 copy(0x81c9e,bank_loop,sizeof bank_loop);*(u8*)0x81cf6=0xc3;jump(0x163e5b,alloc);
 for(u32 owned=0;owned<2;owned++){
  allocations=0;expected_size=owned?0x298000:0x498000;
  *(u32*)0x81cba=expected_size;
  if(owned){copy(0x6a471,helper,sizeof helper);*(u8*)0x81cd5=0xe8;*(u32*)0x81cd6=0x6a471-0x81cda;}
  call_loop();CHECK(allocations==4);
  for(u32 i=0;i<4;i++){
   u32 base=0x81000000+i*0x500000,record=0x4889b8+i*0x1c;
   CHECK(*(u32*)record==base&&*(u32*)(record+4)==base+0x200000&&*(u32*)(record+8)==base+0x218000);
   for(u32 j=0xc;j<0x1c;j+=4)CHECK(!*(u32*)(record+j));
   CHECK(*(u32*)(0x488a28+i*4)==(owned?0x85000000+i*0x200000:base+0x298000));
  }
 }
 __asm__ volatile("int $0x80"::"a"(1),"b"(0));__builtin_unreachable();
}
__asm__(".global _start\n_start:\nmov $192,%eax\nmov $65536,%ebx\nmov $5242880,%ecx\nmov $7,%edx\nmov $50,%esi\nmov $-1,%edi\nxor %ebp,%ebp\nint $0x80\ncmp $65536,%eax\njne 1f\ncall run\n1:mov $1,%eax\nmov $2,%ebx\nint $0x80\n");
