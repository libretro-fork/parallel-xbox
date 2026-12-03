/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Optional immutable private RAM inputs; no game assets are shipped. */
#define main adoption_fixture_main
#include "test-doa3-adoption.c"
#undef main
static void apply_tick(const Doa3ClothTickPlan*p){unsigned bytes=0;for(unsigned i=0;i<p->count;i++){bytes+=p->writes[i].size;for(unsigned k=0;k<p->writes[i].size;k++)fixture_word(p->writes[i].address+k,p->writes[i].bytes[k],1);}assert(bytes<=DOA3_CLOTH_TICK_BYTES);}
static void apply_parameters(const Doa3ClothPlan*p){for(unsigned i=0;i<p->count;i++)for(unsigned k=0;k<20;k++)fixture_word(p->writes[i].address+k,p->writes[i].bytes[k],1);}
int main(int argc,char**argv){assert(argc>1);unsigned cases=0;
 for(int arg=1;arg<argc;arg++){
  FILE*f=fopen(argv[arg],"rb");assert(f);fseek(f,0,SEEK_END);length=ftell(f);rewind(f);ram=malloc(length);assert(ram&&fread(ram,1,length,f)==length);fclose(f);virtual_pages=true;
  assert(doa3_cloth_tick_supported(doa3_cloth_guest_read,NULL));assert(doa3_adoption_sources(doa3_cloth_guest_read,NULL));
  /* Existing validated gi ownership/aliases remain in the original planner.
   * Demonstrate real high-response migration then original native restoration
   * before the new solver epoch is installed. Other garments produce no writes. */
  Doa3ClothPlan gi;assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,120,&gi));unsigned gi_count=gi.count;apply_parameters(&gi);
  assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,0,&gi));assert(gi.count==gi_count);apply_parameters(&gi);
  Doa3ClothTickPlan plan;bool preparing=false,installed=false,hooked=false;
  assert(doa3_cloth_tick_preparing(doa3_cloth_guest_read,NULL,120,&preparing)&&preparing);
  assert(doa3_cloth_tick_plan(doa3_cloth_guest_read,NULL,true,&plan));apply_tick(&plan);
  assert(doa3_cloth_tick_profile(doa3_cloth_guest_read,NULL,&installed,&hooked)&&installed&&hooked);
  assert(doa3_adoption_sources(doa3_cloth_guest_read,NULL));
  /* Current other owners may use nearby original padding. Check actual full
   * staged images, not merely this hook in isolation, at both high rates. */
  for(unsigned fps=90;fps<=120;fps+=30){
   bool high=false;
   for(unsigned step=0;step<24;step++){
    counters();unsigned effective=999;assert(xemu_doa3_adopt_transaction(fps,&effective));
    assert(doa3_cloth_tick_supported(doa3_cloth_guest_read,NULL));
    assert(doa3_adoption_sources(doa3_cloth_guest_read,NULL));
    if(effective==fps){high=true;break;}
   }
   assert(high);
  }
  counters();
  for(unsigned rate=0;rate<=120;rate+=30){if(rate==30)continue;assert(doa3_cloth_tick_preparing(doa3_cloth_guest_read,NULL,rate,&preparing)&&!preparing);assert(doa3_cloth_tick_plan(doa3_cloth_guest_read,NULL,false,&plan)&&!plan.count);assert(doa3_cloth_plan(doa3_cloth_guest_read,NULL,hooked?0:rate,&gi)&&!gi.count);cases++;}
  for(unsigned i=0;i+1<DOA3_CLOTH_TICK_WRITES;i++)for(unsigned k=0;k<doa3_cloth_tick_helpers[i].size;k++){
   uint32_t a=doa3_cloth_tick_helpers[i].address+k;uint8_t b=0;assert(doa3_cloth_guest_read(NULL,a,&b,1));fixture_word(a,b^1,1);assert(!doa3_cloth_tick_supported(doa3_cloth_guest_read,NULL));fixture_word(a,b,1);cases++;
  }
  for(unsigned span=0;span<sizeof(doa3_cloth_tick_source)/sizeof(doa3_cloth_tick_source[0]);span++)
   for(unsigned k=0;k<doa3_cloth_tick_source[span].size;k++){
    uint32_t a=doa3_cloth_tick_source[span].address+k;uint8_t b=0;
    assert(doa3_cloth_guest_read(NULL,a,&b,1));fixture_word(a,b^1,1);
    assert(!doa3_cloth_tick_supported(doa3_cloth_guest_read,NULL));fixture_word(a,b,1);cases++;
   }
  /* Native caller plus retained immutable helpers remains valid, including
   * suspended helper return addresses. Partial retained sets must refuse. */
  const uint8_t original[6]={0x0f,0x8e,0xe5,0x01,0,0};for(unsigned k=0;k<6;k++)fixture_word(0x42af4+k,original[k],1);
  assert(doa3_cloth_tick_supported(doa3_cloth_guest_read,NULL));
  fixture_word(doa3_cloth_tick_helpers[0].address,0x90,1);assert(!doa3_cloth_tick_supported(doa3_cloth_guest_read,NULL));
  printf("PASS privatecloth input%d realgiwrites%u source/profile, OFF/rate, fullsolver/payload corruptions and retainednative caller\n",arg,gi_count);free(ram);
 }
 assert(!stores&&!dirty&&!ownership&&!conversions&&!invalidations);printf("PASS %u cloth native-clock controls\n",cases);return 0;}
