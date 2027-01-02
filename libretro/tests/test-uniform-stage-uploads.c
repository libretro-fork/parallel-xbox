/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "hw/xbox/nv2a/pgraph/spv/reads.h"
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define ROUND_UP(n,a) (((n)+(a)-1)&~((a)-1))
#define PGRAPH_VK_SLOTS 2
#define BUFFER_UNIFORM_STAGING 0
#define BUFFER_UNIFORM 0
#define VK_FINISH_REASON_NEED_BUFFER_SPACE 1
#define VK_READY_GEOMETRY_BYTES 32
typedef uint64_t VkDeviceSize;
typedef struct {size_t total_size;void *allocation;} ShaderUniformLayout;
/* INPUTS */
typedef struct ShaderModuleInfo {uint64_t uniform_epoch;bool uniform_valid;UniformInputs uniform_inputs;unsigned ready_vertex_index,ready_fragment_index;ShaderUniformLayout uniforms;VkDeviceSize uniform_staged_offset;uint64_t uniform_staged_epoch;bool uniform_staged_valid;SpvReads reads;} ShaderModuleInfo;
typedef struct {struct{ShaderModuleInfo *module_info;int uniform_locs[1];}vsh,psh;struct{int vsh;}state;} ShaderBinding;
typedef struct {size_t buffer_offset,buffer_size;uint64_t buffer;} StorageBuffer;
/* no textures here: a set for each buffer and pair of sizes */
typedef struct {uint64_t buffer;VkDeviceSize sizes[3];} DescriptorSetKey;
typedef struct {bool motion;StorageBuffer storage_buffers[1];uint64_t uniform_upload_epoch,uniform_epoch;unsigned uniforms_changed;bool shader_bindings_changed,texture_bindings_changed,has_gs_ubo_binding;int descriptor_sets[32],descriptor_set_index,descriptor_set_base,descriptor_set_bound;bool in_command_buffer;ShaderBinding *shader_binding;struct{struct{size_t minUniformBufferOffsetAlignment;}limits;}device_props;size_t uniform_buffer_offsets[3];uint64_t descriptor_uniform_buffer;VkDeviceSize descriptor_uniform_sizes[3];const ShaderModuleInfo *uni_last_pushed[3];struct{int values;}vsh_uni_src;uint8_t gpu[512];unsigned copies[2],finishes;} PGRAPHVkState;
typedef struct {PGRAPHVkState *vk_renderer_state;} PGRAPHState;
typedef struct {int v;float texScale[4];} PshUniformValues;
static const int VshUniformInfo[1]={0},PshUniformInfo[1]={0};
static const int8_t pgraph_vsh_uniform_section[1]={0};
enum {VshUniform__COUNT=1,PshUniform__COUNT=1};
static bool pending[2];static unsigned fills[2],applied[2];static uint32_t inputs[2];
static void pgraph_vsh_uniform_source_refresh(PGRAPHState*p,void*s,void*v,void*l,bool live){fills[0]+=live;}
static void pgraph_vsh_uniform_inputs(PGRAPHState*p,void*s,void*l,UniformInputs*in){in->n=0;uniform_input(in,inputs[0]);}
static void pgraph_psh_uniform_inputs(PGRAPHState*p,void*l,UniformInputs*in){if(pending[1])inputs[1]++;in->n=0;uniform_input(in,inputs[1]);}
static void pgraph_glsl_set_psh_uniform_values(PGRAPHState*p,int*l,PshUniformValues*v){memset(v,0,sizeof(*v));fills[1]++;}
static float scale=1;
static void set_psh_texscale_values(PGRAPHState*p,PshUniformValues*v){for(unsigned i=0;i<4;i++)v->texScale[i]=scale;}
static bool vk_apply_uniform_updates(PGRAPHVkState*r,ShaderUniformLayout*l,const int*i,int*loc,void*values,size_t n,ShaderModuleInfo*m,const int8_t*sections,bool live)
{unsigned stage=m==r->shader_binding->psh.module_info;bool changed=pending[stage];applied[stage]++;m->uniform_valid=true;m->uniform_epoch=r->uniform_epoch;if(stage)assert(((const PshUniformValues*)values)->texScale[3]==scale);if(changed)((ShaderModuleInfo*)m)->uniform_staged_valid=false;return changed;}
static bool pgraph_vk_buffer_has_space_for(PGRAPHState*p,int index,VkDeviceSize n,size_t align)
{StorageBuffer*b=&p->vk_renderer_state->storage_buffers[index];return ROUND_UP(b->buffer_offset,align)+n<=b->buffer_size;}
static void pgraph_vk_finish(PGRAPHState*p,int reason)
{PGRAPHVkState*r=p->vk_renderer_state;r->finishes++;r->storage_buffers[0].buffer_offset=0;r->in_command_buffer=false;memset(r->gpu,0xcd,sizeof(r->gpu));}
static void pgraph_vk_ensure_command_buffer(PGRAPHState*p)
{PGRAPHVkState*r=p->vk_renderer_state;if(!r->in_command_buffer){r->in_command_buffer=true;r->descriptor_set_index=r->descriptor_set_base=0;}}
/* Sets found again are test-vk-geometry-descriptors': none here */
static void descriptor_set_key(const PGRAPHVkState*r,ShaderUniformLayout*const l[3],unsigned n,DescriptorSetKey*k)
{memset(k,0,sizeof(*k));k->buffer=r->storage_buffers[0].buffer;for(unsigned i=0;i<n;i++)k->sizes[i]=l[i]->total_size;}
static unsigned descriptor_set_hash(const DescriptorSetKey*k){return 0;}
static int descriptor_set_find(const PGRAPHVkState*r,const DescriptorSetKey*k,unsigned h){return -1;}
/* (with every light: test-vsh-lit-reads has the rest) */
static const SpvReads*vsh_reads(const ShaderBinding*b){return&b->vsh.module_info->reads;}
/* A stage's block is copied by what the stage reads of it: all, here
 * (test-spv-reads has the rest) */
static void counted_copy(PGRAPHVkState*r,const SpvReads*reads,void*to,const void*from)
{const ShaderModuleInfo*psh=r->shader_binding->psh.module_info;bool fragment=from==psh->uniforms.allocation;assert(reads==(fragment?&psh->reads:&r->shader_binding->vsh.module_info->reads));spv_reads_copy(reads,to,from);r->copies[fragment]++;}
#define spv_reads_copy(reads,to,from) counted_copy(r,reads,to,from)
/* This fixture retains the ordinary upload corpus. The prepared transport's
 * actual owner/writer/rotation paths are checked by test-vk-ready-vertex. These
 * typed dependencies reject accidental entry into that separate route. */
static inline VkDeviceSize pgraph_vk_ready_vertex_upload_extent(PGRAPHVkState*r,ShaderModuleInfo*m)
{assert(!m->ready_vertex_index);return m->uniforms.total_size;}
static inline VkDeviceSize pgraph_vk_reserve_buffer(PGRAPHState*p,int i,VkDeviceSize size,VkDeviceSize align,void**destination)
{PGRAPHVkState*r=p->vk_renderer_state;StorageBuffer*b=&r->storage_buffers[i];size_t at=ROUND_UP(b->buffer_offset,align);assert(at+size<=b->buffer_size);b->buffer_offset=at+size;*destination=r->gpu+at;return at;}
static inline void pgraph_vk_ready_vertex_upload(PGRAPHState*p,ShaderModuleInfo*m,void*destination)
{assert(false);}
static inline bool vk_motion_uniforms(PGRAPHState*p,ShaderBinding*b,bool c){(void)p;(void)b;(void)c;return false;} /* no upscaler */
static inline bool vk_ready_vertex_parameters(PGRAPHState*p,ShaderBinding*b)
{assert(!b->vsh.module_info->ready_vertex_index);return false;}
/* This ordinary-stage corpus must not enter the separately tested prepared
 * FS owner/suffix route. Keep its actual typed dependency and assert it dormant. */
static inline bool vk_ready_fragment_parameters(const ShaderBinding*b)
{assert(!b->psh.module_info->ready_fragment_index);return false;}
/* Retain this fixture's ordinary two-stage corpus. The separate prepared-GS
 * transport fixture exercises its third offset, snapshots and fallback ABI. */
static inline ShaderModuleInfo *vk_ready_geometry_uniform_owner(PGRAPHVkState*r,ShaderBinding*b)
{static ShaderModuleInfo unused;assert(!r->has_gs_ubo_binding);return &unused;}
static inline bool vk_ready_geometry_parameters(PGRAPHState*p,ShaderBinding*b)
{assert(!p->vk_renderer_state->has_gs_ubo_binding);return false;}
/* PRODUCTION */
static uint32_t seed=17;
static uint32_t rnd(void){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;}
int main(void)
{
 uint8_t blocks[4][51];ShaderModuleInfo mods[4]={0};for(unsigned i=0;i<4;i++){memset(blocks[i],i+1,sizeof(blocks[i]));mods[i].uniforms=(ShaderUniformLayout){i%2?51:19,blocks[i]};mods[i].reads=(SpvReads){1,{{0,i%2?51:19}}};}
 ShaderBinding b={.vsh.module_info=&mods[0],.psh.module_info=&mods[1]};
 PGRAPHVkState r={.in_command_buffer=true,.shader_binding=&b,.device_props.limits.minUniformBufferOffsetAlignment=16,.storage_buffers={{0,512,1}}};PGRAPHState pg={&r};
 /* The values of the same inputs are worked out and compared once, for each
  * module; others, another scale and a loaded state have it done again. */
 #define DONE(v,p) (fills[0]==(v)&&fills[1]==(p)&&applied[1]==(p))
 update_shader_uniforms_tracked(&pg);assert(DONE(1,1));update_shader_uniforms_tracked(&pg);assert(DONE(1,1)&&applied[0]==2);
 inputs[0]++;update_shader_uniforms_tracked(&pg);assert(DONE(2,1));inputs[1]++;update_shader_uniforms_tracked(&pg);assert(DONE(2,2));
 scale=2;update_shader_uniforms_tracked(&pg);assert(DONE(2,3));r.uniform_epoch++;update_shader_uniforms_tracked(&pg);assert(DONE(3,4));
 b.vsh.module_info=&mods[2];b.psh.module_info=&mods[3];update_shader_uniforms_tracked(&pg);assert(DONE(4,5));
 b.vsh.module_info=&mods[0];b.psh.module_info=&mods[1];update_shader_uniforms_tracked(&pg);assert(DONE(4,5));
 mods[1].uniform_valid=false;update_shader_uniforms_tracked(&pg);assert(DONE(4,6));update_shader_uniforms_tracked(&pg);assert(DONE(4,6));
 pending[0]=pending[1]=false;update_shader_uniforms_tracked(&pg);assert(r.uniforms_changed==3);pgraph_vk_update_descriptor_sets(&pg);assert(r.copies[0]==1&&r.copies[1]==1);
 /* Mutating only one stage must not duplicate its unchanged partner. */
 for(unsigned stage=0;stage<2;stage++){
  pending[0]=pending[1]=false;pending[stage]=true;blocks[stage][0]++;
  unsigned old=r.copies[1-stage];size_t offset=r.uniform_buffer_offsets[1-stage];
  update_shader_uniforms_tracked(&pg);assert(r.uniforms_changed==(1u<<stage));pgraph_vk_update_descriptor_sets(&pg);
  assert(r.copies[1-stage]==old&&r.uniform_buffer_offsets[1-stage]==offset);
  assert(r.descriptor_set_index==1); /* offsets change without new sets */
 }
 /* A -> B -> A within one staging generation reuses both old offsets.
  * A later mutation appends, preserving bytes earlier draws still read. */
 size_t snapshot[2]={r.uniform_buffer_offsets[0],r.uniform_buffer_offsets[1]};
 b.vsh.module_info=&mods[2];b.psh.module_info=&mods[3];pending[0]=pending[1]=false;r.shader_bindings_changed=true;
 update_shader_uniforms_tracked(&pg);pgraph_vk_update_descriptor_sets(&pg);
 assert(r.descriptor_set_index==1); /* same ranges, new modules, same set */
 unsigned oldcopies[2]={r.copies[0],r.copies[1]};
 b.vsh.module_info=&mods[0];b.psh.module_info=&mods[1];
 update_shader_uniforms_tracked(&pg);pgraph_vk_update_descriptor_sets(&pg);
 assert(r.copies[0]==oldcopies[0]&&r.copies[1]==oldcopies[1]);
 assert(r.descriptor_set_index==1);
 assert(r.uniform_buffer_offsets[0]==snapshot[0]&&r.uniform_buffer_offsets[1]==snapshot[1]);
 r.shader_bindings_changed=false;
 uint8_t prior=r.gpu[snapshot[0]];blocks[0][0]++;pending[0]=true;
 update_shader_uniforms_tracked(&pg);pgraph_vk_update_descriptor_sets(&pg);
 assert(r.uniform_buffer_offsets[0]!=snapshot[0]&&r.gpu[snapshot[0]]==prior);
 assert(r.gpu[r.uniform_buffer_offsets[0]]==blocks[0][0]);
 assert(r.uniform_buffer_offsets[1]==snapshot[1]);
 VkDeviceSize save=mods[0].uniform_staged_offset;
 mods[0].uniform_staged_offset=UINT64_MAX;assert(!uniform_snapshot_valid(&r,&mods[0]));
 mods[0].uniform_staged_offset=save;
 VkDeviceSize oldsize=mods[0].uniforms.total_size;
 mods[0].uniforms.total_size=UINT64_MAX;assert(!uniform_snapshot_valid(&r,&mods[0]));
 mods[0].uniforms.total_size=oldsize;
 /* Exhausted descriptors must not force a finish for uniform-only draws. */
 r.descriptor_set_index=16;pending[0]=true;pending[1]=false;
 unsigned finishes=r.finishes;
 update_shader_uniforms_tracked(&pg);pgraph_vk_update_descriptor_sets(&pg);
 assert(r.descriptor_set_index==16&&r.finishes==finishes);
 /* A shader-only switch with matching ranges also leaves a full slot alone. */
 b.vsh.module_info=&mods[2];b.psh.module_info=&mods[3];
 pending[0]=pending[1]=false;r.shader_bindings_changed=true;
 update_shader_uniforms_tracked(&pg);pgraph_vk_update_descriptor_sets(&pg);
 assert(r.descriptor_set_index==16&&r.finishes==finishes);
 r.shader_bindings_changed=false;
 /* A texture change does need another set and must retire the full slot. */
 r.texture_bindings_changed=true;
 pgraph_vk_update_descriptor_sets(&pg);
 assert(r.finishes==finishes+1&&r.descriptor_set_index==1);
 r.texture_bindings_changed=false;
 /* Either changed range must allocate a new immutable descriptor set. */
 for(unsigned stage=0;stage<2;stage++){
  ShaderModuleInfo *m=stage?b.psh.module_info:b.vsh.module_info;
  size_t size=m->uniforms.total_size;unsigned sets=r.descriptor_set_index;
  m->uniforms.total_size--;m->reads.r[0].bytes--;m->uniform_staged_valid=false;r.uniforms_changed=1u<<stage;
  r.shader_bindings_changed=true;pgraph_vk_update_descriptor_sets(&pg);
  assert(r.descriptor_set_index==sets+1);
  assert(r.descriptor_uniform_sizes[stage]==size-1);
  m->uniforms.total_size=size;m->reads.r[0].bytes=size;m->uniform_staged_valid=false;r.uniforms_changed=1u<<stage;
  pgraph_vk_update_descriptor_sets(&pg);assert(r.descriptor_set_index==sets+2);
 }
 /* A changed backing buffer needs a new set even with identical ranges. */
 unsigned sets=r.descriptor_set_index;r.storage_buffers[0].buffer++;
 r.shader_bindings_changed=true;pgraph_vk_update_descriptor_sets(&pg);
 assert(r.descriptor_set_index==sets+1);
 r.shader_bindings_changed=false;
 /* Repeatedly switch modules, dirty either/both stages, exhaust descriptor
  * slots and upload space, and force external buffer resets. */
 for(unsigned trial=0;trial<100000;trial++){
  uint32_t choice=rnd();b.vsh.module_info=&mods[(choice&1)?2:0];b.psh.module_info=&mods[(choice&2)?3:1];
  pending[0]=choice&4;pending[1]=choice&8;
  for(unsigned stage=0;stage<2;stage++)if(pending[stage]){ShaderModuleInfo*m=stage?b.psh.module_info:b.vsh.module_info;((uint8_t*)m->uniforms.allocation)[trial%m->uniforms.total_size]++;}
  r.texture_bindings_changed=choice&16;r.shader_bindings_changed=choice&32;
  if((choice&255)==0){r.storage_buffers[0].buffer_offset=0;memset(r.gpu,0xef,sizeof(r.gpu));}
  update_shader_uniforms_tracked(&pg);pgraph_vk_update_descriptor_sets(&pg);
  assert(!r.uniforms_changed);
  ShaderUniformLayout*l[2]={&b.vsh.module_info->uniforms,&b.psh.module_info->uniforms};
  for(unsigned i=0;i<2;i++){assert(r.descriptor_uniform_sizes[i]==l[i]->total_size);assert(r.descriptor_uniform_buffer==r.storage_buffers[0].buffer);assert(r.uniform_buffer_offsets[i]%16==0);assert(memcmp(r.gpu+r.uniform_buffer_offsets[i],l[i]->allocation,l[i]->total_size)==0);}
 }
 printf("PASS: independent uniform stages, module switches, aligned capacity, external resets and descriptor exhaustion across 100000 mixed draws (%u resets)\n",r.finishes);
}
