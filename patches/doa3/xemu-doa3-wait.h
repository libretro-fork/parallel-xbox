/* Verified USA native-countdown task waits; one owner, no host frame writes. */
#ifndef XEMU_DOA3_WAIT_H
#define XEMU_DOA3_WAIT_H
#include "xemu-doa3-winner-code.h"
/* Owned argument selector; native ESI/KO/EBP countdowns are unchanged. */
static const struct { uint32_t address; uint8_t bytes[15]; } doa3_wait_helpers[] = {
    {0x16e121, {0x9c, 0x60, 0x83, 0x7c, 0x24, 0x28, 0x01, 0xe9, 0xb4, 0x32, 0x00, 0x00, 0x90, 0x90, 0x90}},
    {0x1713e1, {0x0f, 0x85, 0x9a, 0xe7, 0x03, 0x00, 0xe9, 0xa5, 0x01, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x171591, {0x80, 0x3d, 0x13, 0xe6, 0x48, 0x00, 0x01, 0xe9, 0x84, 0x03, 0x00, 0x00, 0x90, 0x90, 0x90}},
    {0x171921, {0x0f, 0x85, 0x5a, 0xe2, 0x03, 0x00, 0xe9, 0x15, 0x06, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x171f41, {0x80, 0x3d, 0x70, 0x0b, 0x48, 0x00, 0x01, 0xe9, 0xb4, 0x04, 0x00, 0x00, 0x90, 0x90, 0x90}},
    {0x172401, {0x0f, 0x85, 0x7a, 0xd7, 0x03, 0x00, 0xe9, 0x55, 0x03, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x172761, {0x81, 0x7c, 0x24, 0x24, 0x1e, 0x95, 0x07, 0x00, 0xe9, 0xd3, 0x0f, 0x00, 0x00, 0x90, 0x90}},
    {0x173741, {0x0f, 0x84, 0x5a, 0x2f, 0x00, 0x00, 0xe9, 0xb5, 0x05, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x173d01, {0x81, 0x7c, 0x24, 0x24, 0x14, 0x17, 0x07, 0x00, 0xe9, 0x83, 0x01, 0x00, 0x00, 0x90, 0x90}},
    {0x173e91, {0x0f, 0x84, 0xba, 0x2f, 0x00, 0x00, 0xe9, 0x25, 0x00, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x173ec1, {0x81, 0x7c, 0x24, 0x24, 0xb7, 0x1c, 0x07, 0x00, 0xe9, 0xf3, 0x01, 0x00, 0x00, 0x90, 0x90}},
    {0x1740c1, {0x0f, 0x85, 0xba, 0xba, 0x03, 0x00, 0x8b, 0xcd, 0xe9, 0xf3, 0x04, 0x00, 0x00, 0x90, 0x90}},
    {0x1745c1, {0xba, 0x03, 0x00, 0x00, 0x00, 0xe9, 0x96, 0x5a, 0x00, 0x00, 0xe9, 0xd1, 0x20, 0x00, 0x00}},
    {0x1766a1, {0x8b, 0xce, 0x31, 0xd2, 0xe9, 0xb7, 0x39, 0x00, 0x00, 0xe9, 0xa2, 0x07, 0x00, 0x00, 0x90}},
    {0x176e51, {0x8b, 0x0d, 0xdc, 0x04, 0x4a, 0x00, 0xe9, 0xe5, 0x21, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x179041, {0xba, 0x02, 0x00, 0x00, 0x00, 0xe9, 0x16, 0x10, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90, 0x90}},
    {0x17a061, {0x39, 0x15, 0x74, 0x04, 0x4a, 0x00, 0xe9, 0x55, 0x12, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x17b2c1, {0x0f, 0x85, 0xba, 0x48, 0x03, 0x00, 0x83, 0xe9, 0x01, 0xe9, 0x22, 0x17, 0x00, 0x00, 0x90}},
    {0x17c9f1, {0x81, 0xf9, 0x2b, 0x01, 0x00, 0x00, 0xe9, 0xc5, 0x0b, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x17d5c1, {0x0f, 0x87, 0xba, 0x25, 0x03, 0x00, 0xe9, 0x75, 0x03, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x17d941, {0x0f, 0xb6, 0x05, 0x5c, 0xd5, 0x2f, 0x00, 0x83, 0xf8, 0x78, 0xe9, 0x91, 0x00, 0x00, 0x00}},
    {0x17d9e1, {0x0f, 0x84, 0x3a, 0x97, 0x00, 0x00, 0x83, 0xf8, 0x5a, 0xe9, 0x22, 0x11, 0x00, 0x00, 0x90}},
    {0x17eb11, {0x0f, 0x85, 0x6a, 0x10, 0x03, 0x00, 0xe9, 0xe5, 0x00, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x17ec01, {0x81, 0x3d, 0x58, 0xd5, 0x2f, 0x00, 0xab, 0xaa, 0x2a, 0x3f, 0xe9, 0x31, 0x02, 0x00, 0x00}},
    {0x17ee41, {0x0f, 0x85, 0x3a, 0x0d, 0x03, 0x00, 0xe9, 0xa5, 0x09, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x17f7f1, {0xa1, 0x60, 0x33, 0x1c, 0x00, 0x31, 0xd2, 0xe9, 0x04, 0x33, 0x00, 0x00, 0x90, 0x90, 0x90}},
    {0x182b01, {0xb9, 0x03, 0x00, 0x00, 0x00, 0xf7, 0xf1, 0x83, 0xfa, 0x02, 0xe9, 0xa1, 0x20, 0x00, 0x00}},
    {0x184bb1, {0x0f, 0x85, 0xca, 0xaf, 0x02, 0x00, 0xe9, 0xe5, 0x12, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x185ea1, {0xe9, 0xc1, 0x9c, 0x02, 0x00, 0xe9, 0x76, 0x12, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90, 0x90}},
    {0x187121, {0x81, 0x3d, 0x58, 0xd5, 0x2f, 0x00, 0x00, 0x00, 0x00, 0x3f, 0xe9, 0x01, 0x0b, 0x01, 0x00}},
    {0x197c31, {0x0f, 0x85, 0x4a, 0x7f, 0x01, 0x00, 0xe9, 0xd5, 0x7e, 0x01, 0x00, 0x90, 0x90, 0x90, 0x90}},
    {0x1afb11, {0xa1, 0x60, 0x33, 0x1c, 0x00, 0xa8, 0x01, 0xe9, 0x44, 0x00, 0x00, 0x00, 0x90, 0x90, 0x90}},
    {0x1afb61, {0x0f, 0x84, 0x1a, 0x00, 0x00, 0x00, 0xff, 0x44, 0x24, 0x28, 0xe9, 0x11, 0x00, 0x00, 0x00}},
    {0x1afb81, {0x61, 0x9d, 0xe9, 0xda, 0xe9, 0xee, 0xff, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90}},
};
static const struct { uint32_t address, original, patched, return_pc; } doa3_wait_callers[] = {
    {0x7951a, 0x00025044, 0x000f4c03, 0x7951e},
    {0x71710, 0x0002ce4e, 0x000fca0d, 0x71714},
    {0x71cb3, 0x0002c8ab, 0x000fc46a, 0x71cb7},
};

/* High adoption installs helpers and three CALL operands. Native restoration
 * never installs helpers: its three operands and one sleep word total16 bytes. */
enum { DOA3_WAIT_NATIVE_BYTES = 16,
       DOA3_WAIT_BYTES = 15 * (sizeof(doa3_wait_helpers)/sizeof(doa3_wait_helpers[0])) + 12 };
enum { DOA3_WAIT_MAX_BYTES = DOA3_WINNER_BYTES + 8,
 DOA3_WAIT_WRITES = sizeof(doa3_wait_helpers)/sizeof(doa3_wait_helpers[0]) +
 sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]) + 4 };
_Static_assert((unsigned)DOA3_WAIT_MAX_BYTES >= (unsigned)DOA3_WAIT_BYTES,"winner staged wait bound");
typedef struct Doa3WaitWrite {uint32_t address;unsigned size;bool code;uint8_t bytes[15];} Doa3WaitWrite;
typedef struct Doa3WaitPlan {unsigned count;Doa3WaitWrite writes[DOA3_WAIT_WRITES];} Doa3WaitPlan;
static inline bool doa3_wait_u32(Doa3Read read,void*opaque,uint32_t a,uint32_t*v)
{
 uint8_t bytes[4];if(a>UINT32_MAX-3||!read(opaque,a,bytes,4))return false;
 *v=doa3_fps_u32(bytes);return true;
}
static inline bool doa3_wait_fields(Doa3Read read,void*opaque,bool*hook)
{
 for(unsigned i=0;i<3;i++){
  uint8_t bytes[5];if(!read(opaque,doa3_wait_callers[i].address-1,bytes,5)||bytes[0]!=0xe8)return false;
  uint32_t v=doa3_fps_u32(bytes+1);bool owned=v==doa3_wait_callers[i].patched || (i==2 && v==(uint32_t)(DOA3_WINNER_ENTRY-0x71cb7));
  if((!owned&&v!=doa3_wait_callers[i].original)||(i&&*hook!=owned))return false;
  *hook=owned;
 }
 return true;
}
static inline void doa3_wait_canonical(uint32_t first,uint8_t*bytes,unsigned size)
{
 for(unsigned i=0;i<3;i++)for(unsigned b=0;b<4;b++){
  uint32_t a=doa3_wait_callers[i].address+b;
  if(a>=first&&(uint64_t)a<(uint64_t)first+size)bytes[a-first]=doa3_wait_callers[i].original>>(8*b);
 }
}
static inline bool doa3_wait_supported(Doa3Read read,void*opaque)
{
 bool hook;if(!doa3_wait_fields(read,opaque,&hook))return false;
 bool native=false,owned=false;
 for(unsigned i=0;i<sizeof(doa3_wait_helpers)/sizeof(doa3_wait_helpers[0]);i++){
  uint8_t bytes[16];if(!read(opaque,doa3_wait_helpers[i].address-1,bytes,16)||bytes[0]!=0xc3)return false;
  if(!memcmp(bytes+1,doa3_wait_helpers[i].bytes,15))owned=true;
  else{for(unsigned b=1;b<16;b++)if(bytes[b]!=0x90)return false;native=true;}
 }
 if((native&&owned)||(hook&&!owned))return false;
 bool new_native=false,new_owned=false;
 for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++){
  const unsigned n=doa3_winner_helpers[i].size;uint8_t b[16];
  if(!read(opaque,doa3_winner_helpers[i].address-16,b,16)||doa3_fps_fingerprint(b,16)!=doa3_winner_prefix_hash[i])return false;
  if(!read(opaque,doa3_winner_helpers[i].address-1,b,n+1)||b[0]!=0xc3)return false;
  if(!memcmp(b+1,doa3_winner_helpers[i].bytes,n))new_owned=true;
  else{for(unsigned j=1;j<=n;j++)if(b[j]!=0x90)return false;new_native=true;}
 }
 if((new_native&&new_owned)||(new_owned&&!owned))return false;
 uint8_t winner_call[4];if(!read(opaque,0x71cb3,winner_call,4))return false;
 if(doa3_fps_u32(winner_call)==(uint32_t)(DOA3_WINNER_ENTRY-0x71cb7)&&!new_owned)return false;
 static const struct {uint32_t a;unsigned n;uint64_t hash;} guards[]={
 {0x794fe,47,UINT64_C(0x015815e3701d6d0f)},
 {0x7170d,35,UINT64_C(0xafb56576323ef897)},
 {0x71cb0,17,UINT64_C(0xc8b3eb89d6ffc161)}};
 for(unsigned i=0;i<3;i++){
  uint8_t bytes[47];if(!read(opaque,guards[i].a,bytes,guards[i].n))return false;
  doa3_wait_canonical(guards[i].a,bytes,guards[i].n);
  if(doa3_fps_fingerprint(bytes,guards[i].n)!=guards[i].hash)return false;
 }
 static const struct {uint32_t a;unsigned n;uint64_t hash;} winner_guards[]={
 {0x71cc1,63,UINT64_C(0x3411b915959f2284)},
 {0x9e552,74,UINT64_C(0xb3925a4f58d477be)},
 {0x705c0,76,UINT64_C(0xc03f1f32e1d38207)},
 {0x7e4e0,38,UINT64_C(0x88c4080b5e44d632)},
 {0x71d00,128,UINT64_C(0xd511622ba667a7c2)},
 {0x71d80,128,UINT64_C(0xb1427c4b63b683d0)},
 {0x71e00,128,UINT64_C(0xcdfb00a624e3ef6f)},
 {0x71e80,27,UINT64_C(0x98bf3cf402ef74c2)},
 };
 for(unsigned i=0;i<sizeof(winner_guards)/sizeof(winner_guards[0]);i++){
  uint8_t b[128];if(!read(opaque,winner_guards[i].a,b,winner_guards[i].n)||
   doa3_fps_fingerprint(b,winner_guards[i].n)!=winner_guards[i].hash)return false;
 }
 return true;
}
/* A known suspended battle wait keeps its ESI/KO/EBP counter in native units.
 * Only its saved argument and scheduler sleep are render-turn quantities. */
static inline bool doa3_wait_context(Doa3Read read,void*opaque,bool*active,uint32_t*ticks,
                              uint32_t*argument,uint32_t*remaining)
{
 *active=false;uint8_t state;
 if(!read(opaque,0x480b70,&state,1)||state>4)return false;
 if(state!=1)return true;
 uint32_t phase;if(!doa3_wait_u32(read,opaque,0x4a0474,&phase)||phase>6)return false;
 if(phase==1||phase>3)return true;
 uint8_t task[16],frame[56];uint32_t fiber,sp;
 if(!read(opaque,0x5e5a28,task,16))return false;
 if(doa3_fps_u32(task)!=1||doa3_fps_u32(task+12)!=0x79ce0)return true;
 *ticks=doa3_fps_u32(task+4);fiber=doa3_fps_u32(task+8);
 if(fiber<0x10000||(fiber&3)||fiber>UINT32_MAX-16||!doa3_wait_u32(read,opaque,fiber+12,&sp)||
  sp<0x10000||(sp&3)||sp>UINT32_MAX-64||!read(opaque,sp,frame,sizeof(frame)))return false;
 static const uint32_t pc[]={0x7951e,0,0x71714,0x71cb7};
 if(doa3_fps_u32(frame+20)!=0x9e560||doa3_fps_u32(frame+32)!=0x9e595||
  doa3_fps_u32(frame+40)!=0x5e5a28)return true;
 uint32_t return_pc=doa3_fps_u32(frame+48);
 bool split=phase==3&&(return_pc==DOA3_WINNER_RESUME1||return_pc==DOA3_WINNER_RESUME2);
 if(split){
  uint8_t outer[8],body[15];
  if(!read(opaque,doa3_winner_helpers[0].address,body,doa3_winner_helpers[0].size)||
   memcmp(body,doa3_winner_helpers[0].bytes,doa3_winner_helpers[0].size)||
   !read(opaque,sp+56,outer,8))return false;
  if(doa3_fps_u32(outer)!=0x71cb7||doa3_fps_u32(outer+4)!=1||
   doa3_fps_u32(frame+52)!=1||!doa3_wait_supported(read,opaque))return false;
 }else if(return_pc!=pc[phase])return true;
 *argument=doa3_fps_u32(frame+52);
 if((*ticks!=1&&*ticks!=2)||(*argument!=1&&*argument!=2))return false;
 if(phase==2){if(!doa3_wait_u32(read,opaque,0x4a04dc,remaining))return false;}
 else *remaining=doa3_fps_u32(frame+(phase==0?12:44));
 *active=true;return true;
}
static inline void doa3_wait_add(Doa3WaitPlan*plan,uint32_t a,const uint8_t*bytes,unsigned n,bool code)
{
 Doa3WaitWrite*w=&plan->writes[plan->count++];w->address=a;w->size=n;w->code=code;memcpy(w->bytes,bytes,n);
}
/* Fresh winner adoption first installs the immutable legacy bodies while the
 * aggregate keeps native timing. A following checkpoint installs the complete
 * new body and CALL epoch atomically; neither stage has a dangling target. */
static inline bool doa3_wait_preparing(Doa3Read read,void*opaque,unsigned fps,bool*prepare)
{
 *prepare=false;if(fps!=90&&fps!=120)return true;
 uint8_t state,b[15];uint32_t phase;
 if(!read(opaque,0x480b70,&state,1)||!doa3_wait_u32(read,opaque,0x4a0474,&phase))return false;
 if(state!=1||phase!=3)return true;
 if(!read(opaque,doa3_wait_helpers[0].address,b,15))return false;
 *prepare=memcmp(b,doa3_wait_helpers[0].bytes,15)!=0;return true;
}
static inline bool doa3_wait_plan(Doa3Read read,void*opaque,unsigned fps,Doa3WaitPlan*plan)
{
 memset(plan,0,sizeof(*plan));
 if(fps&&fps!=60&&fps!=90&&fps!=120)return false;
 bool hook;if(!doa3_wait_fields(read,opaque,&hook))return false;
 bool wanted=fps==90||fps==120,preparing=false;
 if(!doa3_wait_preparing(read,opaque,fps,&preparing))return false;
 uint8_t b[15];
 if(wanted)for(unsigned i=0;i<sizeof(doa3_wait_helpers)/sizeof(doa3_wait_helpers[0]);i++){
  if(!read(opaque,doa3_wait_helpers[i].address,b,15))return false;
  if(memcmp(b,doa3_wait_helpers[i].bytes,15))doa3_wait_add(plan,doa3_wait_helpers[i].address,doa3_wait_helpers[i].bytes,15,true);
 }
 if(preparing)return true;
 uint32_t phase;uint8_t state;
 if(!read(opaque,0x480b70,&state,1)||!doa3_wait_u32(read,opaque,0x4a0474,&phase))return false;
 bool latest=wanted&&state==1&&phase==3;
 if(latest)for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++){
  const unsigned n=doa3_winner_helpers[i].size;
  if(!read(opaque,doa3_winner_helpers[i].address,b,n))return false;
  if(memcmp(b,doa3_winner_helpers[i].bytes,n))doa3_wait_add(plan,doa3_winner_helpers[i].address,doa3_winner_helpers[i].bytes,n,true);
 }
 for(unsigned i=0;i<3;i++){
  uint32_t v=wanted?doa3_wait_callers[i].patched:doa3_wait_callers[i].original;
  if(wanted&&i==2){
   if(!read(opaque,0x71cb3,b,4))return false;
   if(latest||doa3_fps_u32(b)==(uint32_t)(DOA3_WINNER_ENTRY-0x71cb7))v=DOA3_WINNER_ENTRY-0x71cb7;
  }
  if(!read(opaque,doa3_wait_callers[i].address,b,4))return false;
  if(doa3_fps_u32(b)==v)continue;
  for(unsigned j=0;j<4;j++)b[j]=v>>(8*j);
  doa3_wait_add(plan,doa3_wait_callers[i].address,b,4,true);
 }
 if(!wanted){
  bool active;uint32_t ticks=0,arg=0,remaining=0;
  if(!doa3_wait_context(read,opaque,&active,&ticks,&arg,&remaining))return false;
  if(active&&ticks==2){
   uint8_t dash[2];
   if(!read(opaque,0x3393bf,dash,1)||!read(opaque,0x3393cb,dash+1,1))return false;
   if(arg==2||hook||(dash[0]==dash[1]&&(dash[0]==29||dash[0]==38))){
    const uint8_t one[4]={1,0,0,0};doa3_wait_add(plan,0x5e5a2c,one,4,false);
   }
  }
 }
 return true;
}
#endif
