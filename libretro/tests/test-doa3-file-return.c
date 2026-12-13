#include "test-doa3-file-memory.c"
#include "xemu-doa3-file-return.h"
static NonmotionMemoryProof admission;static uint32_t originalS=0x900800;
static void entered(void){memory_setup(originalS);assert(nonmotion_terminal_memory(&tracker,U,&expected,&fmv,originalS,&admission));ram[M+1]=3;ram[M+2]=ram[M+3]=0;put(M+0x34,expected.bytes);put(B+0xc,expected.bytes);tracker.cpu.epoch=2;}
static void return_denied(void){NonmotionReturnStack p,old;memset(&p,0xa5,sizeof(p));old=p;assert(!nonmotion_return_stack(&tracker,&admission,originalS,&p));assert(!memcmp(&p,&old,sizeof(p)));checks++;}
int main(void){ram=calloc(1,0xc10000);assert(ram);NonmotionReturnStack p;
 entered();assert(nonmotion_return_stack(&tracker,&admission,originalS,&p));assert(p.epoch==2&&p.thread==admission.thread);checks++;
 const NonmotionCandidateExpected bins[]={{292,0x81d40000,77824,58552320},{612,0x81d40000,75776,139171840}};
 for(unsigned i=0;i<2;i++){
  memory_setup_for(originalS,bins[i]);assert(nonmotion_terminal_memory(&tracker,U,&expected,&fmv,originalS,&admission));
  ram[M+1]=3;ram[M+2]=ram[M+3]=0;put(M+0x34,expected.bytes);put(B+0xc,expected.bytes);tracker.cpu.epoch=2;
  assert(nonmotion_return_stack(&tracker,&admission,originalS,&p));checks++;
 }
 entered();put(0xa0011c,admission.base);put(0xa00120,admission.limit);put(0x35c04,0xa00100);return_denied();
 entered();put(0xa0001c,originalS+25);return_denied();
 entered();put(0xa00020,originalS-89);return_denied();
 entered();change_thread=true;thread_reads=0;return_denied();
 entered();ram[0x1a120]^=1;return_denied();
 entered();put(0x10484,0xa121);return_denied();
 entered();fail=0xa00020;return_denied();
 entered();readonly_ram=true;return_denied();
 /* New current mapping is ordinary RAM but differs from entry restorebytes. */
 entered();put(0xf000+2*4,0xe003);for(unsigned j=0;j<1024;j++)put(0xe000+j*4,0x800000+j*4096+3);put(0xe000+256*4,0x500003);return_denied();
 /* Forged saved receipt cannot authorize a different original frame. */
 entered();for(unsigned i=0;i<admission.count;i++)if(admission.segments[i].owner==8)admission.segments[i].va+=4;return_denied();
 /* PT and source aliases must fail even with a matching numeric receipt. */
 for(unsigned k=0;k<2;k++){
  originalS=k?0x900568:0x900800;entered();put(0xf000+2*4,0xe003);for(unsigned j=0;j<1024;j++)put(0xe000+j*4,0x800000+j*4096+3);uint32_t page=k?0x16c000:0xe000;put(0xe000+256*4,page+3);
  for(unsigned i=0;i<admission.count;i++)if(admission.segments[i].owner==8)admission.segments[i].pa=page+(admission.segments[i].va&4095);
  return_denied();
 }
 free(ram);printf("fresh return-stack guards PASS %u\n",checks);return 0;}
