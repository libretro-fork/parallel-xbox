/* Actual private RAM is optional and is never distributed with this test. */
#define main adoption_fixture_main
#include "test-doa3-adoption.c"
#undef main

static void mutate(Doa3AdoptionPlan *p,uint32_t address,uint8_t value)
{
 for(unsigned i=0;i<p->count;i++)if(p->bytes[i].address==address){p->bytes[i].value=value;return;}
 p->code=true;doa3_adoption_write(p,address,&value,1);assert(!p->failed);
}
int main(int argc,char **argv)
{
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);
 fseek(f,0,SEEK_END);length=ftell(f);rewind(f);ram=malloc(length);assert(ram);
 assert(fread(ram,1,length,f)==length);fclose(f);virtual_pages=true;
 assert(doa3_adoption_sources(doa3_cloth_guest_read,NULL));
 static Doa3AdoptionPlan p,saved;
 for(unsigned fps=90;fps<=120;fps+=30){
  assert(doa3_adoption_prepare(doa3_cloth_guest_read,NULL,fps,&p));
  assert(p.effective_fps==fps&&p.changed&&p.count<=8191);
  assert(doa3_adoption_proposed_sources(&p));saved=p;
  /* An exact owned overlap must not mask arbitrary callee text. */
  uint8_t original=0;assert(doa3_cloth_guest_read(NULL,0x154700,&original,1));
  mutate(&p,0x154700,original^1);assert(!doa3_adoption_proposed_sources(&p));p=saved;
  /* Nor may a matching local packet conceal a bad remote helper/caller. */
  mutate(&p,doa3_particle_helpers[0].address,doa3_particle_helpers[0].bytes[0]^1);
  assert(!doa3_adoption_proposed_sources(&p));p=saved;
  uint32_t caller=doa3_particle_callers[0].address;
  mutate(&p,caller,(uint8_t)doa3_particle_callers[0].patched^1);
  assert(!doa3_adoption_proposed_sources(&p));p=saved;
  for(unsigned j=0;j<doa3_particle_helpers[0].size;j++)mutate(&p,doa3_particle_helpers[0].address+j,0x90);
  assert(!doa3_adoption_proposed_sources(&p));p=saved;
  /* After OFF, every retained packet is still a valid source owner. */
  for(unsigned j=0;j<5;j++)for(unsigned k=0;k<4;k++)mutate(&p,doa3_particle_callers[j].address+k,doa3_particle_callers[j].original>>(8*k));
  p.full_overlay=true;assert(doa3_particle_supported(doa3_adoption_read,&p));
  assert(doa3_camera_period_supported(doa3_adoption_read,&p));
  printf("PASS rate%u exact source40 particle/matrix proposed-image, corruption and retained-OFF controls\n",fps);
 }
 assert(!stores&&!dirty&&!ownership&&!conversions&&!invalidations);free(ram);return 0;
}
