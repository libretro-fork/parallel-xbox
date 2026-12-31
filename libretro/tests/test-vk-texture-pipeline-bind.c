/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Actual begin_draw/end_draw against command/ownership transport counters. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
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
 struct {bool valid;float line_width;bool line_width_known;VkPipeline pipeline;VkExtent2D viewport;VkRect2D scissor;}dyn_last;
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
/* what the command buffer has, by the commands it got */
static struct {VkPipeline pipeline;VkViewport viewport;VkRect2D scissor;float line;bool dynamic;}has;
static unsigned trash_calls,widths;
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
static void vkCmdBindPipeline(VkCommandBuffer c,VkPipelineBindPoint p,VkPipeline v){(void)c;(void)p;assert(v);pipelines++;has.pipeline=v;}
static void pgraph_apply_scaling_factor(PGRAPHState *p,unsigned *a,unsigned *b){*a*=p->surface_scale_factor;*b*=p->surface_scale_factor;}
static void pgraph_apply_anti_aliasing_factor(PGRAPHState *p,unsigned *a,unsigned *b){(void)p;(void)a;(void)b;}
static void vkCmdSetViewport(VkCommandBuffer c,unsigned f,unsigned n,const VkViewport *v){(void)c;assert(!f&&n==1);has.viewport=*v;viewports++;}
static void vkCmdSetScissor(VkCommandBuffer c,unsigned f,unsigned n,const VkRect2D *s){(void)c;assert(!f&&n==1);has.scissor=*s;scissors++;}
static float clamp_line_width_to_device_limits(PGRAPHState *p,float w){(void)p;return w;}
static void vkCmdSetLineWidth(VkCommandBuffer c,float w){(void)c;assert(w>0);has.line=w;widths++;}
static void emit_dynamic_state(PGRAPHState *p,bool forced){p->vk_renderer_state->dyn_last.valid=!p->clearing;(void)forced;dynamics++;}
static void emit_dynamic_vertex_input(PGRAPHState *p){(void)p;}
static void bind_descriptor_sets(PGRAPHState *p){(void)p;descriptors++;}
static void push_vertex_attr_values(PGRAPHState *p){(void)p;}
/* PRODUCTION */
static void check(PGRAPHState *p){
 PGRAPHVkState *r=p->vk_renderer_state;unsigned k=p->surface_scale_factor;
 assert(has.pipeline==r->pipeline_binding->pipeline);
 assert(has.viewport.width==p->surface_binding_dim.width*k&&has.viewport.height==p->surface_binding_dim.height*k&&has.viewport.maxDepth==1);
 assert(has.scissor.offset.x==(int)(p->surface_shape.clip_x*k)&&has.scissor.extent.width==p->surface_shape.clip_width*k&&has.scissor.extent.height==p->surface_shape.clip_height*k);
 if(r->pipeline_binding->has_dynamic_line_width)assert(has.line==p->line_width/8.f*k);
}
static void draw(PGRAPHState *p){
 PGRAPHVkState *r=p->vk_renderer_state;begin_draw(p);
 if(!p->clearing||clear_color)check(p);
 if(!r->pipeline_binding->has_dynamic_line_width)has.line=-1; /* its own */
 if(p->clearing&&clear_color)has.scissor.extent.width=7; /* the clear's rectangle */
 end_draw(p);
}
/* A new command buffer has nothing */
static void rotate(PGRAPHVkState *r){memset(&has,0xA5,sizeof(has));r->in_render_pass=false;r->dyn_last.valid=r->vi_last.valid=false;}
int main(void){
 PipelineBinding binding={.pipeline=(VkPipeline)(uintptr_t)1},line={.pipeline=(VkPipeline)(uintptr_t)2,.has_dynamic_line_width=true},wire={.pipeline=(VkPipeline)(uintptr_t)3,.has_dynamic_line_width=true},wipe={.pipeline=(VkPipeline)(uintptr_t)4};
 PGRAPHVkState r={.in_command_buffer=true,.pipeline_binding=&binding};
 PGRAPHState p={.vk_renderer_state=&r,.surface_scale_factor=2,.line_width=8,.surface_binding_dim={640,480},.surface_shape={0,0,640,480}};
 /* One recording: the first draw sets all, the next ones nothing, passes that
  * end between them or not. */
 rotate(&r);
 for(unsigned i=0;i<8;i++){if(i&1)r.in_render_pass=false;p.draw_time=i;draw(&p);if(i&1)assert(binding.draw_time==i);}
 assert(pipelines==1&&viewports==1&&scissors==1&&descriptors==8&&dynamics==8&&passes==5);
 /* Each recording starts with nothing, and says when the pipeline was used */
 for(unsigned slot=0;slot<4;slot++){
  rotate(&r);p.draw_time=10+slot;draw(&p);
  assert(pipelines==slot+2&&viewports==pipelines&&scissors==pipelines);
  assert(binding.draw_time==p.draw_time);
 }
 /* The same pipeline chosen again is not bound again; its use counts */
 r.pipeline_binding_changed=true;p.draw_time=20;draw(&p);assert(pipelines==5&&binding.draw_time==20);r.pipeline_binding_changed=false;
 /* Both query mechanisms cause proper scope edges */
 for(unsigned host=0;host<2;host++){
  r.host_query_reset=host;r.query_in_flight=false;r.new_query_needed=true;r.in_render_pass=false;p.zpass_pixel_count_enable=true;
  draw(&p);assert(r.query_in_flight);p.zpass_pixel_count_enable=false;unsigned before=passes;draw(&p);assert(passes==before+(host?0:1));
 }
 assert(pipelines==5&&queries==2);
 /* A clear's pipeline has states of its own: all is set again after it */
 p.clearing=true;r.pipeline_binding=&wipe;draw(&p);assert(pipelines==6&&!r.in_render_pass);
 p.clearing=false;r.pipeline_binding=&binding;r.pipeline_binding_changed=true;draw(&p);r.pipeline_binding_changed=false;assert(pipelines==7&&viewports==6&&scissors==6);
 /* A width is kept from one line pipeline to the next, not past another */
 r.pipeline_binding=&line;r.pipeline_binding_changed=true;draw(&p);r.pipeline_binding=&wire;draw(&p);assert(widths==1);
 r.pipeline_binding=&binding;draw(&p);r.pipeline_binding=&line;draw(&p);assert(widths==2&&viewports==6);
 r.pipeline_binding_changed=false;p.line_width=16;draw(&p);assert(widths==3);
 /* Depth-only and optional object draws keep their specialized consumers. */
 clear_color=false;p.clearing=true;unsigned before=pipelines;draw(&p);assert(pipelines==before&&!r.dyn_last.valid&&!r.vi_last.valid);
 p.clearing=false;clear_color=true;r.shader_objects.draw=true;begin_draw(&p);end_draw(&p);assert(object_binds==1&&pipelines==before);
 r.shader_objects.draw=false;draw(&p);assert(pipelines==before+1);
 /* Any order of all that */
 PipelineBinding *all[]={&binding,&line,&wire};uint32_t seed=1;unsigned drawn=0;before=pipelines+viewports+scissors;
 for(unsigned i=0;i<200000;i++){
  seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;
  if(!(seed&255))rotate(&r);
  if(!(seed>>8&15))r.in_render_pass=false;
  if(!(seed>>12&31)){p.surface_binding_dim.width=(seed>>20&1)?640:512;p.surface_shape.clip_width=(seed>>21&1)?640:100;p.surface_shape.clip_x=seed>>22&1;r.in_render_pass=false;}
  if(!(seed>>17&7))p.line_width=8+(seed>>24&7);
  PipelineBinding *was=r.pipeline_binding,*now=(seed>>27&3)?was:all[seed%3];
  p.clearing=!(seed>>23&63);if(p.clearing){clear_color=seed&1;r.pipeline_binding=&wipe;draw(&p);p.clearing=false;clear_color=true;}
  r.pipeline_binding=now;r.pipeline_binding_changed=now!=was||p.clearing||(seed>>29&1);draw(&p);drawn++;
 }
 assert(pipelines+viewports+scissors-before<drawn);
 r.pipeline_binding=&binding;
 /* Eviction retires the native owner and nulls the borrowed cache node.
  * A later selector therefore cannot shortcut through recycled storage. */
 r.in_command_buffer=false;pipeline_cache_entry_post_evict(&r.pipeline_cache,&binding.node);
 assert(!r.pipeline_binding&&!binding.pipeline&&!binding.layout&&trash_calls==1);
 puts("Actual begin_draw: recordings/passes/reselection/query/clear/line width/object binding and 200000 draws in any order PASS");
}
