#include "test-doa3-file-conditions.c"
static const Doa3FileAsset reference[]={
 {123u,0u,0u,7u,6144u,UINT64_C(18655232),0x806b1},
 {154u,1u,0u,8u,6144u,UINT64_C(26802176),0x806b1},
 {197u,2u,0u,9u,8192u,UINT64_C(35307520),0x806b1},
 {233u,3u,0u,10u,6144u,UINT64_C(44140544),0x806b1},
 {264u,4u,0u,11u,8192u,UINT64_C(52533248),0x806b1},
 {295u,5u,0u,12u,8192u,UINT64_C(60473344),0x806b1},
 {368u,6u,0u,13u,8192u,UINT64_C(82036736),0x806b1},
 {406u,7u,0u,14u,8192u,UINT64_C(88246272),0x806b1},
 {449u,8u,0u,15u,6144u,UINT64_C(96335872),0x806b1},
 {484u,9u,0u,16u,6144u,UINT64_C(103569408),0x806b1},
 {516u,11u,0u,17u,8192u,UINT64_C(112568320),0x806b1},
 {535u,12u,0u,18u,8192u,UINT64_C(121391104),0x806b1},
 {576u,13u,0u,19u,6144u,UINT64_C(132978688),0x806b1},
 {615u,14u,0u,20u,8192u,UINT64_C(141438976),0x806b1},
 {671u,18u,0u,21u,8192u,UINT64_C(157894656),0x806b1},
 {685u,19u,0u,22u,8192u,UINT64_C(165801984),0x806b1},
 {704u,20u,0u,23u,8192u,UINT64_C(174333952),0x806b1},
 {731u,24u,0u,24u,8192u,UINT64_C(184770560),0x806b1},
 {84u,0u,1u,42u,69632u,UINT64_C(14798848),0x80719},
 {85u,1u,1u,43u,69632u,UINT64_C(14868480),0x80719},
 {86u,2u,1u,44u,69632u,UINT64_C(14938112),0x80719},
 {87u,3u,1u,45u,69632u,UINT64_C(15007744),0x80719},
 {88u,4u,1u,46u,69632u,UINT64_C(15077376),0x80719},
 {89u,5u,1u,47u,69632u,UINT64_C(15147008),0x80719},
 {90u,6u,1u,48u,69632u,UINT64_C(15216640),0x80719},
 {91u,7u,1u,49u,69632u,UINT64_C(15286272),0x80719},
 {92u,8u,1u,50u,69632u,UINT64_C(15355904),0x80719},
 {93u,9u,1u,51u,69632u,UINT64_C(15425536),0x80719},
 {94u,11u,1u,52u,69632u,UINT64_C(15495168),0x80719},
 {95u,12u,1u,53u,69632u,UINT64_C(15564800),0x80719},
 {96u,13u,1u,54u,69632u,UINT64_C(15634432),0x80719},
 {97u,14u,1u,55u,69632u,UINT64_C(15704064),0x80719},
 {98u,19u,1u,56u,69632u,UINT64_C(15773696),0x80719},
 {99u,20u,1u,57u,69632u,UINT64_C(15843328),0x80719},
 {100u,24u,1u,58u,69632u,UINT64_C(15912960),0x80719},
};
static const uint32_t S=0x700000;
static void binding(const Doa3FileAsset*p,unsigned bank){
 expected=(NonmotionCandidateExpected){p->asset,0x81d40000,p->bytes,p->offset};terminal_setup();
 uint32_t v[]={0x8007f,0xbeef0000|p->asset,expected.dest,p->caller,0xbeef0000|p->asset,expected.dest,0xabcd0000|bank,0xefab0000|p->character,p->kind,S+(p->kind?92:76),S+(p->kind?88:72)};
 for(unsigned i=0;i<11;i++)put(S+i*4,v[i]);
 put(v[9],p->asset);put(v[10],expected.dest);put(0x4901ac+(p->descriptor<<6),p->asset);put((p->kind?0x49a8d4:0x49a92c)+bank*4,expected.dest);ram[0x487c9e]=1;
}
static void no_bind(const Doa3FileAsset*p){const Doa3FileAsset*out=&reference[0];assert(!doa3_file_asset_bind(read_va,NULL,S,0xbeef0000|p->asset,expected.dest,p->caller,&out));assert(out==&reference[0]);checks++;}
int main(void){ram=calloc(1,0xc10000);assert(ram);
 for(unsigned i=0;i<35;i++){
  const Doa3FileAsset*p=&reference[i],*got=doa3_file_asset_id(p->asset);assert(got&&got->character==p->character&&got->kind==p->kind&&got->descriptor==p->descriptor&&got->bytes==p->bytes&&got->offset==p->offset&&got->caller==p->caller);
  assert(!doa3_file_asset(p->asset,p->caller+1));checks++;
  for(unsigned bank=0;bank<4;bank++){
   binding(p,bank);const Doa3FileAsset*out=NULL;assert(doa3_file_asset_bind(read_va,NULL,S,0xbeef0000|p->asset,expected.dest,p->caller,&out)&&out==got);assert(observe().candidate_conditions);checks++;
   const uint32_t corrupt[]={S+28,S+32,(p->kind?0x49a8d4u:0x49a92cu)+bank*4,0x3015c4u+(p->kind?28u:0u)+p->character};
   for(unsigned j=0;j<4;j++){ram[corrupt[j]]^=1;no_bind(p);ram[corrupt[j]]^=1;}
  }
  binding(p,0);put(S+24,4);put((p->kind?0x49a8d4u:0x49a92cu)+16,expected.dest);no_bind(p);
  binding(p,0);put(S+28,254);ram[(p->kind?0x3015e0:0x3015c4)+254]=(uint8_t)p->descriptor;no_bind(p);
  binding(p,0);ram[S+(p->kind?92:76)]^=1;no_bind(p);
  binding(p,0);for(unsigned j=0;j<44;j++){fail=S+j;no_bind(p);fail=UINT32_MAX;}
  binding(p,0);ram[0x8066c]^=1;no_bind(p);
 }
 assert(!doa3_file_asset_id(0)&&!doa3_file_asset_id(294)&&!doa3_file_asset_id(101)&&!doa3_file_asset_id(UINT32_MAX));checks++;
 free(ram);printf("35 exact asset profiles/banks/source/fault controls PASS %u\n",checks);return 0;}
