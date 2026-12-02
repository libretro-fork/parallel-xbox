/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Appended to the production stride fixture by the runner, reusing its types. */
#undef CHECK
#define CHECK(x) do { if(!(x)) {fprintf(stderr,"DMA fragment line %u: %s\n",__LINE__,#x);exit(1);}checks++; }while(0)
static unsigned width_for(unsigned format) {return format==0?1:format==1?2:4;}
typedef uint64_t hwaddr;
#define TARGET_PAGE_SIZE 4096
#define DPRINTF(...) ((void)0)
typedef struct {uint8_t *ram_ptr;void *ram;} MCPXAPUState;
static uint8_t guest[0x8000],guest_gold[0x8000];
static bool ownership_is_worker,ownership_gp_dma_guard;
static unsigned dirty_pages,read_guards,write_guards;
static int address_space_memory;
static uint32_t ldl_le_p(const void *p) {uint32_t v;memcpy(&v,p,4);return v;}
static uint32_t ldl_le_phys(void *space,hwaddr addr)
{CHECK(space==&address_space_memory && addr+4<=sizeof(guest));return ldl_le_p(guest+addr);}
static uint64_t memory_region_size(void *ram) {CHECK(ram==guest);return sizeof(guest);}
static uint64_t memory_region_get_ram_addr(void *ram) {CHECK(ram==guest);return 0x100000;}
static void memory_region_set_stream_dirty(void *ram,hwaddr addr,size_t bytes)
{CHECK(ram==guest && addr+bytes<=sizeof(guest));dirty_pages++;}
static void lr_dsp_ownership_ram(hwaddr addr,size_t bytes)
{CHECK(addr>=0x100000 && addr+bytes<=0x100000+sizeof(guest));write_guards++;}
static void lr_dsp_ownership_read(hwaddr addr,size_t bytes)
{CHECK(addr>=0x100000 && addr+bytes<=0x100000+sizeof(guest));read_guards++;}
/* PRODUCTION SGE WALK */
static void pack_reference(unsigned format,const uint32_t *words,uint8_t *out)
{
 uint32_t v=words[0];
 if(format==0) {out[0]=reference_byte(v);return;}
 if(format==1) {out[0]=(v/256)%256;out[1]=(v/65536)%256;return;}
 if(format==2) {out[0]=0;for(unsigned b=0;b<3;b++)out[b+1]=(v>>(8*b))%256;return;}
 if(format==3) {out[0]=(v/65536)%256;v=words[1];for(unsigned b=0;b<3;b++)out[b+1]=(v>>(8*b))%256;return;}
 for(unsigned b=0;b<4;b++)out[b]=(v>>(8*b))%256;
}
static void unpack_reference(unsigned format,const uint8_t *in,uint32_t *words)
{
 if(format==0) {words[0]=(in[0]^128)*65536u;return;}
 if(format==1) {words[0]=in[0]*256u+in[1]*65536u;return;}
 unsigned first=format==6?0:1;
 uint32_t value=in[first]+in[first+1]*256u+in[first+2]*65536u;
 if(format==3) {words[0]=in[0]*65536u;words[1]=value;}
 else words[0]=value;
}
static dsp_dma_run_func converter(unsigned format,bool sequential)
{
 if(format==2)return dma_msb_run;
 if(format==3)return dma_pair_run;
 if(format==0 || !sequential)return dma_strided_run;
 return dma_run;
}
static void sge_lends(unsigned format,bool output,unsigned tail,bool worker)
{
 unsigned width=width_for(format),items=8/width;
 uint32_t words[32],expected[32];uint8_t payload[8];
 for(unsigned i=0;i<32;i++)words[i]=expected[i]=0xa5123456u+i*0x10307;
 for(unsigned i=0;i<8;i++)payload[i]=(i*19+37)%256;
 memset(guest,0xa5,sizeof(guest));uint32_t pages[]={0x3000,0,0x1000,0};
 memcpy(guest+0x100,pages,sizeof(pages));
 unsigned logical=4096-tail;
 for(unsigned i=0;i<8;i++)guest[i<tail?0x3000+logical+i:0x1000+i-tail]=payload[i];
 memcpy(guest_gold,guest,sizeof(guest));
 for(unsigned i=0;i<items;i++) {
  if(output)pack_reference(format,words+i*(format==3?2:1),payload+i*width);
  else unpack_reference(format,payload+i*width,expected+i*(format==3?2:1));
 }
 if(output)for(unsigned i=0;i<8;i++)guest_gold[i<tail?0x3000+logical+i:0x1000+i-tail]=payload[i];
 DmaTransfer t={.mem=words,.borrow_words=32,.item_size=width,.item_mask=0xffffff,
  .step=1,.to_host=output,.convert=converter(format,true)};
 MCPXAPUState state={.ram_ptr=guest,.ram=guest};
 ownership_is_worker=worker;ownership_gp_dma_guard=true;dirty_pages=read_guards=write_guards=0;
 scatter_gather_walk(&state,0x100,1,logical,8,output,width==1?t.convert:dma_fragment_run,&t);
 CHECK(!t.fragment_used && t.n==items && dirty_pages==(output?2u:0u));
 CHECK(read_guards==(!worker&&!output?2u:0u) && write_guards==(!worker&&output?2u:0u));
 CHECK(!memcmp(words,expected,sizeof(words)) && !memcmp(guest,guest_gold,sizeof(guest)));
 cases++;
}
static void recycled_lends(unsigned format,bool output,unsigned partition,unsigned total)
{
 unsigned width=width_for(format),items=total/width;
 uint32_t words[32],expected[32];uint8_t input[16],gold[16],result[16],lend[16];
 for(unsigned i=0;i<32;i++)words[i]=expected[i]=0xa5123456u+i*0x10307;
 for(unsigned i=0;i<16;i++)input[i]=gold[i]=(i*19+37)%256;
 for(unsigned i=0;i<items;i++) {
  unsigned index=i*(format==3?2:1);
  if(output)pack_reference(format,words+index,gold+i*width);
  else unpack_reference(format,input+i*width,expected+index);
 }
 DmaTransfer t={.mem=words,.addr=0,.flat_addr=0,.borrow_base=0,.borrow_words=32,
  .step=1,.item_size=width,.item_mask=0xffffff,.to_host=output,.convert=converter(format,true)};
 dsp_dma_run_func run=width==1?t.convert:dma_fragment_run;
 unsigned start=0;
 run(&t,NULL,0);
 for(unsigned end=1;end<=total;end++)if(end==total || (partition&(1u<<(end-1)))) {
  unsigned bytes=end-start;memset(lend,0xa5,sizeof(lend));
  if(!output)memcpy(lend,input+start,bytes);
  run(&t,lend,bytes);
  if(output)memcpy(result+start,lend,bytes);
  CHECK(t.n==(output?(end+width-1)/width:end/width));
  unsigned n=t.n,phase=t.fragment_used;run(&t,NULL,0);CHECK(t.n==n && t.fragment_used==phase);
  /* Every next lend reuses this storage, poisoning the expired bytes. */
  memset(lend,0xec,sizeof(lend));start=end;
 }
 CHECK(!t.fragment_used && t.n==items);
 CHECK(!memcmp(words,expected,sizeof(words)));
 if(output)CHECK(!memcmp(result,gold,total));
 cases++;
}
static void final_ram_lend(unsigned format,bool output,bool worker)
{
 unsigned width=width_for(format),items=8/width;
 uint32_t words[32],expected[32];uint8_t payload[8];
 for(unsigned i=0;i<32;i++)words[i]=expected[i]=0xa5123456u+i*0x10307;
 for(unsigned i=0;i<8;i++)payload[i]=(i*19+37)%256;
 memset(guest,0xa5,sizeof(guest));uint32_t page=0x7000;
 memcpy(guest+0x100,&page,4);memcpy(guest+sizeof(guest)-8,payload,8);
 memcpy(guest_gold,guest,sizeof(guest));
 for(unsigned i=0;i<items;i++) {
  if(output)pack_reference(format,words+i*(format==3?2:1),payload+i*width);
  else unpack_reference(format,payload+i*width,expected+i*(format==3?2:1));
 }
 if(output)memcpy(guest_gold+sizeof(guest_gold)-8,payload,8);
 DmaTransfer t={.mem=words,.borrow_words=32,.item_size=width,.item_mask=0xffffff,
  .step=1,.to_host=output,.convert=converter(format,true)};
 MCPXAPUState state={.ram_ptr=guest,.ram=guest};
 ownership_is_worker=worker;ownership_gp_dma_guard=true;dirty_pages=read_guards=write_guards=0;
 scatter_gather_walk(&state,0x100,0,4096-8,8,output,width==1?t.convert:dma_fragment_run,&t);
 CHECK(!t.fragment_used && t.n==items && dirty_pages==(output?1u:0u));
 CHECK(read_guards==(!worker&&!output?1u:0u) && write_guards==(!worker&&output?1u:0u));
 CHECK(!memcmp(words,expected,sizeof(words)) && !memcmp(guest,guest_gold,sizeof(guest)));
 cases++;
}
static void alias_lends(unsigned format,bool output,int step,unsigned offset)
{
 unsigned width=width_for(format);uint32_t actual[64],expected[64];
 for(unsigned i=0;i<64;i++)actual[i]=expected[i]=0xa5123456u+i*0x10307;
 uint8_t *host=(uint8_t *)(actual+14)+offset,*gold=(uint8_t *)(expected+14)+offset;
 uint8_t sample[4];
 for(unsigned byte=0;byte<16;byte++) {
  unsigned item=byte/width,phase=byte%width;
  unsigned index=16+item*step*(format==3?2:1);
  if(output) {
   if(!phase)pack_reference(format,expected+index,sample);
   gold[byte]=sample[phase];
  } else {
   sample[phase]=gold[byte];
   if(phase+1==width)unpack_reference(format,sample,expected+index);
  }
 }
 DmaTransfer t={.mem=actual,.flat_addr=16,.borrow_base=0,.borrow_words=64,.step=step,
  .item_size=width,.item_mask=0xffffff,.to_host=output,.convert=converter(format,false)};
 dsp_dma_run_func run=width==1?t.convert:dma_fragment_run;
 run(&t,host,1);run(&t,host+1,6);run(&t,host+7,9);
 CHECK(!t.fragment_used && t.n==16/width);
 CHECK(!memcmp(actual,expected,sizeof(actual)));cases++;
}
static void invalid_host(void *user,uint8_t *host,size_t bytes)
{(void)user;(void)host;(void)bytes;CHECK(!"invalid RAM reached consumer");}
int main(int argc,char **argv)
{
 (void)argv;
 if(argc>1) {
  memset(guest,0,sizeof(guest));uint32_t page=sizeof(guest);
  memcpy(guest+0x100,&page,4);MCPXAPUState state={.ram_ptr=guest,.ram=guest};
  scatter_gather_walk(&state,0x100,0,0,4,argc>2,invalid_host,NULL);
  return 0;
 }
 static const unsigned formats[]={0,1,2,3,6};
 for(unsigned f=0;f<5;f++)for(unsigned output=0;output<2;output++) {
  for(unsigned tail=1;tail<=3;tail++)for(unsigned worker=0;worker<2;worker++)sge_lends(formats[f],output,tail,worker);
  for(unsigned worker=0;worker<2;worker++)final_ram_lend(formats[f],output,worker);
  for(unsigned split=0;split<128;split++)recycled_lends(formats[f],output,split,8);
  const unsigned partitions[]={0,1,2,4,0x4000,0x3fff,0x5555,0x7fff,0x4041};
  for(unsigned i=0;i<sizeof(partitions)/sizeof(*partitions);i++)recycled_lends(formats[f],output,partitions[i],16);
  for(int step=-1;step<=2;step++)for(unsigned offset=0;offset<12;offset++)alias_lends(formats[f],output,step,offset);
 }
 printf("DSP DMA fragments: %u recycled/partition/alias schedules, %u bounds/cursor/lifetime checks PASS\n",cases,checks);
 return 0;
}
