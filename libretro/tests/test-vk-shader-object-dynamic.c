/* SPDX-License-Identifier: GPL-2.0-or-later */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hw/xbox/nv2a/pgraph/blend.h"
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define ctz32(v) __builtin_ctz(v)
typedef struct PGRAPHVkState {bool motion;VkCommandBuffer command_buffer;void*shader_binding;bool dyn_cull_front,dyn_blend;struct{bool draw;VkPhysicalDeviceFeatures features;}shader_objects;struct{bool valid;uint32_t blend,blendcolor,control_0,control_1,control_2,topology,setupraster;float margin,margin_slope;}dyn_last;struct{struct{VkFormat vk_format;}host_fmt;}*zeta_binding;}PGRAPHVkState;
typedef struct PGRAPHState{PGRAPHVkState*vk_renderer_state;bool clearing;struct{unsigned color_format,zeta_format;}surface_shape;uint32_t regs[0x2000];}PGRAPHState;
static uint32_t pgraph_reg_r(PGRAPHState*p,unsigned n){assert(n<ARRAY_SIZE(p->regs));return p->regs[n];}
#define MAX(a,b) ((a)>(b)?(a):(b))
#include "hw/xbox/nv2a/pgraph/depth-margin.h"
static VkPrimitiveTopology topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
static VkPrimitiveTopology get_primitive_topology(PGRAPHState*p){(void)p;return topology;}
static void pgraph_argb_pack32_to_rgba_float(uint32_t p,float*c){c[0]=((p>>16)&255)/255.f;c[1]=((p>>8)&255)/255.f;c[2]=(p&255)/255.f;c[3]=(p>>24)/255.f;}
/* MAPS */
static struct Capture{VkCullModeFlags cull;VkFrontFace front;VkColorComponentFlags write;VkBool32 blend,depth,depthwrite,bounds,stencil;VkCompareOp compare,scompare;VkStencilOp fail,pass,zfail;uint32_t readmask,writemask,reference;VkPrimitiveTopology topology;VkColorBlendEquationEXT eq,mv_eq;VkColorComponentFlags mv_write;VkBool32 mv_blend;float constants[4],margin,margin_slope;}cap;
static unsigned calls;static uint64_t seen;
#define ONE(name,type,field,bit) static void name(VkCommandBuffer c,type v){(void)c;cap.field=v;calls++;seen|=1ull<<(bit);}
ONE(vkCmdSetCullModeEXT,VkCullModeFlags,cull,0)
ONE(vkCmdSetFrontFaceEXT,VkFrontFace,front,1)
ONE(vkCmdSetDepthTestEnableEXT,VkBool32,depth,2)
ONE(vkCmdSetDepthWriteEnableEXT,VkBool32,depthwrite,3)
ONE(vkCmdSetDepthCompareOpEXT,VkCompareOp,compare,4)
ONE(vkCmdSetDepthBoundsTestEnableEXT,VkBool32,bounds,5)
ONE(vkCmdSetStencilTestEnableEXT,VkBool32,stencil,6)
ONE(vkCmdSetPrimitiveTopologyEXT,VkPrimitiveTopology,topology,7)
static void vkCmdSetBlendConstants(VkCommandBuffer c,const float*v){(void)c;memcpy(cap.constants,v,sizeof(cap.constants));calls++;seen|=1ull<<8;}
static void vkCmdSetDepthBias(VkCommandBuffer c,float constant,float clamp,float slope){(void)c;assert(clamp==0);cap.margin=constant;cap.margin_slope=slope;calls++;seen|=1ull<<16;}
static void vkCmdSetColorWriteMaskEXT(VkCommandBuffer c,uint32_t first,uint32_t n,const VkColorComponentFlags*v){(void)c;assert(first<2&&n==1);if(first){cap.mv_write=*v;return;}cap.write=*v;calls++;seen|=1ull<<9;}
static void vkCmdSetColorBlendEnableEXT(VkCommandBuffer c,uint32_t first,uint32_t n,const VkBool32*v){(void)c;assert(first<2&&n==1);if(first){cap.mv_blend=*v;return;}cap.blend=*v;calls++;seen|=1ull<<10;}
static void vkCmdSetColorBlendEquationEXT(VkCommandBuffer c,uint32_t first,uint32_t n,const VkColorBlendEquationEXT*v){(void)c;assert(first<2&&n==1);if(first){cap.mv_eq=*v;return;}cap.eq=*v;calls++;seen|=1ull<<11;}
static void vkCmdSetStencilOpEXT(VkCommandBuffer c,VkStencilFaceFlags face,VkStencilOp f,VkStencilOp p,VkStencilOp z,VkCompareOp compare){(void)c;assert(face==VK_STENCIL_FACE_FRONT_AND_BACK);cap.fail=f;cap.pass=p;cap.zfail=z;cap.scompare=compare;calls++;seen|=1ull<<12;}
#define STENCIL(name,field,bit) static void name(VkCommandBuffer c,VkStencilFaceFlags f,uint32_t v){(void)c;assert(f==VK_STENCIL_FACE_FRONT_AND_BACK);cap.field=v;calls++;seen|=1ull<<(bit);}
STENCIL(vkCmdSetStencilCompareMask,readmask,13)
STENCIL(vkCmdSetStencilWriteMask,writemask,14)
STENCIL(vkCmdSetStencilReference,reference,15)
/* PRODUCTION */
/* Draw after draw with some registers changed: what the command buffer then
 * has is what a draw that sets all of it has, and little was set for it. */
static void walk(PGRAPHState*p){
 static const struct{unsigned reg;uint32_t bits;}change[]={
  {NV_PGRAPH_BLEND,NV_PGRAPH_BLEND_EN},{NV_PGRAPH_BLEND,NV_PGRAPH_BLEND_EQN},{NV_PGRAPH_BLEND,NV_PGRAPH_BLEND_SFACTOR},{NV_PGRAPH_BLEND,NV_PGRAPH_BLEND_DFACTOR},
  {NV_PGRAPH_BLENDCOLOR,~0u},{NV_PGRAPH_SETUPRASTER,NV_PGRAPH_SETUPRASTER_CULLCTRL},{NV_PGRAPH_SETUPRASTER,NV_PGRAPH_SETUPRASTER_CULLENABLE},
  {NV_PGRAPH_SETUPRASTER,NV_PGRAPH_SETUPRASTER_FRONTFACE},{NV_PGRAPH_SETUPRASTER,NV_PGRAPH_SETUPRASTER_POFFSETFILLENABLE},
  {NV_PGRAPH_CONTROL_0,NV_PGRAPH_CONTROL_0_ZENABLE},{NV_PGRAPH_CONTROL_0,NV_PGRAPH_CONTROL_0_ZFUNC},{NV_PGRAPH_CONTROL_0,NV_PGRAPH_CONTROL_0_ZWRITEENABLE},
  {NV_PGRAPH_CONTROL_0,NV_PGRAPH_CONTROL_0_RED_WRITE_ENABLE},{NV_PGRAPH_CONTROL_0,NV_PGRAPH_CONTROL_0_GREEN_WRITE_ENABLE},
  {NV_PGRAPH_CONTROL_0,NV_PGRAPH_CONTROL_0_BLUE_WRITE_ENABLE},{NV_PGRAPH_CONTROL_0,NV_PGRAPH_CONTROL_0_ALPHA_WRITE_ENABLE},
  {NV_PGRAPH_CONTROL_1,NV_PGRAPH_CONTROL_1_STENCIL_TEST_ENABLE},{NV_PGRAPH_CONTROL_1,NV_PGRAPH_CONTROL_1_STENCIL_FUNC},{NV_PGRAPH_CONTROL_1,NV_PGRAPH_CONTROL_1_STENCIL_REF},
  {NV_PGRAPH_CONTROL_1,NV_PGRAPH_CONTROL_1_STENCIL_MASK_READ},{NV_PGRAPH_CONTROL_1,NV_PGRAPH_CONTROL_1_STENCIL_MASK_WRITE},
  {NV_PGRAPH_CONTROL_2,NV_PGRAPH_CONTROL_2_STENCIL_OP_FAIL},{NV_PGRAPH_CONTROL_2,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZFAIL},{NV_PGRAPH_CONTROL_2,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZPASS},
  {NV_PGRAPH_ZOFFSETBIAS,0x3f800000},{NV_PGRAPH_ZOFFSETFACTOR,0x3f800000}};
 PGRAPHVkState*r=p->vk_renderer_state;uint32_t seed=2463534242u;unsigned walked=0,made=0,draws=0;
 for(unsigned mode=0;mode<8;mode++){
  r->motion=mode&1;r->shader_objects.draw=mode&2;r->dyn_blend=r->dyn_cull_front=!(mode&2)||(mode&4);r->shader_objects.features.depthBounds=mode&4;
  r->dyn_last.valid=false;memset(&cap,0,sizeof(cap));
  for(unsigned i=0;i<60000;i++){
   seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
   for(unsigned k=0,n=(seed>>28)&3;k<n;k++){
    unsigned c=(seed>>(5*k))%ARRAY_SIZE(change);uint32_t was=p->regs[change[c].reg];
    seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
    p->regs[change[c].reg]=(was&~change[c].bits)|(seed&change[c].bits);
    /* only what the console has */
    uint32_t b=p->regs[NV_PGRAPH_BLEND],s=p->regs[NV_PGRAPH_CONTROL_2];
    if(GET_MASK(b,NV_PGRAPH_BLEND_SFACTOR)==11||GET_MASK(b,NV_PGRAPH_BLEND_DFACTOR)==11||GET_MASK(b,NV_PGRAPH_BLEND_EQN)>6||GET_MASK(p->regs[NV_PGRAPH_CONTROL_0],NV_PGRAPH_CONTROL_0_ZFUNC)>7||GET_MASK(p->regs[NV_PGRAPH_CONTROL_1],NV_PGRAPH_CONTROL_1_STENCIL_FUNC)>7||
       !GET_MASK(s,NV_PGRAPH_CONTROL_2_STENCIL_OP_FAIL)||GET_MASK(s,NV_PGRAPH_CONTROL_2_STENCIL_OP_FAIL)>8||
       !GET_MASK(s,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZFAIL)||GET_MASK(s,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZFAIL)>8||
       !GET_MASK(s,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZPASS)||GET_MASK(s,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZPASS)>8)p->regs[change[c].reg]=was;
   }
   if(!(seed&0xfff)){p->clearing=true;emit_dynamic_state(p,false);p->clearing=false;memset(&cap,0xA5,sizeof(cap));cap.bounds=0;}
   topology=(seed>>12&15)?topology:(seed>>16&1)?VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
   calls=0;emit_dynamic_state(p,false);made+=calls;draws++;
   struct Capture has=cap;__typeof__(r->dyn_last) last=r->dyn_last;
   memset(&cap,0,sizeof(cap));if(!r->motion){cap.mv_eq=has.mv_eq;cap.mv_write=has.mv_write;cap.mv_blend=has.mv_blend;}
   calls=0;emit_dynamic_state(p,true);walked+=calls;
   assert(!memcmp(&has,&cap,sizeof(cap)));
   r->dyn_last=last;
  }
 }
 assert(made*8<walked);
 printf("Dynamic state kept from draw to draw: %u draws, %u commands where setting all takes %u PASS\n",draws,made,walked);
}
static uint32_t put(uint32_t v,uint32_t mask){return (v<<__builtin_ctz(mask))&mask;}
int main(void){
 static PGRAPHState p;PGRAPHVkState r={0};p.vk_renderer_state=&r;r.shader_objects.draw=true;r.shader_binding=&p;p.surface_shape.color_format=8;
 unsigned cases=0;float bias=-2.5f,factor=-2;static __typeof__(*r.zeta_binding) zeta;r.zeta_binding=&zeta;p.surface_shape.zeta_format=NV097_SET_SURFACE_FORMAT_ZETA_Z24S8;memcpy(&p.regs[NV_PGRAPH_ZOFFSETBIAS],&bias,4);memcpy(&p.regs[NV_PGRAPH_ZOFFSETFACTOR],&factor,4);
 for(unsigned flags=0;flags<64;flags++)for(unsigned z=0;z<8;z++)for(unsigned op=1;op<=8;op++)for(unsigned sf=0;sf<16;sf++){
  if(sf==11){continue;}
  unsigned df=(sf+3)%16;if(df==11)df=1;unsigned equation=sf%7;
  uint32_t c0=put(z,NV_PGRAPH_CONTROL_0_ZFUNC)|((flags&1)?NV_PGRAPH_CONTROL_0_ZENABLE:0)|((flags&2)?NV_PGRAPH_CONTROL_0_ZWRITEENABLE:0)|NV_PGRAPH_CONTROL_0_RED_WRITE_ENABLE|NV_PGRAPH_CONTROL_0_BLUE_WRITE_ENABLE;
  uint32_t c1=put(7-z,NV_PGRAPH_CONTROL_1_STENCIL_FUNC)|put(0xa3,NV_PGRAPH_CONTROL_1_STENCIL_MASK_READ)|put(0x5e,NV_PGRAPH_CONTROL_1_STENCIL_MASK_WRITE)|put(0x72,NV_PGRAPH_CONTROL_1_STENCIL_REF)|((flags&4)?NV_PGRAPH_CONTROL_1_STENCIL_TEST_ENABLE:0);
  uint32_t c2=put(op,NV_PGRAPH_CONTROL_2_STENCIL_OP_FAIL)|put(9-op,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZFAIL)|put(op,NV_PGRAPH_CONTROL_2_STENCIL_OP_ZPASS);
  unsigned cull=(flags>>4)&3;uint32_t setup=put(cull,NV_PGRAPH_SETUPRASTER_CULLCTRL)|((flags&8)?NV_PGRAPH_SETUPRASTER_CULLENABLE:0)|((flags&16)?NV_PGRAPH_SETUPRASTER_FRONTFACE:0);
  bool offset=sf&1,wide=op&1;if(offset)setup|=NV_PGRAPH_SETUPRASTER_POFFSETFILLENABLE;zeta.host_fmt.vk_format=wide?VK_FORMAT_D32_SFLOAT_S8_UINT:VK_FORMAT_D24_UNORM_S8_UINT;
  p.regs[NV_PGRAPH_CONTROL_0]=c0;p.regs[NV_PGRAPH_CONTROL_1]=c1;p.regs[NV_PGRAPH_CONTROL_2]=c2;p.regs[NV_PGRAPH_SETUPRASTER]=setup;p.regs[NV_PGRAPH_BLENDCOLOR]=0xa35e7219;
  p.regs[NV_PGRAPH_BLEND]=put(sf,NV_PGRAPH_BLEND_SFACTOR)|put(df,NV_PGRAPH_BLEND_DFACTOR)|put(equation,NV_PGRAPH_BLEND_EQN)|((flags&32)?NV_PGRAPH_BLEND_EN:0);
  r.shader_objects.features.depthBounds=flags&1;r.dyn_blend=r.dyn_cull_front=false;memset(&cap,0,sizeof(cap));seen=0;calls=0;emit_dynamic_state(&p,true);
  assert(seen==(0x1ffffull&~((flags&1)?0:1ull<<5)));
  assert(cap.cull==((flags&8)?pgraph_cull_face_vk_map[cull]:VK_CULL_MODE_NONE)&&cap.front==((flags&16)?VK_FRONT_FACE_COUNTER_CLOCKWISE:VK_FRONT_FACE_CLOCKWISE));
  assert(cap.write==(VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_B_BIT)&&cap.blend==!!(flags&32)&&cap.depth==!!(flags&1)&&cap.depthwrite==!!(flags&2)&&cap.compare==(VkCompareOp)z&&cap.stencil==!!(flags&4));
  assert(cap.eq.srcColorBlendFactor==pgraph_blend_factor_vk_map[sf]&&cap.eq.dstColorBlendFactor==pgraph_blend_factor_vk_map[df]&&cap.eq.colorBlendOp==pgraph_blend_equation_vk_map[equation]);
  assert(cap.eq.srcAlphaBlendFactor==cap.eq.srcColorBlendFactor&&cap.eq.dstAlphaBlendFactor==cap.eq.dstColorBlendFactor&&cap.eq.alphaBlendOp==cap.eq.colorBlendOp);
  assert(cap.readmask==0xa3&&cap.writemask==0x5e&&cap.reference==0x72&&cap.topology==VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
  assert(cap.fail==((flags&4)?pgraph_stencil_op_vk_map[op]:VK_STENCIL_OP_KEEP)&&cap.zfail==((flags&4)?pgraph_stencil_op_vk_map[9-op]:VK_STENCIL_OP_KEEP)&&cap.pass==((flags&4)?pgraph_stencil_op_vk_map[op]:VK_STENCIL_OP_KEEP)&&cap.scompare==((flags&4)?(VkCompareOp)(7-z):VK_COMPARE_OP_ALWAYS));
  assert(cap.margin==(offset?(wide?-1073741824.f:-67.f):(wide?-4096.f:-64.f))&&cap.margin_slope==(offset?-65.f:-1.f));
  unsigned before=calls;emit_dynamic_state(&p,false);assert(calls==before);
  p.regs[NV_PGRAPH_CONTROL_0]^=NV_PGRAPH_CONTROL_0_ZWRITEENABLE;
  emit_dynamic_state(&p,false);assert(calls==before+1&&cap.depthwrite==!(flags&2));
  p.regs[NV_PGRAPH_CONTROL_0]^=NV_PGRAPH_CONTROL_0_ZWRITEENABLE;
  emit_dynamic_state(&p,false);assert(calls==before+2&&cap.depthwrite==!!(flags&2));
  emit_dynamic_state(&p,true);assert(calls==before*2+2);
  p.regs[NV_PGRAPH_ZOFFSETFACTOR]=0;emit_dynamic_state(&p,false);assert(calls==before*2+(offset?3:2)&&cap.margin_slope==-1.f);memcpy(&p.regs[NV_PGRAPH_ZOFFSETFACTOR],&factor,4);emit_dynamic_state(&p,true);
  before=calls;p.clearing=true;emit_dynamic_state(&p,true);assert(calls==before&&!r.dyn_last.valid);p.clearing=false;cases++;
 }
 printf("Shader-object dynamic state: %u actual-emitter depth/stencil/blend/cull/caching/utility schedules PASS\n",cases);walk(&p);return 0;
}
