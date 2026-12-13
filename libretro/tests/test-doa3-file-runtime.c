/* Actual production adapter functions are inserted by the driver. Memory/
 * transport/VM exits are controlled seams; guard arithmetic is not mirrored. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <setjmp.h>
#define G_NORETURN _Noreturn
#define CPU_NB_REGS 8
typedef uint32_t target_ulong;
typedef struct {uint32_t selector,base,limit,flags;}SegmentCache;
typedef struct {target_ulong regs[8],eip,dr[8],cr[5];SegmentCache segs[6],ldt,tr,gdt,idt;uint32_t hflags,hflags2;uint64_t efer;}CPUX86State;
typedef struct {CPUX86State env;unsigned singlestep_enabled,cflags_next_tb,interrupt_request;int exception_index;}CPUState;
#define X86_CPU(c) (c)
#define R_ESP 4
#define R_EDI 7
#define R_CS 1
#define R_DS 3
#define R_ES 0
#define DF_MASK 0x400u
#define TF_MASK 0x100u
#define RF_MASK 0x10000u
#define VM_MASK 0x20000u
#define NT_MASK 0x4000u
#define CC_C 1u
#define CC_P 4u
#define CC_A 16u
#define CC_Z 64u
#define CC_S 128u
#define CC_O 2048u
#define HF_TS_MASK 0x10u
#define HF_EM_MASK 0x20u
#define HF_MP_MASK 0x40u
#define HF_FPU_PC_MASK 0x300000u
#define HF_INHIBIT_IRQ_MASK 8u
#define CR0_TS_MASK 8u
#define CR0_EM_MASK 4u
#define CR0_MP_MASK 2u
#define RUN_STATE_INTERNAL_ERROR 1
static struct{uint32_t ram_size;}machine;
static void*qdev_get_machine(void){return &machine;}
#define MACHINE(x) ((void)(x),&machine)
static CPUState cpu;static CPUState*current_cpu;static bool bql,self;
static bool bql_locked(void){return bql;}
static bool qemu_cpu_is_self(CPUState*c){return self&&c==&cpu;}
static bool doa3_fast_io,kernel_ok,mm_ok,pending[5];static struct{bool collect;}protected;
static bool xemu_doa3_kernel_ready(void){return kernel_ok;}
static bool doa3_mm_context(CPUX86State*e){(void)e;return mm_ok;}
static bool xemu_doa3_ready_motion_pending(void){return pending[0];}
static bool xemu_doa3_retain_pending(void){return pending[1];}
static bool xemu_doa3_motion_pending(void){return pending[2];}
static bool xemu_doa3_motion_native_pending(void){return pending[3];}
static bool xemu_doa3_expansion_pending(void){return pending[4];}
static uint32_t flags;
static uint32_t cpu_compute_eflags(CPUX86State*e){(void)e;return flags;}
static void cpu_load_eflags(CPUX86State*e,uint32_t v,uint32_t mask){(void)e;flags=(flags&~mask)|(v&mask);}
static jmp_buf escaped;static unsigned bads,stores,cancel_at,cancel_proof,proof_calls,return_calls,initial_calls,change_at;static uint32_t change_flags;
static void vm_stop(int state){assert(state==RUN_STATE_INTERNAL_ERROR);bads++;}
static G_NORETURN void cpu_loop_exit_noexc(CPUState*c){(void)c;longjmp(escaped,bads?2:1);}
static unsigned retro_atomic_load_acquire_int(unsigned*p){return *p;}
static void stl_le_p(uint8_t*p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(i*8));}
static uint32_t doa3_ready_u32(const uint8_t*p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
typedef struct {int unused;}NonmotionMemoryProof;
typedef struct {uint8_t raw[768];}NmTerminalMetadata;
typedef struct {uint32_t bytes;}NonmotionCandidateExpected;
typedef struct {int unused;}NonmotionObjectChain;
typedef struct {bool failed;}Doa3ReadyMapTracker;
typedef struct {Doa3ReadyMapTracker tracker;}Doa3ReadyMemory;
typedef struct {int unused;}NonmotionReturnStack;
static uint64_t file_epoch;static uint8_t file_flights[2];
/* ACTUAL TYPES */
/* ACTUAL PROTOTYPES */
static uint32_t fake_thread,token[2];static bool entry_ok,return_ok,proof_ok,initial_ok;static uint8_t stack_bytes[8];
static bool read_guest(CPUX86State*e,uint32_t a,void*out,unsigned n){(void)e;(void)a;uint8_t b[8];stl_le_p(b,token[0]);stl_le_p(b+4,token[1]);assert(n<=8);memcpy(out,b,n);return true;}
static bool ready_memory_init(Doa3ReadyMemory*m,CPUState*c,uint64_t epoch){(void)c;(void)epoch;memset(m,0,sizeof(*m));return true;}
static void ready_memory_close(Doa3ReadyMemory*m){(void)m;}
static bool nmm_word(Doa3ReadyMapTracker*t,uint32_t a,uint32_t*v){(void)t;(void)a;*v=fake_thread;return true;}
static bool file_entry_proof(CPUState*c,const Doa3FileSaved*s,enum Doa3FileContextMode mode){proof_calls++;if(cancel_proof)xemu_doa3_file_cancel();return entry_ok&&file_context_mode(c,s,mode);}
static bool file_entry(CPUState*c,const Doa3FileSaved*s){return file_entry_proof(c,s,FILE_CONTEXT_STRICT);}
static bool file_initial(CPUState*c,Doa3FileSaved*s){(void)c;initial_calls++;*s=file_call.saved;return initial_ok;}
static bool bin_ok=true;static unsigned bin_calls;
/* Explicit proof seam; extracted actual file_return must invoke it. */
static bool file_bin_memory(Doa3ReadyMapTracker*t,const Doa3FileSaved*s,NonmotionMemoryProof*p,bool append){(void)t;(void)s;(void)p;assert(!append);bin_calls++;return bin_ok;}
static bool file_maps_match(Doa3ReadyMapTracker*t,const NonmotionMemoryProof*p){(void)t;(void)p;return proof_ok;}
static bool file_sources_hash(Doa3ReadyMapTracker*t){(void)t;return proof_ok;}
static bool file_frame(Doa3ReadyMapTracker*t,uint32_t S){(void)t;(void)S;return proof_ok;}
static bool nonmotion_return_stack(Doa3ReadyMapTracker*t,const NonmotionMemoryProof*p,uint32_t S,NonmotionReturnStack*out){(void)t;(void)p;(void)S;(void)out;if(cancel_proof)xemu_doa3_file_cancel();return proof_ok;}
static bool nm_terminal_capture(bool(*r)(void*,uint32_t,void*,unsigned),void*o,const NonmotionObjectChain*c,NmTerminalMetadata*out){(void)r;(void)o;(void)c;*out=file_call.saved.before;return return_ok;}
static bool doa3_ready_map_virtual(void*o,uint32_t a,void*p,unsigned n){(void)o;(void)a;(void)p;(void)n;return proof_ok;}
static bool nm_terminal_post_matches(const NmTerminalMetadata*a,const NmTerminalMetadata*b,uint32_t bytes){(void)a;(void)b;(void)bytes;return_calls++;return return_ok;}
static bool doa3_ready_map_translate(Doa3ReadyMapTracker*t,uint32_t va,bool write,uint32_t*pa){(void)t;(void)write;*pa=va;return true;}
typedef int MemTxResult;
#define MEMTX_OK 0
#define MEMTXATTRS_UNSPECIFIED 0
static int address_space_memory;
static MemTxResult address_space_write(void*as,uint32_t pa,int attr,const void*data,unsigned n){(void)as;(void)attr;assert(n==1);uint32_t offset=pa-(file_call.saved.S-8);assert(offset<8);stores++;if(stores==cancel_at)xemu_doa3_file_cancel();if(stores==change_at)flags=change_flags;stack_bytes[offset]=*(const uint8_t*)data;return MEMTX_OK;}
/* ACTUAL FUNCTIONS */
static void reset(void){
 bin_ok=true;bin_calls=0;
 memset(&cpu,0,sizeof(cpu));memset(&file_call,0,sizeof(file_call));memset(pending,0,sizeof(pending));memset(stack_bytes,0x55,8);
 bql=self=doa3_fast_io=kernel_ok=mm_ok=entry_ok=return_ok=proof_ok=true;initial_ok=false;current_cpu=&cpu;machine.ram_size=0x8000000;protected.collect=false;
 flags=0x202|CC_C|CC_Z;file_epoch=9;file_call.phase=DOA3_FILE_ENTRY;file_call.serial=7;
 cpu.env.segs[R_DS].limit=cpu.env.segs[R_ES].limit=UINT32_MAX;cpu.env.regs[R_ESP]=0xd0001000;
 for(unsigned i=0;i<8;i++){if(i!=R_ESP)cpu.env.regs[i]=100+i;}cpu.env.regs[R_EDI]=0;
 file_snapshot(&cpu,&file_call.saved);file_call.saved.serial=7;file_call.saved.flight=1;file_call.saved.M=0xc05ac0;file_call.saved.thread=0xd0019558;file_call.saved.expected.bytes=8192;
 fake_thread=file_call.saved.thread;for(unsigned i=0;i<8;i++){file_call.saved.stack_pa[i]=file_call.saved.S-8+i;file_call.saved.stack_old[i]=(uint8_t)(20+i);}
 cpu.env.eip=0x16bb00;cpu.env.regs[R_ESP]-=8;token[0]=0x169bd4;token[1]=file_call.saved.M;cpu.cflags_next_tb=UINT32_MAX;cpu.exception_index=-1;
 bads=stores=cancel_at=cancel_proof=proof_calls=return_calls=initial_calls=change_at=0;
}
static void running(void){reset();file_call.phase=DOA3_FILE_RUNNING;cpu.env.eip=0x169bd4;cpu.env.regs[R_ESP]=file_call.saved.S-4;token[0]=file_call.saved.M;}
static int invoke(uint32_t pc){int r=setjmp(escaped);if(!r)file_hook(&cpu,pc);return r;}
int main(void){unsigned checks=0;
 running();bin_ok=false;assert(invoke(0x169bd4)==2&&bads==1&&bin_calls==1&&!stores);checks++;
 running();assert(invoke(0x169bd4)==1&&!bads&&bin_calls==1&&stores==8);checks++;

 reset();file_hook(&cpu,0x16bb00);assert(file_call.phase==DOA3_FILE_RUNNING&&!stores&&!bads);checks++;
 reset();flags|=RF_MASK;uint32_t wanted=flags;assert(invoke(0x16bb00));assert(!bads&&stores==8&&file_call.phase==DOA3_FILE_CONSUMED&&file_call.completed_flight==1&&flags==wanted&&cpu.env.eip==0x169bd4&&cpu.env.regs[R_ESP]==file_call.saved.S);assert(!memcmp(stack_bytes,file_call.saved.stack_old,8));checks++;
 for(unsigned rf=0;rf<2;rf++){running();uint32_t saved=file_call.saved.flags;flags=0x202|CC_O|(rf?RF_MASK:0);cpu.env.regs[0]=999;cpu.env.cr[0]|=CR0_TS_MASK;uint32_t cr0=cpu.env.cr[0];assert(invoke(0x169bd4));assert(!bads&&stores==8&&return_calls==1&&flags==((saved&~RF_MASK)|(rf?RF_MASK:0))&&cpu.env.regs[0]==100&&cpu.env.cr[0]==cr0);checks++;}
 /* RF decline is EXACT: arithmetic or any other flag delta is not decline. */
 const uint32_t forbidden[]={CC_C,0x200,0x3000,0x40000,TF_MASK,DF_MASK,VM_MASK,NT_MASK};
 for(unsigned i=0;i<sizeof(forbidden)/sizeof(*forbidden);i++){reset();flags=(file_call.saved.flags^forbidden[i])|RF_MASK;assert(!file_rf_decline_context(&cpu,&file_call.saved));if(forbidden[i]!=CC_C)assert(!file_context_mode(&cpu,&file_call.saved,FILE_CONTEXT_POST_RETURN));checks++;}
 for(unsigned i=0;i<2;i++){reset();cpu.env.dr[7]=i?0x2000:1;assert(!file_admission_scope(&cpu));assert(!file_context_mode(&cpu,&file_call.saved,FILE_CONTEXT_POST_RETURN));checks++;}
 reset();flags|=RF_MASK;assert(!file_admission_scope(&cpu));checks++;
 reset();flags|=RF_MASK;fake_thread++;file_hook(&cpu,0x16bb00);assert(file_call.phase==DOA3_FILE_ENTRY&&!stores&&!proof_calls&&!bads);checks++;
 reset();token[1]++;assert(invoke(0x16bb00));assert(bads&&!stores);checks++;
 for(unsigned k=1;k<=8;k++){reset();flags|=RF_MASK;cancel_at=k;assert(invoke(0x16bb00));assert(!bads&&stores==k&&file_call.phase==DOA3_FILE_IDLE&&cpu.env.eip==0x16bb00);checks++;}
 reset();flags|=RF_MASK;cancel_proof=1;assert(invoke(0x16bb00));assert(!stores&&!bads&&file_call.phase==DOA3_FILE_IDLE);checks++;
 running();change_at=8;change_flags=flags|RF_MASK;assert(invoke(0x169bd4));assert(!bads&&(flags&RF_MASK)&&stores==8);checks++;
 running();change_at=8;change_flags=flags|TF_MASK;assert(invoke(0x169bd4));assert(bads&&cpu.env.eip==0x169bd4);checks++;
 reset();self=false;file_hook(&cpu,0x16bb00);assert(!stores&&file_call.phase==DOA3_FILE_ENTRY);checks++;
 reset();cpu.singlestep_enabled=1;assert(!file_admission_scope(&cpu)&&!file_context_mode(&cpu,&file_call.saved,FILE_CONTEXT_POST_RETURN));checks++;
 reset();flags|=RF_MASK;entry_ok=false;assert(invoke(0x16bb00)==2);assert(bads&&!stores);checks++;
 running();return_ok=false;assert(invoke(0x169bd4)==2);assert(bads&&!stores);checks++;
 running();proof_ok=false;assert(invoke(0x169bd4)==2);assert(bads&&!stores);checks++;
 running();cpu.interrupt_request=0x40;flags|=RF_MASK;assert(invoke(0x169bd4));assert(!bads&&cpu.interrupt_request==0x40&&(flags&RF_MASK));checks++;
 printf("actual native adapter RF/cancellation/context controls PASS %u\n",checks);return 0;}
