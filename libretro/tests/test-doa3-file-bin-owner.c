/* Portable actual BINowner composition. Kernel/recipe transport seams come
 * ONLY from the existing motion-map fixture; owner PFN/maps and BIN code actual. */
#define main prior_motion_map_main_not_run
#include "COMPOSITION_FIXTURE"
#undef main
#include "xemu-doa3-file-bin-owner.h"
static unsigned bin_checks;static NonmotionMemoryProof pristine[2][4];
static uint32_t destination(unsigned bank){return get(0x4889bc+bank*28);}
static void prefix(Doa3ReadyMapTracker*t,NonmotionMemoryProof*p,unsigned bank,unsigned asset){
 assert(track(t));*p=pristine[asset==612][bank];
 assert(p->count==19);
}
static void test(unsigned bank,unsigned asset,bool expected){
 Doa3ReadyMapTracker t;NonmotionMemoryProof p,old;
 prefix(&t,&p,bank,asset);old=p;
 bool ok=doa3_file_bin_owner(&t,&layout,bank,asset,destination(bank),&p,true);
 assert(ok==expected);if(!ok)assert(!memcmp(&p,&old,sizeof(p)));else{
  assert(p.count==(asset==292?24u:25u));unsigned n=p.count;
  assert(doa3_file_bin_owner(&t,&layout,bank,asset,destination(bank),&p,false)&&p.count==n);
 }bin_checks++;
}
static void fail_proof(Doa3ReadyMapTracker*t,NonmotionMemoryProof*p,unsigned bank,unsigned asset,uint32_t dest,bool append){
 NonmotionMemoryProof old=*p;assert(!doa3_file_bin_owner(t,&layout,bank,asset,dest,p,append));assert(!memcmp(p,&old,sizeof(*p)));bin_checks++;
}
int main(void){
 ram=calloc(1,0x8000000);assert(ram);setup();
 for(unsigned a=0;a<2;a++)for(unsigned b=0;b<4;b++){Doa3ReadyMapTracker tr;assert(track(&tr));pristine[a][b].epoch=cpu.epoch;assert(nmm_range(&tr,&pristine[a][b],destination(b),a?75776:77824,11,false,false));}
 for(unsigned asseti=0;asseti<2;asseti++)for(unsigned bank=0;bank<4;bank++)test(bank,asseti?612:292,true);
 Doa3ReadyMapTracker t;NonmotionMemoryProof p;prefix(&t,&p,0,292);uint32_t bin=destination(0),first=bin-0x80000000;
 fail_proof(&t,&p,0,999,bin,true);fail_proof(&t,&p,4,292,bin,true);fail_proof(&t,&p,0,292,bin+4096,true);
 p.epoch++;fail_proof(&t,&p,0,292,bin,true);p.epoch--;
 kernel_ok=false;test(0,292,false);kernel_ok=true;recipe_ok=false;test(0,292,false);recipe_ok=true;recipe_count=1;test(0,292,false);recipe_count=0;
 /* Actual native allocation PFN physical/end/flags/interior/free controls. */
 for(unsigned k=0;k<0x298;k+=0x297){uint32_t a=0x3ff0000+((0x1000000>>12)+k)*4,v=get(a);
  const uint32_t masks[]={1,0x200,0x1000};for(unsigned j=0;j<3;j++){put(a,v^masks[j]);test(0,292,false);put(a,v);}put(a,0);test(0,292,false);put(a,v);
 }
 {uint32_t a=0x3ff0000+(0x1001)*4,v=get(a);put(a,v|0x200);test(0,292,false);put(a,v);}
 for(unsigned k=0;k<24;k++){deny=first+k*4096;test(0,292,false);deny=UINT32_MAX;badhost=first+k*4096;test(0,292,false);badhost=UINT32_MAX;}
 /* Every selected BIN page has actual ordinary4K RW/canonical mapping. */
 uint32_t pde=0xf000+((bin>>22)&1023)*4,prior=get(pde),table=0x200000;
 put(pde,table+3);uint32_t physbase=first&~0x3fffffu;
 for(unsigned k=0;k<1024;k++)put(table+k*4,physbase+k*4096+3);
 for(unsigned k=0;k<24;k++){uint32_t at=table+(((bin>>12)+k)&1023)*4,v=get(at);const uint32_t masks[]={1,2,0x1000};for(unsigned j=0;j<3;j++){put(at,v^masks[j]);test(0,292,false);put(at,v);}}
 test(0,292,true);
 put(pde,first+3);for(unsigned k=0;k<1024;k++)put(first+k*4,physbase+k*4096+3);allow_payload_transport=true;test(0,292,false);allow_payload_transport=false;put(pde,prior);
 /* Fresh source/read-only metadata/stack protection cannot alias BIN bytes. */
 for(unsigned owner=1;owner<=8;owner+=owner==1?1:6){prefix(&t,&p,0,292);assert(nmm_range(&t,&p,bin+0x10000,4,owner,false,owner==1));fail_proof(&t,&p,0,292,bin,true);}
 prefix(&t,&p,0,292);p.segments[0].write=true;fail_proof(&t,&p,0,292,bin,true);
 prefix(&t,&p,0,292);p.segments[0].source=true;fail_proof(&t,&p,0,292,bin,true);
 prefix(&t,&p,0,292);p.segments[0].pa+=4;fail_proof(&t,&p,0,292,bin,true);
 prefix(&t,&p,0,292);p.segments[0].va+=4;fail_proof(&t,&p,0,292,bin,true);
 prefix(&t,&p,0,292);p.segments[0].owner=2;fail_proof(&t,&p,0,292,bin,true);
 prefix(&t,&p,0,292);p.count--;fail_proof(&t,&p,0,292,bin,true);
 prefix(&t,&p,0,292);fail_proof(&t,&p,0,292,bin,false); /* Missing tail on return. */
 prefix(&t,&p,0,292);uint8_t v;allow_payload_transport=true;assert(doa3_ready_map_physical(&t,first+0x17000,&v,1));allow_payload_transport=false;fail_proof(&t,&p,0,292,bin,true);
 /* Exact128 capacity positive,129 requires refusal, transactional output. */
 for(unsigned asseti=0;asseti<2;asseti++){
  unsigned asset=asseti?612:292,tail=asseti?6:5;
  prefix(&t,&p,0,asset);while(p.count<128-tail)p.segments[p.count++]=(NonmotionMemorySegment){0x7000000,4,1,0x87000000,false,true};
  assert(doa3_file_bin_owner(&t,&layout,0,asset,bin,&p,true)&&p.count==128);bin_checks++;
  prefix(&t,&p,0,asset);while(p.count<129-tail)p.segments[p.count++]=(NonmotionMemorySegment){0x7000000,4,1,0x87000000,false,true};fail_proof(&t,&p,0,asset,bin,true);
 }
 puts("BIN owner composition PASS");printf("controls=%u no_payload_reads=1\n",bin_checks);free(ram);return 0;
}
