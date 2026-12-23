/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <encodings/xxh3.h>
#include "hw/xbox/nv2a/nv2a_regs.h"
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define MIN(a,b) ((a)<(b)?(a):(b))
#define MAX(a,b) ((a)>(b)?(a):(b))
#define ctz32(m) __builtin_ctz(m)
#define NV2A_DPRINTF(...)
#define NV2A_UNIMPLEMENTED(...) assert(0)
#define VK_CHECK(x) assert((x)==VK_SUCCESS)
/* TYPES */
_Static_assert(sizeof(VkSamplerCacheKey)==24 && offsetof(VkSamplerCacheKey,cubemap)==21 && offsetof(VkSamplerCacheKey,border)==22,"memory key layout");
/* TABLES */
typedef struct {VkFormat vk_format;} VkColorFormatInfo;
typedef struct {int motion_lod_bias8;VkDevice device;VkPhysicalDeviceProperties device_props;VkPhysicalDeviceFeatures enabled_physical_device_features;VkFormatProperties texture_format_properties[66];bool custom_border_color_extension_enabled;struct{bool used;VkSamplerCacheKey key;VkSampler sampler;}sampler_cache[VK_SAMPLER_CACHE_SIZE];unsigned sampler_cache_n;} PGRAPHVkState;
typedef struct {PGRAPHVkState *vk_renderer_state;uint32_t regs[0x2000/4];} PGRAPHState;
static bool force_texture_lod0,force_quality_filtering;
static uint32_t pgraph_reg_r(PGRAPHState*p,unsigned off){assert(off/4<ARRAY_SIZE(p->regs));return p->regs[off/4];}
static bool pgraph_is_texture_enabled(PGRAPHState*p,int i){return !!(pgraph_reg_r(p,NV_PGRAPH_TEXCTL0_0+i*4)&NV_PGRAPH_TEXCTL0_0_ENABLE);}
static VkColorFormatInfo texture_vkf(PGRAPHVkState*r,unsigned f){(void)r;return (VkColorFormatInfo){f==NV097_SET_TEXTURE_FORMAT_COLOR_SZ_G8B8?VK_FORMAT_R8G8_UNORM:VK_FORMAT_R8G8B8A8_UNORM};}
static VkSamplerCreateInfo made[2048];static unsigned creates,destroys;
static VkResult vkCreateSampler(VkDevice d,const VkSamplerCreateInfo*c,const VkAllocationCallbacks*a,VkSampler*out){(void)d;(void)a;assert(creates+1<ARRAY_SIZE(made));made[++creates]=*c;made[creates].pNext=NULL;*out=(VkSampler)(uintptr_t)creates;return VK_SUCCESS;}
static void vkDestroySampler(VkDevice d,VkSampler s,const VkAllocationCallbacks*a){(void)d;(void)s;(void)a;destroys++;}
/* FUNCTIONS */
static unsigned checks;
static bool same_info(const VkSamplerCreateInfo*a,const VkSamplerCreateInfo*b){return a->sType==b->sType&&a->pNext==b->pNext&&a->flags==b->flags&&a->magFilter==b->magFilter&&a->minFilter==b->minFilter&&a->mipmapMode==b->mipmapMode&&a->addressModeU==b->addressModeU&&a->addressModeV==b->addressModeV&&a->addressModeW==b->addressModeW&&a->mipLodBias==b->mipLodBias&&a->anisotropyEnable==b->anisotropyEnable&&a->maxAnisotropy==b->maxAnisotropy&&a->compareEnable==b->compareEnable&&a->compareOp==b->compareOp&&a->minLod==b->minLod&&a->maxLod==b->maxLod&&a->borderColor==b->borderColor&&a->unnormalizedCoordinates==b->unnormalizedCoordinates;}
static TextureShape shape(PGRAPHState*p,unsigned fmt){p->regs[NV_PGRAPH_TEXFMT0/4]=fmt;p->regs[NV_PGRAPH_TEXCTL0_0/4]=0x40000000;TextureShape s=pgraph_get_texture_shape(p,0);assert(s.dimensionality==2&&s.levels==1&&s.width==8&&s.height==8&&s.min_mipmap_level==0&&s.max_mipmap_level==0);return s;}
static void pair(PGRAPHState*p,unsigned a,unsigned b,unsigned filter,bool af,bool filterable){
 PGRAPHVkState*r=p->vk_renderer_state;force_quality_filtering=af;memset(r->texture_format_properties,0,sizeof(r->texture_format_properties));
 for(unsigned i=0;i<66;i++)if(filterable)r->texture_format_properties[i].optimalTilingFeatures=VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
 TextureShape sa=shape(p,a),sb=shape(p,b);VkSampler aa=create_sampler_for_state(p,&sa,filter,0x10101,0,1),bb=create_sampler_for_state(p,&sb,filter,0x10101,0,1);
 VkSamplerCreateInfo ca=made[(uintptr_t)aa],cb=made[(uintptr_t)bb];
 if(filterable&&!af)assert(ca.maxLod==.25f&&cb.maxLod==0);
 if(filterable&&af)assert(ca.anisotropyEnable&&ca.maxAnisotropy==16&&!cb.anisotropyEnable&&cb.maxAnisotropy==1);
 for(unsigned order=0;order<2;order++){
  sampler_cache_destroy(r);unsigned before=creates;TextureShape*x=order?&sb:&sa,*y=order?&sa:&sb;
  VkSampler first=sampler_cache_get(p,x,filter,0x10101,0,1),second=sampler_cache_get(p,y,filter,0x10101,0,1);

  for(unsigned i=0;i<VK_SAMPLER_CACHE_SIZE;i++)if(r->sampler_cache[i].used)assert(((const unsigned char*)&r->sampler_cache[i].key)[23]==0);
  assert(same_info(&made[(uintptr_t)first],order?&cb:&ca)&&same_info(&made[(uintptr_t)second],order?&ca:&cb));
  assert(first!=second&&creates==before+2&&r->sampler_cache_n==2);
  for(unsigned n=0;n<8;n++){assert(sampler_cache_get(p,x,filter,0x10101,0,1)==first);assert(sampler_cache_get(p,y,filter,0x10101,0,1)==second);}
  assert(creates==before+2);checks+=18;
 }
 unsigned old_destroy=destroys;sampler_cache_destroy(r);assert(r->sampler_cache_n==0&&destroys==old_destroy+2);
}
int main(void){assert(sizeof(VkSamplerCacheKey)==24);PGRAPHVkState r={0};PGRAPHState p={.vk_renderer_state=&r};r.device_props.limits.maxSamplerAnisotropy=16;r.device_props.limits.maxSamplerLodBias=16;r.enabled_physical_device_features.samplerAnisotropy=VK_TRUE;
 for(unsigned pass=0;pass<2;pass++){unsigned supported=1-pass;
  pair(&p,0x03312888,0x0331288c,0x02010000,false,supported);pair(&p,0x03312888,0x03312880,0x02010000,false,supported);
  pair(&p,0x03310688,0x0331068c,0x02020000,true,supported);pair(&p,0x03310688,0x03310680,0x02020000,true,supported);
 }
 assert(creates&&destroys);printf("PASS sampler shape: %u cached/reference/order/repeat checks; actual shape/create/cache/reset\n",checks);return 0;}
