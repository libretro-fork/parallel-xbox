#define main object_fixture_main
#include "test-doa3-file-objects.c"
#undef main
#include "xemu-doa3-file-conditions.h"
static NonmotionCandidateExpected expected={295,0x81d40000,8192,60473344};
static NonmotionFmvState fmv={true,false};
static const uint32_t B=0xc09530;
static void terminal_setup(void){
 setup();fail=UINT32_MAX;fmv=(NonmotionFmvState){true,false};
 for(unsigned i=0;i<sizeof(nmt_sources)/sizeof(*nmt_sources);i++)for(unsigned j=0;j<nmt_sources[i].bytes;j++){uint32_t a=nmt_sources[i].address+j;ram[a]=(uint8_t)(a*17+29);}
 for(unsigned i=0;i<sizeof(doa3_file_asset_guards)/sizeof(*doa3_file_asset_guards);i++)for(unsigned j=0;j<doa3_file_asset_guards[i].bytes;j++){uint32_t a=doa3_file_asset_guards[i].address+j;ram[a]=(uint8_t)(a*17+29);}
 for(unsigned i=0;i<sizeof(doa3_file_bin_asset_guards)/sizeof(*doa3_file_bin_asset_guards);i++)for(unsigned j=0;j<doa3_file_bin_asset_guards[i].bytes;j++){uint32_t a=doa3_file_bin_asset_guards[i].address+j;ram[a]=(uint8_t)(a*17+29);}
 put(0x301618,0x3015c4);put(0x30161c,0x3015e0);
 for(unsigned i=0;i<sizeof(doa3_file_assets)/sizeof(*doa3_file_assets);i++){const Doa3FileAsset*p=&doa3_file_assets[i];if(p->kind<2)ram[(p->kind?0x3015e0:0x3015c4)+p->character]=(uint8_t)p->descriptor;else {ram[0x308568+p->character*4]=(uint8_t)p->asset;ram[0x308569+p->character*4]=(uint8_t)(p->asset>>8);}}
 uint32_t n=expected.bytes/2048,sector=(uint32_t)(expected.offset/2048);
 put(U,0x201);put(U+8,B);put(U+0x14,0);put(U+0x18,sector);put(U+0x1c,n);put(U+0x20,0);put(U+0x24,expected.dest);put(U+0x28,expected.bytes);put(U+0x30,sector);
 put(M,0x10201);put(M+4,B);put(M+0x10,sector);put(M+0x14,expected.bytes);put(M+0x1c,expected.bytes);put(M+0x20,n);put(M+0x24,expected.dest);put(M+0x28,expected.bytes);put(M+0x2c,n);put(M+0x30,n);put(M+0x34,0);put(M+0x38,0);
 put(F,0x101);put(F+4,expected.dest);put(F+0x18,sector+n);put(F+0x1c,expected.bytes);put(F+0x20,n);put(F+0x12c,0);put(F+0x130,expected.bytes);put(F+0x134,(uint32_t)expected.offset);put(F+0x138,0);put(F+0x140,(uint32_t)expected.offset);put(F+0x144,expected.bytes);put(F+0x148,0);
 put(B,0x3beeb8);put(B+4,1);put(B+8,0x215fc8);put(B+0x1c,expected.dest);put(B+0x20,expected.bytes);put(B+0x28,0x16aa10);put(B+0x2c,B);
 ram[0x48a528]=3;ram[0x480b70]=1;put(0x4a0474,5);ram[0x4a1048]=1;put(0xb255f4,1);
 for(unsigned t=5;t<=14;t++)put(0x5e5a08+t*32,33);
}
static NonmotionCandidate observe(void){NonmotionCandidate v;assert(nonmotion_candidate_conditions(read_va,NULL,U,&expected,&fmv,&v));checks++;return v;}
int main(void){ram=calloc(1,0xc10000);assert(ram);terminal_setup();assert(observe().candidate_conditions);
 const NonmotionCandidateExpected bins[]={{292,0x825ae000,77824,58552320},{612,0x8207e000,75776,139171840}};
 for(unsigned i=0;i<2;i++){
  expected=bins[i];terminal_setup();assert(observe().candidate_conditions);
  expected.bytes-=2048;terminal_setup();assert(observe().refusal_mask&NMC_TARGET);
  expected=bins[i];expected.offset+=2048;terminal_setup();assert(observe().refusal_mask&NMC_TARGET);
 }
 expected=(NonmotionCandidateExpected){89,0x81d40000,69632,15147008};terminal_setup();assert(observe().candidate_conditions);
 const uint32_t fields[]={U+0x20,M+0x34,F+0x148,B+0x24,M+0x38,0xb25618};
 for(unsigned i=0;i<sizeof(fields)/sizeof(*fields);i++){terminal_setup();put(fields[i],1);assert(!observe().candidate_conditions);}
 terminal_setup();fmv.verified=false;assert(observe().refusal_mask&NMC_SCOPE);fmv=(NonmotionFmvState){true,true};assert(observe().refusal_mask&NMC_SCOPE);
 terminal_setup();put(0xc07a40,0x201);put(0xc07a44,M);NonmotionCandidate v=observe();assert(v.alias_conflicts&&v.other_upper_pending==1);
 terminal_setup();put(0xc05ac0,0x201);put(0xc05ac4,B);assert(observe().alias_conflicts);
 terminal_setup();ram[0xc04de0]=1;v=observe();assert(v.stream_active==1&&!v.candidate_conditions&&(v.refusal_mask&NMC_STREAM));
 terminal_setup();ram[0xbfa920]=1;ram[0xbfa921]=2;v=observe();assert(v.other_file_pending==1&&!v.candidate_conditions&&(v.refusal_mask&NMC_PENDING));
 terminal_setup();NonmotionCandidate old;memset(&v,0xa5,sizeof(v));old=v;fail=B;assert(!nonmotion_candidate_conditions(read_va,NULL,U,&expected,&fmv,&v));assert(!memcmp(&old,&v,sizeof(v)));checks++;
 terminal_setup();ram[0x169bc0]^=1;assert(!nonmotion_candidate_conditions(read_va,NULL,U,&expected,&fmv,&v));checks++;
 free(ram);printf("terminal necessary-only metadata controls PASS %u\n",checks);return 0;}
