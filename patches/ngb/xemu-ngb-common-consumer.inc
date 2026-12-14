/* SPDX-License-Identifier: GPL-2.0-or-later */
/* DB9974 remains the native file-partition boundary. After common motion moves
 * to its own upper allocation, only the original animation-table consumer
 * needs that allocation's base. Bind this one loaded EAX value to the complete
 * native resource, without rewriting the partition global or any payload.
 * Proof readers and normalized graph words are call-local; no borrowed view or
 * metadata/asset cache survives a callback, load, or retirement. */
typedef struct NgbConsumerGraph { CPUState *cpu; uint32_t base; } NgbConsumerGraph;
typedef struct NgbConsumerCpu {
 target_ulong regs[CPU_NB_REGS],eip,eflags,cc_dst,cc_src,cc_src2,cr[5];
 uint32_t cc_op,hflags,hflags2;int32_t df;SegmentCache segs[6];
} NgbConsumerCpu;
static NgbConsumerCpu ngb_consumer_cpu(CPUX86State *e)
{
 NgbConsumerCpu s={0};memcpy(s.regs,e->regs,sizeof(s.regs));
 s.eip=e->eip;s.eflags=e->eflags;s.cc_dst=e->cc_dst;s.cc_src=e->cc_src;s.cc_src2=e->cc_src2;
 s.cc_op=e->cc_op;s.df=e->df;s.hflags=e->hflags;s.hflags2=e->hflags2;
 memcpy(s.cr,e->cr,sizeof(s.cr));memcpy(s.segs,e->segs,sizeof(s.segs));return s;
}
static bool ngb_consumer_offset(void *opaque,uint32_t offset,uint32_t *out)
{
 NgbConsumerGraph *g=opaque;uint8_t b[4];
 if(!g||!out||(offset&3)||offset>NGB_COMMON_FILE_BYTES-4||g->base>UINT32_MAX-NGB_COMMON_FILE_BYTES)return false;
 if(!guest_ram(g->cpu,g->base+offset,b,4,false))return false;
 uint32_t v=ldl_le_p(b);
 if(v&&(v<g->base||v>=g->base+NGB_COMMON_FILE_BYTES))return false;
 *out=v?v-g->base:0;return true;
}
static unsigned ngb_consumer_record(CPUState *cpu,uint32_t lo,uint8_t record[32])
{
 unsigned found=0;
 for(unsigned i=0;i<255;i++) {
  uint8_t r[32];if(!guest_ram(cpu,0xdb33e0+i*32,r,sizeof(r),false))return 0;
  uint32_t start=ldl_le_p(r),finish=ldl_le_p(r+4);
  if(!r[26])continue;
  if(lduw_le_p(r+20)!=77&&start<0x84000000&&finish<=0x84000000)continue;
  if(found||start!=lo||finish!=lo+0xa6800||r[28]||lduw_le_p(r+16)!=65535||lduw_le_p(r+18)!=65535||lduw_le_p(r+20)!=77)return 0;
  found=i+1;memcpy(record,r,32);
 }
 return found;
}
static bool ngb_ram_common_consumer(CPUState *cpu,uint64_t pc)
{
 if(pc!=0x18ea10||!ngb_ram_reduced)return false;
 CPUX86State *e=&X86_CPU(cpu)->env;
 uint64_t generation=xemu_ngb_retire_generation(),foreign=xemu_doa3_retire_generation();
 uint32_t p,n,lo,hi,bank,end;uint8_t source[26],record[32];unsigned found=0;
 NgbConsumerCpu before=ngb_consumer_cpu(e);BlockBackend *disc=ngb_ram_disc;
 static const uint8_t expected[]={0x66,0x81,0xfe,0x40,0x1f,0x7d,0x13,0xa1,0x74,0x99,0xdb,0x00,0x81,0xee,0xa0,0x0f,0x00,0x00,0x0f,0xbf,0xd6,0x8b,0x04,0x90,0x5e,0xc3};
 bool ok=cpu==first_cpu&&current_cpu==cpu&&bql_locked()&&ngb_mm_context(e)&&e->eip==pc&&disc&&ngb_ram_media&&
  ngb_ram_move_seen&&xemu_ngb_expansion_reservation(&p,&n)&&n==NGB_COMMON_ROLE_BYTES&&
  (int16_t)e->regs[R_ESI]>=4000&&(int16_t)e->regs[R_ESI]<8000&&
  guest_ram(cpu,0x18ea04,source,sizeof(expected),false)&&!memcmp(source,expected,sizeof(expected))&&
  ngb_ram_move_bounds(cpu,&lo,&hi,&bank,&end)&&e->regs[R_EAX]==bank+0x36b000;
 if(ok)found=ngb_consumer_record(cpu,lo,record);
 if(ok&&found) {
  NgbConsumerGraph graph={cpu,lo};
  ok=ngb_common_source_pointers(ngb_consumer_offset,&graph);
 } else ok=false;
 uint32_t final_p=0,final_n=0,final_lo,final_hi,final_bank,final_end;
 uint8_t final_record[32],final_source[sizeof(expected)],native_root[4];
 ok=ok&&ngb_ram_move_bounds(cpu,&final_lo,&final_hi,&final_bank,&final_end)&&
  final_lo==lo&&final_hi==hi&&final_bank==bank&&final_end==end&&
  ngb_consumer_record(cpu,lo,final_record)==found&&!memcmp(final_record,record,sizeof(record))&&
  guest_ram(cpu,0x18ea04,final_source,sizeof(final_source),false)&&!memcmp(final_source,expected,sizeof(expected))&&
  guest_ram(cpu,0xdb9974,native_root,4,false)&&ldl_le_p(native_root)==bank+0x36b000&&
  ngb_ram_disc==disc&&ngb_ram_media;
 NgbConsumerCpu after=ngb_consumer_cpu(e);
 ok=ok&&generation==xemu_ngb_retire_generation()&&foreign==xemu_doa3_retire_generation()&&
  ngb_ram_reduced&&ngb_ram_move_seen&&ngb_mm_context(e)&&cpu==first_cpu&&current_cpu==cpu&&bql_locked()&&
  xemu_ngb_expansion_reservation(&final_p,&final_n)&&final_p==p&&final_n==n&&
  !memcmp(&before,&after,sizeof(before));
 if(!ok){ngb_ram_bank_stop(cpu,"common-consumer-binding");return true;}
 /* The ordinary R/W-globals helper invalidates TCG's cached registers. No
  * TB restart: the original SUB/MOVSX/load execute and are charged once. */
 e->regs[R_EAX]=lo;
 return true;
}
