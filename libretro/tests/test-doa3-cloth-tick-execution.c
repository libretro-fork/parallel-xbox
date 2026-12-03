/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Freestanding Linux i386: execute only project-owned gate bytes and stubs. */
typedef unsigned u32;
static volatile u32 snapshot[9];
static volatile u32 endpoint,before_flags;
static volatile float top,below;
static volatile unsigned short status;
static u32 host_stack __attribute__((used));
/* HELPERS */
static int system_call(u32 n, u32 a, u32 b, u32 c)
{
    int result;
    __asm__ volatile("int $0x80" : "=a"(result) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return result;
}
static void finish(int failure)
{
    static const char pass[] = "PASS 12336 actual x86 type5 gates: zero/native, rates, phase, registers, flags, x87 and stack\n";
    static const char fail[] = "FAIL actual x86 type5 gate execution\n";
    system_call(4, 1, (u32)(failure ? fail : pass), failure ? sizeof(fail)-1 : sizeof(pass)-1);
    system_call(1, failure, 0, 0);
    __builtin_unreachable();
}
static void copy(u32 target, const unsigned char *source, u32 size)
{
    for (u32 i = 0; i < size; i++) ((volatile unsigned char *)target)[i] = source[i];
}
extern void invoke(u32 paused);
__asm__(
".text\n"
"invoke: pushal\n movl %esp,host_stack\n movl 36(%esp),%eax\n"
"fninit\n fld1\n fldz\n cmpl $0,%eax\n pushfl\n popl before_flags\n"
"movl $0x12345678,%eax\n movl $0x23456789,%ecx\n movl $0x3456789a,%edx\n"
"movl $0x456789ab,%ebx\n movl $0x56789abc,%ebp\n movl $0x6789abcd,%esi\n"
"movl $0x789abcde,%edi\n movl $0x500000,%esp\n jmp *entry_address\n"
"solve_capture: movl $0,endpoint\n jmp capture\n draw_capture: movl $1,endpoint\n capture: pushfl\n pushal\n movl %esp,%esi\n movl $snapshot,%edi\n movl $9,%ecx\n cld\n rep movsl\n"
"fstps top\n fstps below\n fnstsw status\n movl host_stack,%esp\n popal\n ret\n");
static const u32 entry_address __attribute__((used)) = 0x42af4;
extern void solve_capture(void),draw_capture(void);
void _start(void)
{
    u32 mapping[6] = {0x10000, 0x500000, 7, 0x32, (u32)-1, 0};
    if ((u32)system_call(90, (u32)mapping, 0, 0) != mapping[0]) finish(1);
    /* INSTALL */
    *(volatile unsigned char*)0x42afa=0xe9;*(volatile u32*)0x42afb=(u32)solve_capture-0x42aff;
    *(volatile unsigned char*)0x42cdf=0xe9;*(volatile u32*)0x42ce0=(u32)draw_capture-0x42ce4;
    for(u32 rate=60;rate<=120;rate+=30)for(u32 flag=0;flag<2;flag++)for(u32 positive=0;positive<2;positive++)for(u32 index=0;index<1028;index++){
     u32 counter=index<1024?index:index==1024?0x7ffffffe:index==1025?0x7fffffff:index==1026?0xfffffffe:0xffffffff;
     *(volatile unsigned char*)0x2fd55c=rate;*(volatile unsigned char*)0x48e613=flag;*(volatile u32*)0x1c3360=counter;
     invoke(positive);
     u32 skip=!positive||(flag&&((rate==90&&counter%3==0)||(rate==120&&(counter&1))));
     if(endpoint!=skip||snapshot[3]!=0x4ffffc||snapshot[0]!=0x789abcde||snapshot[1]!=0x6789abcd||snapshot[2]!=0x56789abc||snapshot[4]!=0x456789ab||snapshot[5]!=0x3456789a||snapshot[6]!=0x23456789||snapshot[7]!=0x12345678||snapshot[8]!=before_flags||top!=0||below!=1||status)finish(1);
    }
    finish(0);
}
