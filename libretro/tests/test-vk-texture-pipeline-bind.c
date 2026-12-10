/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual begin_draw/end_draw against command/ownership transport counters. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#define NV2A_PROF_PIPELINE_BIND 0
typedef struct {unsigned unused;} LruNode;
typedef struct {unsigned unused;} Lru;
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
typedef struct {LruNode node;VkPipeline pipeline;VkPipelineLayout layout;unsigned draw_time;bool has_dynamic_line_width;} PipelineBinding;
typedef struct {
 bool in_command_buffer,in_render_pass,pipeline_binding_changed,host_query_reset;
 bool query_in_flight,new_query_needed,cost_recording,dyn_vertex_input,in_draw;
 struct {bool draw,clear_draw;}shader_objects;
 struct {bool valid;float line_width;}dyn_last;
 struct {bool valid;}vi_last;
 PipelineBinding *pipeline_binding;VkCommandBuffer command_buffer;
 unsigned command_buffer_start_time;Lru pipeline_cache;
} PGRAPHVkState;
typedef struct {PGRAPHVkState *vk_renderer_state;bool clearing,zpass_pixel_count_enable;
 unsigned draw_time,line_width,surface_scale_factor;
 struct{unsigned width,height;}surface_binding_dim;
 struct{unsigned clip_x,clip_y,clip_width,clip_height;}surface_shape;
} PGRAPHState;
static unsigned pipelines,viewports,scissors,descriptors,passes,dynamics,queries,ends,object_binds;
static bool clear_color=true;
static unsigned trash_calls;
struct XemuVkTrashEntry {VkPipeline pipeline;};
static void pgraph_vk_trash_push(PGRAPHVkState *r,const struct XemuVkTrashEntry *e){(void)r;assert(e->pipeline);trash_calls++;}
static void end_render_pass(PGRAPHVkState *r){r->in_render_pass=false;ends++;}
static void begin_render_pass(PGRAPHState *p){assert(p->vk_renderer_state->in_command_buffer);p->vk_renderer_state->in_render_pass=true;passes++;}
static void vk_cost_close_recorded_queries(PGRAPHVkState *r){(void)r;}
static void xemu_cost_backend_interrupt(void){}
static void end_query(PGRAPHVkState *r){r->query_in_flight=false;}
static void begin_query(PGRAPHVkState *r){r->query_in_flight=true;r->new_query_needed=false;queries++;}
static void vk_cost_materialize(PGRAPHState *p){(void)p;}
static bool clear_needs_color_draw(PGRAPHVkState *r){(void)r;return clear_color;}
static void shader_objects_bind_clear(PGRAPHState *p){(void)p;object_binds++;}
static void shader_objects_bind_draw(PGRAPHState *p){(void)p;object_binds++;}
static void shader_objects_unbind(PGRAPHVkState *r){(void)r;}
static void nv2a_profile_inc_counter(unsigned n){(void)n;}
static void vkCmdBindPipeline(VkCommandBuffer c,VkPipelineBindPoint p,VkPipeline v){(void)c;(void)p;assert(v);pipelines++;}
static void pgraph_apply_scaling_factor(PGRAPHState *p,unsigned *a,unsigned *b){*a*=p->surface_scale_factor;*b*=p->surface_scale_factor;}
static void pgraph_apply_anti_aliasing_factor(PGRAPHState *p,unsigned *a,unsigned *b){(void)p;(void)a;(void)b;}
static void vkCmdSetViewport(VkCommandBuffer c,unsigned f,unsigned n,const VkViewport *v){(void)c;assert(!f&&n==1&&v->width==1280&&v->height==960);viewports++;}
static void vkCmdSetScissor(VkCommandBuffer c,unsigned f,unsigned n,const VkRect2D *s){(void)c;assert(!f&&n==1&&s->extent.width==1280&&s->extent.height==960);scissors++;}
static float clamp_line_width_to_device_limits(PGRAPHState *p,float w){(void)p;return w;}
static void vkCmdSetLineWidth(VkCommandBuffer c,float w){(void)c;assert(w>0);}
static void emit_dynamic_state(PGRAPHState *p,bool forced){(void)p;(void)forced;dynamics++;}
static void emit_dynamic_vertex_input(PGRAPHState *p){(void)p;}
static void bind_descriptor_sets(PGRAPHState *p){(void)p;descriptors++;}
static void push_vertex_attr_values(PGRAPHState *p){(void)p;}
/* PRODUCTION */
int main(void){
 PipelineBinding binding={.pipeline=(VkPipeline)(uintptr_t)1};
 PGRAPHVkState r={.in_command_buffer=true,.in_render_pass=true,.pipeline_binding=&binding};
 PGRAPHState p={.vk_renderer_state=&r,.surface_scale_factor=2,.line_width=8,.surface_binding_dim={640,480},.surface_shape={0,0,640,480}};
 /* The revised texture-only shortcut is false: same pass needs descriptors
  * but not redundant pipeline/viewport/scissor commands. */
 for(unsigned i=0;i<8;i++){begin_draw(&p);end_draw(&p);}
 assert(!pipelines&&!viewports&&!scissors&&descriptors==8&&dynamics==8);
 /* Command rotation/descriptor overflow/scope switch all end the old pass;
  * each new recording/pass must bind even with unchanged selection. */
 for(unsigned slot=0;slot<4;slot++){
  r.in_command_buffer=false;r.in_render_pass=false;
  r.in_command_buffer=true;p.draw_time=10+slot;begin_draw(&p);end_draw(&p);
  assert(pipelines==slot+1&&viewports==pipelines&&scissors==pipelines);
  assert(binding.draw_time==p.draw_time);
 }
 /* A real selection change still binds in an existing pass. */
 r.pipeline_binding_changed=true;begin_draw(&p);end_draw(&p);assert(pipelines==5);r.pipeline_binding_changed=false;
 /* Both query mechanisms and a clear cause proper scope/bind edges. */
 for(unsigned host=0;host<2;host++){
  r.host_query_reset=host;r.query_in_flight=false;r.new_query_needed=true;r.in_render_pass=false;p.zpass_pixel_count_enable=true;
  unsigned before=pipelines;begin_draw(&p);end_draw(&p);assert(pipelines==before+1&&r.query_in_flight);
  p.zpass_pixel_count_enable=false;before=pipelines;begin_draw(&p);end_draw(&p);assert(pipelines==before+(host?0:1));
 }
 p.clearing=true;unsigned before=pipelines;begin_draw(&p);end_draw(&p);assert(pipelines==before+1&&!r.in_render_pass);
 p.clearing=false;begin_draw(&p);end_draw(&p);assert(pipelines==before+2);
 /* Depth-only and optional object draws keep their specialized consumers. */
 clear_color=false;p.clearing=true;before=pipelines;begin_draw(&p);end_draw(&p);assert(pipelines==before&&!r.dyn_last.valid&&!r.vi_last.valid);
 p.clearing=false;clear_color=true;r.shader_objects.draw=true;begin_draw(&p);end_draw(&p);assert(object_binds==1&&pipelines==before);
 r.shader_objects.draw=false;r.in_render_pass=false;begin_draw(&p);end_draw(&p);assert(pipelines==before+1);
 assert(viewports==pipelines&&scissors==pipelines&&queries==2&&ends>0&&passes>0);
 /* Eviction retires the native owner and nulls the borrowed cache node.
  * A later selector therefore cannot shortcut through recycled storage. */
 r.in_command_buffer=false;pipeline_cache_entry_post_evict(&r.pipeline_cache,&binding.node);
 assert(!r.pipeline_binding&&!binding.pipeline&&!binding.layout&&trash_calls==1);
 puts("Actual begin_draw: same-pass/reselection/4recording transitions/query/clear/object binding PASS");
}
