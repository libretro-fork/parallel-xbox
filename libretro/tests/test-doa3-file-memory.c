#include "test-doa3-file-conditions.c"
#include "xemu-doa3-file-memory.h"
static unsigned thread_reads;static bool change_thread,readonly_ram;
static bool physical(void*o,uint32_t a,void*out,unsigned n){if(a==0x35c04&&++thread_reads==2&&change_thread)put(a,0xa00100);return read_va(o,a,out,n);}
static bool resolve(void*o,uint32_t a,unsigned n,bool write,uintptr_t*h){(void)o;if((uint64_t)a+n>0xc10000||(write&&readonly_ram))return false;*h=(uintptr_t)ram+a;return true;}
static Doa3ReadyMapTracker tracker;
static void memory_setup_for(uint32_t S,NonmotionCandidateExpected profile){
 expected=profile;terminal_setup();thread_reads=0;change_thread=false;readonly_ram=false;
 for(unsigned i=0;i<sizeof(nmm_kernel)/sizeof(*nmm_kernel);i++)for(unsigned j=0;j<nmm_kernel[i].bytes;j++){uint32_t a=nmm_kernel[i].address+j;ram[a&0x7fffffff]=(uint8_t)(a*17+29);}
 put(0x10000,0x5a4d);put(0x1003c,0x100);put(0x10100,0x4550);put(0x10134,0x80010000);put(0x10178,0x2c0);put(0x102d0,1);put(0x102d4,366);put(0x102dc,0x2e8);put(0x10484,0xa120);
 put(0x35c04,0xa00000);put(0xa0001c,S+24);put(0xa00020,S-88);
 for(unsigned i=0;i<4;i++)put(0xf000+i*4,i*0x400000+0x83);
 put(0xf000+512*4,0x83);put(0xf000+(0x81c00000u>>22)*4,0x400083);
 Doa3ReadyMapCPU cpu={0x80010001,0xf000,16,0,0,0,32,0x4000000,1};assert(doa3_ready_map_init(&tracker,&cpu,physical,resolve,NULL,(uintptr_t)ram));
}
static void memory_setup(uint32_t S){memory_setup_for(S,(NonmotionCandidateExpected){295,0x81d40000,8192,60473344});}
static void denied(uint32_t S){NonmotionMemoryProof p,old;memset(&p,0xa5,sizeof(p));old=p;assert(!nonmotion_terminal_memory(&tracker,U,&expected,&fmv,S,&p));assert(!memcmp(&p,&old,sizeof(p)));checks++;}
int main(void){ram=calloc(1,0xc10000);assert(ram);uint32_t S=0x900800;NonmotionMemoryProof p;
 memory_setup(S);assert(nonmotion_terminal_memory(&tracker,U,&expected,&fmv,S,&p));assert(p.limit==S-88&&p.base==S+24);checks++;
 const NonmotionCandidateExpected bins[]={{292,0x81d40000,77824,58552320},{612,0x81d40000,75776,139171840}};
 for(unsigned i=0;i<2;i++){memory_setup_for(S,bins[i]);assert(nonmotion_terminal_memory(&tracker,U,&expected,&fmv,S,&p));checks++;}
 memory_setup(S);put(0xa00020,S-87);denied(S);
 memory_setup(S);put(0xa0001c,S+23);denied(S);
 memory_setup(S);change_thread=true;denied(S);
 memory_setup(S);readonly_ram=true;denied(S);
 memory_setup(S);ram[0x1a120]^=1;denied(S);
 memory_setup(S);put(0x10484,0xa121);denied(S);
 memory_setup(S);fail=0xa0001c;denied(S);
 memory_setup(S);put(0xf000+2*4,0x400083);/*whole PDE remap also invalidates live object chain*/denied(S);
 S=0x900588;memory_setup(S);put(0xf000+2*4,0xc00083);/*stack lowPA d00530 outside ordinary bound*/denied(S);
 /* 4KB stack mapping to B page, exact physical bytes overlap B descriptor. */
 memory_setup(S);put(0xf000+2*4,0xe003);for(unsigned j=0;j<1024;j++)put(0xe000+j*4,0x800000+j*4096+3);put(0xe000+256*4,0xc09003);denied(S);
 /* Distinct pool-page aliases refuse conservatively, even disjoint bytes. */
 S=0x900858;memory_setup(S);put(0xf000+2*4,0xe003);for(unsigned j=0;j<1024;j++)put(0xe000+j*4,0x800000+j*4096+3);put(0xe000+256*4,0xc09003);denied(S);
 memory_setup(S);put(0xf000+2*4,0xe003);for(unsigned j=0;j<1024;j++)put(0xe000+j*4,0x800000+j*4096+3);put(0xe000+256*4,0xe003);/*stack write overlaps its own PT*/denied(S);
 S=0x900568;memory_setup(S);put(0xf000+2*4,0xe003);for(unsigned j=0;j<1024;j++)put(0xe000+j*4,0x800000+j*4096+3);put(0xe000+256*4,0x16c003);/*stack overlaps guarded source bytes*/denied(S);
 /* Payload mapping aliases mutable stack, without reading any payload. */
 S=0x900800;memory_setup(S);expected.dest=0x819007b0;put(U+0x24,expected.dest);put(M+0x24,expected.dest);put(F+4,expected.dest);put(B+0x1c,expected.dest);put(0xf000+(expected.dest>>22)*4,0x800083);denied(S);
 /* Inactive different U pool VA page aliases target B mutable page. */
 memory_setup(S);put(0xf000+3*4,0xe003);for(unsigned j=0;j<1024;j++)put(0xe000+j*4,0xc00000+j*4096+3);put(0xe000+8*4,0xc09003);denied(S);
 free(ram);printf("terminal memory guards PASS %u\n",checks);return 0;}
