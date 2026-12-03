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

#include "../../patches/doa3/xemu-doa3-camera-period-code.h"
static void put32(U a,U v){*(U*)a=v;}
static void __attribute__((naked,noinline)) run_curve(void){__asm__ volatile("pushal;movl 0x910008,%ebx;call 0x34a70;movl %eax,0x910004;popal;ret");}
static U descriptor;
static void scope(U rate,U camera,U side){
 zero((B*)0x3c0000,0x10000);zero((B*)0x470000,0x50000);
 *(B*)0x2fd55c=rate;put32(0x2fd558,rate==120?0x3f000000:0x3f800000);*(B*)0x48e613=1;*(B*)0x480b70=1;put32(0x4a0474,1);put32(0x4a0d94,0);put32(0x34ae1,0x203560);
 put32(0x3c7ed8,camera);U owner=0x3c29c0+0xcc0*camera;*(B*)(owner+0xaf4)=1;*(B*)(owner+0xaf7)=3;descriptor=owner+(side?0x4ac:0x3e0);put32(0x910008,descriptor);
 put32(descriptor+0x6c,2);put32(descriptor+0x78,21);put32(descriptor+0x7c,21);put32(descriptor+0x80,0);put32(descriptor+0x84,0);put32(descriptor+0x88,2);for(U j=0;j<16;j++)*(B*)(descriptor+0x40+j)=0xa5;
 put32(0x910000,0);put32(0x910004,99);put32(0x910010,99);put32(0x910024,0);put32(0x910028,0);
}
static float old_ratio(U key,U end,U sub,U period){return ((float)key+(period==1?(float)sub:((float)sub-1.0f)/(float)period))/(float)end;}
static U old_linear(U d,U out,float t){for(U a=0;a<3;a++)*(float*)(out+a*4)=*(float*)(d+a*4)+(*(float*)(d+0x30+a*4)-*(float*)(d+a*4))*t;return 1;}
static void matrix_stack(U index){if(!index){CHECK(*(U*)0x910030==0);put32(0x91003c,*(U*)0x910038);put32(0x910030,1);}else{CHECK(index==1&&*(U*)0x910030==1);put32(0x910038,*(U*)0x91003c);put32(0x910030,0);}}
static void matrix_load(U matrix){put32(0x910034,matrix);put32(0x910038,matrix);}
static void matrix_transform(U in,U out){for(U a=0;a<3;a++)*(float*)(out+4*a)=*(float*)(in+4*a)+*(float*)(*(U*)0x910038+4*a);}
static void jump(U a,U target){*(B*)a=0xe9;put32(a+1,target-a-5);}
static void install_math(void){
 jump(0x32a70,(U)old_ratio);
 const B linear[]={0xff,0x74,0x24,4,0x51,0x50,0xb8,0,0,0,0,0xff,0xd0,0x83,0xc4,12,0xc3};copy((B*)0x32b50,linear,sizeof(linear));put32(0x32b57,(U)old_linear);
 const B one[]={0x51,0xb8,0,0,0,0,0xff,0xd0,0x83,0xc4,4,0xc3};
 copy((B*)0x154610,one,sizeof(one));put32(0x154612,(U)matrix_stack);
 copy((B*)0x154640,one,sizeof(one));put32(0x154642,(U)matrix_stack);
 copy((B*)0x154680,one,sizeof(one));put32(0x154682,(U)matrix_load);
 const B two[]={0x52,0x51,0xb8,0,0,0,0,0xff,0xd0,0x83,0xc4,8,0xc3};copy((B*)0x154750,two,sizeof(two));put32(0x154753,(U)matrix_transform);
}
static U command_handler(U d){
 put32(0x91001c,d);put32(0x910020,*(U*)0x910020+1);
 U op=*(U*)0x910018;
 if(*(U*)0x910028)put32(0x910040,*(U*)*(U*)(d+0x64));
 if(op>=2&&op<=7){put32(d+0x6c,2);put32(d+0x78,21);put32(d+0x7c,op<5?0:1);put32(d+0x80,0);}
 if(op==9){put32(d+0x84,*(U*)0x910024);put32(d+0x88,2);}
 return 0x1234;
}
static void __attribute__((naked,noinline)) run_dispatch(void){__asm__ volatile("pushal;movl 0x910008,%ebx;movl 0x910018,%ecx;call 0x34a9d;movl %eax,0x910004;popal;ret");}
static int probe(void){
 U map[6]={0x10000,0x9f0000,7,0x32,(U)-1,0};CHECK(syscall3(90,(int)map,0,0)==0x10000);
 for(U i=0;i<sizeof(doa3_camera_period_helpers)/sizeof(doa3_camera_period_helpers[0]);i++)copy((B*)doa3_camera_period_helpers[i].address,doa3_camera_period_helpers[i].bytes,doa3_camera_period_helpers[i].size);
 const B entry[]={0x55,0x89,0xe5,0x51,0x56,0x31,0xf6,0xe9};copy((B*)0x34a70,entry,sizeof(entry));put32(0x34a78,0x34a90-0x34a7c);
 *(B*)0x34a90=0x2e;*(B*)0x34a91=0xe8;put32(0x34a92,DOA3_CAMERA_PERIOD_ENTRY-0x34a96);
 const B fall[]={0x89,0x0d,0x10,0x00,0x91,0x00,0xc7,0x05,0,0,0x91,0,1,0,0,0,0xc7,0x43,0x40,0,0,0x80,0x3f,0x31,0xf6,0xe9};copy((B*)0x34a96,fall,sizeof(fall));put32(0x34ab0,0x34d3c-0x34ab4);
 const B epilogue[]={0x89,0xf0,0x5e,0x89,0xec,0x5d,0xc3};copy((B*)0x34d3c,epilogue,sizeof(epilogue));
 U cases=0;
 for(U c=0;c<5;c++)for(U side=0;side<2;side++){
 scope(120,c,side);run_curve();CHECK(*(U*)0x910004==0&&*(U*)0x910000==1&&*(U*)0x910010==1&&*(U*)(descriptor+0x88)==1);CHECK(*(U*)(descriptor+0x40)==0x3f800000);CHECK(*(U*)(descriptor+0x7c)==21&&*(U*)(descriptor+0x80)==0);cases++;
 run_curve();CHECK(*(U*)0x910000==1&&*(U*)0x910010==0);cases++;
 scope(120,c,side);put32(descriptor+0x7c,20);run_curve();CHECK(*(U*)0x910004==0&&*(U*)0x910000==1&&*(U*)0x910010==1&&*(U*)(descriptor+0x88)==1);cases++;
 for(U k=0;k<13;k++){
 scope(120,c,side);
 switch(k){case 0:*(B*)0x2fd55c=60;break;case 1:put32(0x2fd558,0x3f800000);break;case 2:*(B*)0x48e613=0;break;case 3:*(B*)0x480b70=2;break;case 4:put32(0x4a0474,2);break;case 5:*(B*)0x47e795=1;break;case 6:put32(0x4a0d94,1);break;case 7:*(B*)(0x3c29c0+0xcc0*c+0xaf7)=1;break;case 8:*(B*)(0x3c29c0+0xcc0*c+0xb02)=1;break;case 9:put32(descriptor+0x84,1);break;case 10:put32(descriptor+0x6c,0);break;case 11:*(B*)(0x3c29c0+0xcc0*c+0xaf4)=0;break;case 12:put32(0x3c7ed8,(c+1)%5);break;}
 run_curve();CHECK(*(U*)0x910004==0&&*(U*)0x910000==1&&*(U*)(descriptor+0x88)==2);cases++;
 }
 }
 *(B*)0x34a9d=0x53;*(B*)0x34a9e=0x67;*(B*)0x34a9f=0x2e;*(B*)0x34aa0=0xe8;put32(0x34aa1,DOA3_CAMERA_PERIOD_DISPATCH-0x34aa5);
 const B finish[]={0x83,0xc4,4,0xc3};copy((B*)0x34aa5,finish,sizeof(finish));
 for(U op=0;op<10;op++)put32(0x2e8cb0+op*4,(U)command_handler);
 for(U c=0;c<5;c++)for(U side=0;side<2;side++)for(U op=0;op<10;op++){
 scope(120,c,side);put32(descriptor+0x88,1);put32(0x910018,op);put32(0x910020,0);run_dispatch();
 CHECK(*(U*)0x910004==0x1234&&*(U*)0x91001c==descriptor&&*(U*)0x910020==1);
 if(op>=2&&op<=7){CHECK(*(U*)(descriptor+0x80)==1);U key=op<5?0:1;CHECK(*(U*)(descriptor+0x7c)==key);/* Original32A70 native ratio is key/N; high ratio is (key+(phase-1)/2)/N. */float native=(float)key/21.0f;float high=((float)key+((float)*(U*)(descriptor+0x80)-1.0f)*.5f)/21.0f;CHECK(bits(native)==bits(high));}
 else CHECK(*(U*)(descriptor+0x80)==0);
 CHECK(*(U*)(descriptor+0x88)==1);cases++;
 }
 for(U origin=0;origin<2;origin++){
 scope(120,0,0);put32(descriptor+0x88,origin);put32(0x910018,9);run_dispatch();CHECK(*(U*)(descriptor+0x88)==origin);
 put32(0x910018,5);run_dispatch();CHECK(*(U*)(descriptor+0x80)==origin);cases++;
 }
 for(U origin=0;origin<2;origin++){
 scope(120,0,0);put32(descriptor+0x88,origin);put32(0x910018,9);put32(0x910024,5);run_dispatch();
 CHECK(*(U*)(descriptor+0x88)==(origin?1:2));
 U left=*(U*)(descriptor+0x88)-1;if(!left){put32(descriptor+0x84,*(U*)(descriptor+0x84)-1);left=2;}put32(descriptor+0x88,left);
 CHECK(*(U*)(descriptor+0x84)==(origin?4:5));cases++;
 }
 install_math();
 for(U side=0;side<2;side++)for(U mirror=0;mirror<2;mirror++)for(U foreign=0;foreign<2;foreign++){
 scope(120,0,side);U owner=0x3c29c0,world=owner+(side?0:0x10);
 put32(descriptor+0x50,owner+(foreign?0x670:0x630));put32(descriptor+0x54,descriptor);put32(descriptor+0x58,descriptor+0x30);put32(descriptor+0x64,world);put32(descriptor+0x98,owner);
 put32(descriptor+0x74,0);put32(descriptor+0x78,20);put32(descriptor+0x7c,20);put32(descriptor+0x80,1);put32(descriptor+0x88,1);*(B*)(owner+0x740)=mirror;
 *(float*)descriptor=0;*(float*)(descriptor+4)=0;*(float*)(descriptor+8)=0;*(float*)(descriptor+0x30)=20;*(float*)(descriptor+0x34)=0;*(float*)(descriptor+0x38)=0;
 *(float*)(owner+0x6f0)=100;*(float*)(owner+0x6f4)=0;*(float*)(owner+0x6f8)=0;
 *(float*)world=119.5f;put32(0x910030,0);put32(0x910038,owner+0x630);put32(0x910028,1);put32(0x910018,5);run_dispatch();
 float expected=foreign?119.5f:mirror?81.0f:119.0f;CHECK(*(U*)0x910040==bits(expected));
 if(!foreign){CHECK(*(U*)0x910030==0);CHECK(*(U*)0x910034==owner+0x6f0);CHECK(*(U*)0x910038==owner+0x630);}
 CHECK(*(U*)0x910004==0x1234);cases++;
 }
 CHECK(cases==272);output("PASS actual scattered camera period: 272 cases\n");return 0;
}
void _start(void){syscall3(1,probe(),0,0);}
