/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#include "qemu/lru.h"
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define NV2A_PROF_PIPELINE_NOTDIRTY 0
#define NV2A_VK_DGROUP_BEGIN(...) ((void)0)
#define NV2A_VK_DGROUP_END() ((void)0)
#define NV2A_VK_DPRINTF(...) ((void)0)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
/* TYPES */
typedef struct { unsigned identity; } ShaderModuleInfo;
typedef struct { ShaderState state; struct {uint64_t hash;} node; bool shader_object_route; struct {ShaderModuleInfo *module_info;} vsh; } ShaderBinding;
typedef struct {LruNode node;PipelineKey key;} PipelineBinding;
typedef struct {
 PipelineBinding *pipeline_binding; ShaderBinding *shader_binding;
 Lru pipeline_cache;
 bool sibling_retry;
 bool dyn_blend,dyn_cull_front,dyn_vertex_input,shader_bindings_changed,texture_bindings_changed,ahead_valid,pipeline_binding_changed;
 struct {bool enabled,draw;} shader_objects;
 VkVertexInputBindingDescription vertex_binding_descriptions[16];
 VkVertexInputAttributeDescription vertex_attribute_descriptions[16];
 unsigned num_active_vertex_binding_descriptions,num_active_vertex_attribute_descriptions;
} PGRAPHVkState;
struct PGRAPHState { bool program_data_dirty; PGRAPHVkState *vk_renderer_state;struct{unsigned color_format;}surface_shape;};
typedef struct {PGRAPHState pgraph;} NV2AState;
static unsigned key_paths,texture_calls,shader_calls,clears;static bool next_shader_change,next_texture_change=true;
static unsigned lookup_calls,initializers;
static LruNode *count_lookup(Lru *l,uint64_t h,const void *k){lookup_calls++;return lru_lookup(l,h,k);}
#define lru_lookup count_lookup
static void init_key(Lru *l,LruNode *n,const void *k){(void)l;initializers++;memcpy(&container_of(n,PipelineBinding,node)->key,k,sizeof(PipelineKey));}
static bool compare_key(Lru *l,LruNode *n,const void *k){(void)l;return memcmp(&container_of(n,PipelineBinding,node)->key,k,sizeof(PipelineKey));}
static RenderPassState pass;
static uint32_t values[9];static bool dirty[9];
/* REGISTERS */
static uint32_t pgraph_reg_r(PGRAPHState *p,unsigned r){(void)p;(void)r;return values[0];}
static uint32_t pgraph_surface_blend(uint32_t v,unsigned f){(void)f;return v;}
#define PGRAPH_BLEND_STATE_MASK UINT32_MAX
static bool pgraph_is_reg_dirty(PGRAPHState *p,unsigned r){(void)p;for(unsigned i=0;i<9;i++)if(pipeline_registers[i]==r)return dirty[i];assert(0);return false;}
static void pipeline_reg_values(PGRAPHState *p,uint32_t *v){(void)p;memcpy(v,values,sizeof(values));}
static void init_render_pass_state(PGRAPHState *p,RenderPassState *s){(void)p;*s=pass;}
static unsigned pgraph_vk_ready_vertex_identity(ShaderModuleInfo *m){return m->identity;}
static void nv2a_profile_inc_counter(unsigned n){(void)n;}
static void pgraph_vk_bind_textures(NV2AState *d){texture_calls++;d->pgraph.vk_renderer_state->texture_bindings_changed=next_texture_change;}
static void pgraph_vk_bind_shaders(PGRAPHState *p){shader_calls++;p->vk_renderer_state->shader_bindings_changed=next_shader_change;}
static void pgraph_clear_dirty_reg_map(PGRAPHState *p){(void)p;clears++;memset(dirty,0,sizeof(dirty));}
static bool pending_live=true;
static const ShaderState *pgraph_vk_pending_shader_state(PGRAPHState *p,uint64_t *h){*h=77;return pending_live?&p->vk_renderer_state->shader_binding->state:NULL;}
bool pgraph_glsl_check_shader_state_dirty(PGRAPHState *p,const ShaderState *s){(void)p;(void)s;return false;}
static ShaderBinding *pgraph_vk_ready_shader_binding(PGRAPHVkState *r,const ShaderState *s,uint64_t h){(void)s;(void)h;return r->shader_binding;}
static ShaderBinding *get_shader_binding_for_state(PGRAPHVkState *r,const ShaderState *s,uint64_t h){(void)s;(void)h;return r->shader_binding;}
/* FUNCTIONS */
static unsigned cases;
static void require(bool b){assert(b);cases++;}
int main(void){
 ShaderModuleInfo module={0};ShaderBinding shader={.vsh={&module}};PipelineBinding binding={0};
 PGRAPHVkState r={.pipeline_binding=&binding,.shader_binding=&shader,.dyn_blend=true,.dyn_vertex_input=true};
 NV2AState d={.pgraph={.vk_renderer_state=&r}};PGRAPHState *pg=&d.pgraph;
 init_pipeline_key(pg,&binding.key);require(!check_pipeline_dirty(pg));
 lru_init(&r.pipeline_cache);r.pipeline_cache.init_node=init_key;r.pipeline_cache.compare_nodes=compare_key;
 PipelineKey initial_key=binding.key;
 lru_add_free(&r.pipeline_cache,&binding.node);require(lru_lookup(&r.pipeline_cache,17,&initial_key)==&binding.node);
 r.shader_bindings_changed=false;require(vk_try_pending_binding(pg));require(r.shader_bindings_changed&&r.shader_binding==&shader);r.shader_bindings_changed=false;
 pending_live=false;r.sibling_retry=true;require(!vk_try_pending_binding(pg)&&!r.sibling_retry&&pg->program_data_dirty);
 /* Every byte of every static key field is retained; no texture identity in key. */
 PipelineKey a,b;init_pipeline_key(pg,&a);r.texture_bindings_changed=true;init_pipeline_key(pg,&b);require(!memcmp(&a,&b,sizeof(a)));require(!check_pipeline_dirty(pg));
 for(size_t i=0;i<sizeof(ShaderState);i++){((unsigned char*)&shader.state)[i]^=1;init_pipeline_key(pg,&b);require(memcmp(&a,&b,sizeof(a))!=0);r.shader_bindings_changed=true;require(check_pipeline_dirty(pg));r.shader_bindings_changed=false;((unsigned char*)&shader.state)[i]^=1;}
 for(size_t i=0;i<sizeof(pass);i++){((unsigned char*)&pass)[i]^=1;require(check_pipeline_dirty(pg));((unsigned char*)&pass)[i]^=1;}
 for(unsigned i=0;i<9;i++){values[i]=1;dirty[i]=true;require(check_pipeline_dirty(pg));values[i]=0;dirty[i]=false;}
 binding.key.clear=true;require(check_pipeline_dirty(pg));binding.key.clear=false;
 r.pipeline_binding=NULL;require(check_pipeline_dirty(pg));r.pipeline_binding=&binding;
 r.dyn_vertex_input=false;r.num_active_vertex_attribute_descriptions=1;r.num_active_vertex_binding_descriptions=1;
 r.vertex_attribute_descriptions[0].format=VK_FORMAT_R32_SFLOAT;init_pipeline_key(pg,&binding.key);require(!check_pipeline_dirty(pg));
 for(size_t i=0;i<sizeof(r.vertex_attribute_descriptions[0]);i++){((unsigned char*)&r.vertex_attribute_descriptions[0])[i]^=1;require(check_pipeline_dirty(pg));((unsigned char*)&r.vertex_attribute_descriptions[0])[i]^=1;}
 for(size_t i=0;i<sizeof(r.vertex_binding_descriptions[0]);i++){((unsigned char*)&r.vertex_binding_descriptions[0])[i]^=1;require(check_pipeline_dirty(pg));((unsigned char*)&r.vertex_binding_descriptions[0])[i]^=1;}
 r.num_active_vertex_attribute_descriptions=0;require(check_pipeline_dirty(pg));r.num_active_vertex_attribute_descriptions=1;
 r.dyn_vertex_input=true;r.vertex_attribute_descriptions[0].format=VK_FORMAT_R16_SFLOAT;require(!check_pipeline_dirty(pg));r.dyn_vertex_input=false;r.vertex_attribute_descriptions[0].format=VK_FORMAT_R32_SFLOAT;
 dirty[0]=true;require(!check_pipeline_dirty(pg));dirty[0]=false;
 module.identity=7;init_pipeline_key(pg,&b);require(b.prepared_vertex==7);module.identity=0;
 /* Actual create_pipeline prefix still binds both dependencies before shortcut. */
 r.sibling_retry=true;r.pipeline_binding_changed=true;
 create_pipeline(pg);require(key_paths==0&&texture_calls==1&&shader_calls==1&&clears==1);require(!r.sibling_retry&&!r.pipeline_binding_changed);
 next_texture_change=false;r.sibling_retry=true;r.pipeline_binding_changed=true;create_pipeline(pg);require(r.sibling_retry&&r.pipeline_binding_changed);next_texture_change=true;
 for(unsigned texture=0;texture<2;texture++){for(unsigned retry=0;retry<2;retry++){for(unsigned changed=0;changed<2;changed++){
  next_texture_change=texture;r.sibling_retry=retry;r.pipeline_binding_changed=changed;create_pipeline(pg);
  require(r.sibling_retry==(texture?false:(bool)retry));require(r.pipeline_binding_changed==(texture?false:(bool)changed));
 }}}
 next_texture_change=true;
 /* Real LRU pressure: intervening different-bin and colliding-key work must
  * retain exactly the same ordering as the parent's ready-hit lookup. */
 PipelineBinding other[2]={0};
 for(unsigned i=0;i<2;i++){
  lru_add_free(&r.pipeline_cache,&other[i].node);PipelineKey k=binding.key;k.regs[8]=i+100;
  require(lru_lookup(&r.pipeline_cache,i?17:18,&k)==&other[i].node);
  require(QTAILQ_FIRST(&r.pipeline_cache.global)==&other[i].node);
  unsigned before=initializers;lookup_calls=0;create_pipeline(pg);
  require(lookup_calls==1&&initializers==before);
  require(QTAILQ_FIRST(&r.pipeline_cache.global)==&binding.node);
  require(QTAILQ_FIRST(&r.pipeline_cache.bins[17])==&binding.node);
  /* Parent touch from this state is an exact no-op on both list orders. */
  LruNode *next=QTAILQ_NEXT(&binding.node,next_global),*bin_next=QTAILQ_NEXT(&binding.node,next_bin);
  require(lru_lookup(&r.pipeline_cache,binding.node.hash,&binding.key)==&binding.node);
  require(next==QTAILQ_NEXT(&binding.node,next_global)&&bin_next==QTAILQ_NEXT(&binding.node,next_bin));
  lookup_calls=0;create_pipeline(pg);require(!lookup_calls&&initializers==before);
 }
 require(lru_try_evict_one(&r.pipeline_cache)==&other[0].node);require(lru_is_node_in_use(&r.pipeline_cache,&binding.node));
 next_shader_change=true;create_pipeline(pg);require(key_paths==1);next_shader_change=false;
 r.ahead_valid=true;create_pipeline(pg);require(key_paths==2);r.ahead_valid=false;
 binding.key.clear=true;create_pipeline(pg);require(key_paths==3);binding.key.clear=false;
 r.pipeline_binding=NULL;create_pipeline(pg);require(key_paths==4);r.pipeline_binding=&binding;
 r.shader_objects.enabled=true;shader.shader_object_route=true;create_pipeline(pg);require(key_paths==4&&!r.pipeline_binding_changed);
 printf("Texture-only pipeline: %u actual key/dirty/prefix checks PASS\n",cases);return 0;
}
