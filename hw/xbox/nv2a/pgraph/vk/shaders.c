/*
 * Geforce NV2A PGRAPH Vulkan Renderer
 *
 * Copyright (c) 2024-2025 Matt Borgerson
 * Copyright (c) 2026 RÃƒÆ’Ã‚Â©da ChÃƒÆ’Ã‚Â©rif-Touil
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include "qemu/mstring.h"
#include <encodings/xxh3.h>
#include "renderer.h"
#include "ui/xemu-settings.h"
#include "hw/xbox/nv2a/pgraph/seed.h"
#include "hw/xbox/nv2a/pgraph/spv/geom.h"
#include "hw/xbox/nv2a/pgraph/spv/vsh.h"
#include "hw/xbox/nv2a/pgraph/spv/psh.h"
#include "hw/xbox/nv2a/pgraph/glsl/uniform-cache.h"
#include "hw/xbox/nv2a/pgraph/glsl/motion.h"
#include "hw/xbox/nv2a/pgraph/motion-geometry.h"
#include <encodings/xxh3.h>
#include <retro_spsc.h>
#include <retro_atomic.h>
#include <rthreads/retro_eventcount.h>

/* Borrow the immutable vertex/geometry prefix; own only the canonical
 * fragment tail. The split is on an XXH3 stripe boundary. */
enum {
    VK_SHADER_HEAD_BYTES = offsetof(ShaderState, psh) & ~63u,
    VK_SHADER_TAIL_PREFIX = offsetof(ShaderState, psh) - VK_SHADER_HEAD_BYTES,
};
typedef struct ShaderStateTail {
    uint8_t prefix[VK_SHADER_TAIL_PREFIX];
    PshState psh;
} ShaderStateTail;
typedef struct ShaderStateView {
    const ShaderState *head;
    ShaderStateTail tail;
} ShaderStateView;
_Static_assert(offsetof(ShaderStateTail, psh) == VK_SHADER_TAIL_PREFIX,
               "fragment tail must preserve state byte offsets");
_Static_assert(VK_SHADER_HEAD_BYTES + sizeof(ShaderStateTail) == sizeof(ShaderState),
               "fragment tail must cover the complete remaining state");

static inline int vk_pre_state_module_keys(const ShaderState *st,
                                            bool push_constants,
                                            ShaderModuleCacheKey *keys);
static int vk_state_module_keys(const ShaderState *st, bool push_constants,
                                ShaderModuleCacheKey *keys);
static MString *vk_module_glsl(const ShaderModuleCacheKey *key);
static ShaderSource *vk_module_spirv(const ShaderModuleCacheKey *key);
static ShaderSource *vk_spec_take_ready(const ShaderModuleCacheKey *key,
                                         uint64_t h);
static ShaderModuleInfo *vk_pre_take_prepared(const ShaderModuleCacheKey *key,
                                               uint64_t hash);
static ShaderSource *vk_pre_take_ready(const ShaderModuleCacheKey *key,
                                       uint64_t hash);

#include "hw/xbox/nv2a/pgraph/gl/ready-ff-state.h"
#include "ready-vertex.inc"
#include "ready-geometry.inc"
#include "ready-fragment.inc"

/* The stages also write motion vectors, for the frontend's temporal
 * upscaler (glsl/motion.c): the same for every module of a renderer, set where
 * it starts, with the worker at rest. */
static bool vk_motion;

const size_t MAX_UNIFORM_ATTR_VALUES_SIZE = NV2A_VERTEXSHADER_ATTRIBUTES * 4 * sizeof(float);

static void create_descriptor_pool(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    size_t num_sets = ARRAY_SIZE(r->descriptor_sets);

    VkDescriptorPoolSize pool_sizes[] = {
        {
            .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .descriptorCount = (r->has_gs_ubo_binding ? 3 : 2) * num_sets,
        },
        {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = NV2A_MAX_TEXTURES * num_sets,
        }
    };

    VkDescriptorPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .poolSizeCount = ARRAY_SIZE(pool_sizes),
        .pPoolSizes = pool_sizes,
        .maxSets = ARRAY_SIZE(r->descriptor_sets),
        .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
    };
    VK_CHECK(vkCreateDescriptorPool(r->device, &pool_info, NULL,
                                    &r->descriptor_pool));
}

static void destroy_descriptor_pool(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    vkDestroyDescriptorPool(r->device, r->descriptor_pool, NULL);
    r->descriptor_pool = VK_NULL_HANDLE;
}

static void create_descriptor_set_layout(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkDescriptorSetLayoutBinding bindings[3 + NV2A_MAX_TEXTURES];

    bindings[0] = (VkDescriptorSetLayoutBinding){
        .binding = VSH_UBO_BINDING,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
    };
    bindings[1] = (VkDescriptorSetLayoutBinding){
        .binding = PSH_UBO_BINDING,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
        .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    for (int i = 0; i < NV2A_MAX_TEXTURES; i++) {
        bindings[2 + i] = (VkDescriptorSetLayoutBinding){
            .binding = PSH_TEX_BINDING + i,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
    }
    if (r->has_gs_ubo_binding) {
        bindings[2 + NV2A_MAX_TEXTURES] = (VkDescriptorSetLayoutBinding){
            .binding = GSH_UBO_BINDING, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .stageFlags = VK_SHADER_STAGE_GEOMETRY_BIT,
        };
    }
    VkDescriptorSetLayoutCreateInfo layout_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2 + NV2A_MAX_TEXTURES + r->has_gs_ubo_binding,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(r->device, &layout_info, NULL,
                                         &r->descriptor_set_layout));
}

static void destroy_descriptor_set_layout(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    vkDestroyDescriptorSetLayout(r->device, r->descriptor_set_layout, NULL);
    r->descriptor_set_layout = VK_NULL_HANDLE;
}

static void create_descriptor_sets(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    VkDescriptorSetLayout layouts[ARRAY_SIZE(r->descriptor_sets)];
    for (int i = 0; i < ARRAY_SIZE(layouts); i++) {
        layouts[i] = r->descriptor_set_layout;
    }

    VkDescriptorSetAllocateInfo alloc_info = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = r->descriptor_pool,
        .descriptorSetCount = ARRAY_SIZE(r->descriptor_sets),
        .pSetLayouts = layouts,
    };
    VK_CHECK(
        vkAllocateDescriptorSets(r->device, &alloc_info, r->descriptor_sets));
}

static void destroy_descriptor_sets(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    vkFreeDescriptorSets(r->device, r->descriptor_pool,
                         ARRAY_SIZE(r->descriptor_sets), r->descriptor_sets);
    for (int i = 0; i < ARRAY_SIZE(r->descriptor_sets); i++) {
        r->descriptor_sets[i] = VK_NULL_HANDLE;
    }
}

/* Offsets are reusable only before the staging set is reset or rotated.
 * Zero offset is the common reset marker for every buffer-family path. */
static bool uniform_snapshot_valid(PGRAPHVkState *r, ShaderModuleInfo *mod)
{
    VkDeviceSize end = r->storage_buffers[BUFFER_UNIFORM_STAGING].buffer_offset;
    return mod->uniform_staged_valid &&
           mod->uniform_staged_epoch == r->uniform_upload_epoch &&
           mod->uniform_staged_offset <= end &&
           pgraph_vk_ready_vertex_upload_extent(r, mod) <= end - mod->uniform_staged_offset;
}

static void descriptor_set_key(const PGRAPHVkState *r,
                               ShaderUniformLayout *const layouts[3],
                               unsigned num_uniforms, DescriptorSetKey *k)
{
    memset(k, 0, sizeof(*k));
    for (int i = 0; i < NV2A_MAX_TEXTURES; i++) {
        /* Split samplers: the sampler rides the unit, not the image
         * node (falls back to the node's sampler while unset). */
        k->samplers[i] = r->texture_unit_sampler[i] ?
                             r->texture_unit_sampler[i] :
                             r->texture_bindings[i]->sampler;
        k->views[i] = r->texture_bindings[i]->image_view;
    }
    k->buffer = r->storage_buffers[BUFFER_UNIFORM].buffer;
    for (unsigned i = 0; i < num_uniforms; i++) {
        k->sizes[i] = layouts[i]->total_size;
    }
}

static unsigned descriptor_set_hash(const DescriptorSetKey *k)
{
    uint64_t h = 0;

    for (int i = 0; i < NV2A_MAX_TEXTURES; i++) {
        h = (h ^ (uint64_t)k->views[i]) * 0x9E3779B97F4A7C15ull;
        h = (h ^ (h >> 29) ^ (uint64_t)k->samplers[i]) * 0x9E3779B97F4A7C15ull;
    }
    return (unsigned)(h >> 40) & (PGRAPH_VK_DESCRIPTOR_HASHES - 1);
}

/* A set of this recording's written with the same: games go back and forth
 * between their textures, every other set was one of before. -1: none */
static int descriptor_set_find(const PGRAPHVkState *r,
                               const DescriptorSetKey *k, unsigned hash)
{
    int tries = 8;

    for (unsigned at = r->descriptor_last[hash]; at && tries--;
         at = r->descriptor_before[at - 1]) {
        if (!memcmp(&r->descriptor_keys[at - 1], k, sizeof(*k))) {
            return r->descriptor_set_base + (int)at - 1;
        }
    }
    return -1;
}

/* What of its block the vertex stage reads for this draw */
static const SpvReads *vsh_reads(const ShaderBinding *binding)
{
    ShaderModuleInfo *mod = binding->vsh.module_info;
    const int *locs = binding->vsh.uniform_locs;
    VshLitReads *lit = &mod->lit;
    unsigned i;

    if (!lit->known) {
        int loc = locs[VshUniform_lightMode];

        lit->mode = loc > 0 ? mod->uniforms.uniforms[loc - 1].offset
                            : VSH_LIT_NONE;
        if (loc > 0 && !spv_reads_any(&mod->reads, lit->mode, 4)) {
            lit->mode = VSH_LIT_NONE;
        }
        for (i = 0; i < VSH_LIGHT_TABLES; i++) {
            loc = locs[pgraph_vsh_light_tables[i]];
            lit->at[i] = loc > 0 ? mod->uniforms.uniforms[loc - 1].offset
                                 : VSH_LIT_NONE;
        }
        lit->known = true;
    }
    return pgraph_vsh_reads_lit(lit, &mod->reads, mod->uniforms.allocation);
}

void pgraph_vk_update_descriptor_sets(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    /* Every uniform-staging append goes through this function. A reset,
     * rotation or reallocation leaves offset zero; invalidate old offsets
     * before choosing any snapshot in the newly installed buffer set. */
    unsigned num_uniforms = r->has_gs_ubo_binding ? 3 : 2;
    unsigned all_uniforms = (1u << num_uniforms) - 1;
    unsigned resolve = r->uniforms_changed;
    if (!r->storage_buffers[BUFFER_UNIFORM_STAGING].buffer_offset) {
        r->uniform_upload_epoch++;
        resolve = all_uniforms;
    }
    if (!resolve && !r->shader_bindings_changed && !r->texture_bindings_changed &&
        r->descriptor_set_index != r->descriptor_set_base) {
        return;
    }
    ShaderBinding *binding = r->shader_binding;
    ShaderModuleInfo *modules[] = { binding->vsh.module_info,
                                   binding->psh.module_info,
                                   vk_ready_geometry_uniform_owner(r, binding) };
    unsigned uniform_uploads = 0;
    for (unsigned i = 0; i < num_uniforms; i++) {
        if (!(resolve & (1u << i))) {
            continue; /* selected module and its current offset are unchanged */
        }
        if (uniform_snapshot_valid(r, modules[i])) {
            r->uniform_buffer_offsets[i] = modules[i]->uniform_staged_offset;
        } else {
            uniform_uploads |= 1u << i;
        }
    }
    ShaderUniformLayout *layouts[] = { &binding->vsh.module_info->uniforms,
                                       &binding->psh.module_info->uniforms,
                                       &modules[2]->uniforms };
    bool need_uniform_write = uniform_uploads != 0;
    /* All draw pipelines use the same descriptor set layout. A shader
     * switch only needs a new set when its UBO ranges change; the buffer
     * offsets are dynamic draw state. Never modify a recorded set. */
    bool need_descriptor_write = r->texture_bindings_changed ||
        r->descriptor_set_index == r->descriptor_set_base ||
        r->descriptor_uniform_buffer != r->storage_buffers[BUFFER_UNIFORM].buffer ||
        r->descriptor_uniform_sizes[0] != layouts[0]->total_size ||
        r->descriptor_uniform_sizes[1] != layouts[1]->total_size ||
        (r->has_gs_ubo_binding && r->descriptor_uniform_sizes[2] != VK_READY_GEOMETRY_BYTES);

    DescriptorSetKey key;

    if (need_descriptor_write) {
        descriptor_set_key(r, layouts, num_uniforms, &key);
        int set = descriptor_set_find(r, &key, descriptor_set_hash(&key));
        if (set >= 0) {
            r->descriptor_set_bound = set;
            r->descriptor_uniform_buffer = key.buffer;
            memcpy(r->descriptor_uniform_sizes, key.sizes, sizeof(key.sizes));
            need_descriptor_write = false;
        }
    }

    if (!need_uniform_write && !need_descriptor_write) {
        r->uniforms_changed = 0;
        return;
    }

    VkDeviceSize ubo_buffer_total_size = 0;
    /* Each uploaded stage starts at its own alignment boundary. */
    for (int i = 0; i < num_uniforms; i++) {
        if (uniform_uploads & (1u << i)) {
            ubo_buffer_total_size = ROUND_UP(
                ubo_buffer_total_size,
                r->device_props.limits.minUniformBufferOffsetAlignment);
            ubo_buffer_total_size += pgraph_vk_ready_vertex_upload_extent(r, modules[i]);
        }
    }
    bool need_ubo_staging_buffer_reset =
        need_uniform_write &&
        !pgraph_vk_buffer_has_space_for(pg, BUFFER_UNIFORM_STAGING,
                                        ubo_buffer_total_size,
                                        r->device_props.limits.minUniformBufferOffsetAlignment);

    /* the slot's half of the sets used up, or the values' buffer: a
     * synchronous finish */
    bool need_descriptor_write_reset =
        need_descriptor_write && (r->descriptor_set_index >=
         r->descriptor_set_base +
             (int)(ARRAY_SIZE(r->descriptor_sets) / PGRAPH_VK_SLOTS));

    if (need_descriptor_write_reset || need_ubo_staging_buffer_reset) {
        pgraph_vk_finish(pg, VK_FINISH_REASON_NEED_BUFFER_SPACE);
        /* The next recording starts its half of the sets over: now, not
         * after this one is written (it was bound from under the draw) */
        pgraph_vk_ensure_command_buffer(pg);
        descriptor_set_key(r, layouts, num_uniforms, &key);
        r->uniform_upload_epoch++;
        need_uniform_write = true;
        uniform_uploads = all_uniforms;
        need_descriptor_write = true;
    }

    VkWriteDescriptorSet descriptor_writes[3 + NV2A_MAX_TEXTURES];

    if (need_uniform_write) {
        for (int i = 0; i < num_uniforms; i++) {
            if (!(uniform_uploads & (1u << i))) {
                continue;
            }
            VkDeviceSize size = pgraph_vk_ready_vertex_upload_extent(r, modules[i]);
            if (modules[i]->ready_vertex_index) {
                void *destination;
                r->uniform_buffer_offsets[i] = pgraph_vk_reserve_buffer(
                    pg, BUFFER_UNIFORM_STAGING, size,
                    r->device_props.limits.minUniformBufferOffsetAlignment, &destination);
                pgraph_vk_ready_vertex_upload(pg, modules[i], destination);
            } else {
                /* what the stage does not read stays as it is there */
                void *destination;
                r->uniform_buffer_offsets[i] = pgraph_vk_reserve_buffer(
                    pg, BUFFER_UNIFORM_STAGING, size,
                    r->device_props.limits.minUniformBufferOffsetAlignment, &destination);
                spv_reads_copy(i ? &modules[i]->reads : vsh_reads(binding),
                               destination, layouts[i]->allocation);
            }
            modules[i]->uniform_staged_offset = r->uniform_buffer_offsets[i];
            modules[i]->uniform_staged_epoch = r->uniform_upload_epoch;
            modules[i]->uniform_staged_valid = true;
        }
    }
    r->uniforms_changed = 0;

    /* Offsets are draw state, passed at bind time. Uniform-only changes
     * reuse the immutable descriptor set already recorded in this slot. */
    if (!need_descriptor_write) {
        return;
    }
    r->descriptor_uniform_buffer = key.buffer;
    memcpy(r->descriptor_uniform_sizes, key.sizes, sizeof(key.sizes));
    assert(r->descriptor_set_index < ARRAY_SIZE(r->descriptor_sets));

    VkDescriptorBufferInfo ubo_buffer_infos[3];
    for (int i = 0; i < num_uniforms; i++) {
        ubo_buffer_infos[i] = (VkDescriptorBufferInfo){
            .buffer = r->storage_buffers[BUFFER_UNIFORM].buffer,
            .offset = 0,
            .range = layouts[i]->total_size,
        };
        descriptor_writes[i == 2 ? 2 + NV2A_MAX_TEXTURES : i] = (VkWriteDescriptorSet){
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = r->descriptor_sets[r->descriptor_set_index],
            .dstBinding = i == 0 ? VSH_UBO_BINDING :
                          i == 1 ? PSH_UBO_BINDING : GSH_UBO_BINDING,
            .dstArrayElement = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .descriptorCount = 1,
            .pBufferInfo = &ubo_buffer_infos[i],
        };
    }

    VkDescriptorImageInfo image_infos[NV2A_MAX_TEXTURES];
    for (int i = 0; i < NV2A_MAX_TEXTURES; i++) {
        image_infos[i] = (VkDescriptorImageInfo){
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .imageView = key.views[i],
            .sampler = key.samplers[i],
        };
        descriptor_writes[2 + i] = (VkWriteDescriptorSet){
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = r->descriptor_sets[r->descriptor_set_index],
            .dstBinding = PSH_TEX_BINDING + i,
            .dstArrayElement = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .pImageInfo = &image_infos[i],
        };
    }

    vkUpdateDescriptorSets(r->device, 2 + NV2A_MAX_TEXTURES + r->has_gs_ubo_binding,
                           descriptor_writes, 0, NULL);

    /* found again by the draws of this recording that have the same */
    unsigned hash = descriptor_set_hash(&key);
    int at = r->descriptor_set_index - r->descriptor_set_base;
    r->descriptor_keys[at] = key;
    r->descriptor_before[at] = r->descriptor_last[hash];
    r->descriptor_last[hash] = (uint16_t)(at + 1);
    r->descriptor_set_bound = r->descriptor_set_index++;
}

/* Where the vertex stage's block takes the constants of the frame before
 * (its prev_ members, glsl/motion.c) and the frame's jitter. The layout
 * lists the members the stage reads: one reaches to the next. */
static void vk_motion_map(ShaderModuleInfo *mod)
{
    const ShaderUniformLayout *l = &mod->uniforms;
    int jitter = uniform_index((ShaderUniformLayout *)l, "mvJitter");
    size_t first = l->total_size;

    mod->mv_mapped = true;
    mod->mv_members = 0;
    for (size_t k = 0; k < l->num_uniforms; k++) {
        const ShaderUniform *p = &l->uniforms[k], *c;
        size_t gap_p = l->total_size - p->offset, gap_c;
        int at;

        if (strncmp(p->name, "prev_", 5) ||
            (at = uniform_index((ShaderUniformLayout *)l, p->name + 5)) <= 0 ||
            mod->mv_members == ARRAY_SIZE(mod->mv_map)) {
            continue;
        }
        c = &l->uniforms[at - 1];
        gap_c = l->total_size - c->offset;
        for (size_t m = 0; m < l->num_uniforms; m++) {
            size_t o = l->uniforms[m].offset;

            if (o > p->offset && o - p->offset < gap_p) {
                gap_p = o - p->offset;
            }
            if (o > c->offset && o - c->offset < gap_c) {
                gap_c = o - c->offset;
            }
        }
        mod->mv_map[mod->mv_members].from = (uint32_t)c->offset;
        mod->mv_map[mod->mv_members].to = (uint32_t)p->offset;
        mod->mv_map[mod->mv_members].bytes = (uint32_t)MIN(gap_p, gap_c);
        mod->mv_members++;
        first = MIN(first, p->offset);
    }
    if (jitter <= 0 || !mod->mv_members ||
        l->uniforms[jitter - 1].offset + 4 * sizeof(float) > l->total_size) {
        mod->mv_members = 0;
        return;
    }
    mod->mv_own = (uint32_t)first;
    mod->mv_jitter = (uint32_t)l->uniforms[jitter - 1].offset;
}

static void update_shader_uniform_locs(ShaderBinding *binding)
{
    if (vk_motion && !binding->vsh.module_info->mv_mapped) {
        vk_motion_map(binding->vsh.module_info);
    }
    for (int i = 0; i < ARRAY_SIZE(binding->vsh.uniform_locs); i++) {
        binding->vsh.uniform_locs[i] = uniform_index(
            &binding->vsh.module_info->uniforms, VshUniformInfo[i].name);
    }

    for (int i = 0; i < ARRAY_SIZE(binding->psh.uniform_locs); i++) {
        binding->psh.uniform_locs[i] = uniform_index(
            &binding->psh.module_info->uniforms, PshUniformInfo[i].name);
    }
}

static ShaderModuleInfo *
get_and_ref_shader_module_for_key(PGRAPHVkState *r,
                                  const ShaderModuleCacheKey *key)
{
    uint64_t hash = xxh3_64((void *)key, sizeof(ShaderModuleCacheKey), 0);
    if (key->native_kind == 1) {
        bool found = false;
        LruNode *iter;
        unsigned bin = lru_hash_to_bin(&r->shader_module_cache, hash);
        QTAILQ_FOREACH(iter, &r->shader_module_cache.bins[bin], next_bin) {
            ShaderModuleCacheEntry *entry = container_of(iter, ShaderModuleCacheEntry, node);
            if (iter->hash == hash && !memcmp(&entry->key, key, sizeof(*key))) {
                if (!entry->module_info) { r->shader_objects.failed = true; return NULL; }
                found = true; break;
            }
        }
        /* Three existing slots remain available to an exact ordinary
         * VS/GS/FS fallback. Never wait or enlarge storage for optional work. */
        while (!found && r->shader_module_cache.num_free <= 3) {
            if (!lru_try_evict_one(&r->shader_module_cache)) {
                r->shader_objects.failed = true;
                return NULL;
            }
        }
    }
    LruNode *node = lru_lookup(&r->shader_module_cache, hash, key);
    ShaderModuleCacheEntry *module = container_of(node, ShaderModuleCacheEntry, node);
    if (module->module_info) pgraph_vk_ref_shader_module(module->module_info);
    return module->module_info;
}

/* Prewarming needs only geometry and vertex keys; no fragment key or
 * fragment-module lookup is constructed on this path. */
void pgraph_vk_ref_pre_state_modules(PGRAPHVkState *r, const ShaderState *st,
                                     ShaderModuleInfo **geom,
                                     ShaderModuleInfo **vsh)
{
    ShaderModuleCacheKey keys[2];
    int n = vk_pre_state_module_keys(st, r->use_push_constants_for_uniform_attrs,
                                     keys);
    int i = 0;
    *geom = NULL;
    if (n == 2) {
        *geom = get_and_ref_shader_module_for_key(r, &keys[i++]);
    }
    *vsh = get_and_ref_shader_module_for_key(r, &keys[i]);
}

/* The modules of a state's pipeline, each referenced once: geometry (NULL
 * when the state needs none), vertex, and fragment when psh is given. */
void pgraph_vk_ref_state_modules(PGRAPHVkState *r, const ShaderState *st,
                                 ShaderModuleInfo **geom,
                                 ShaderModuleInfo **vsh,
                                 ShaderModuleInfo **psh)
{
    ShaderModuleCacheKey keys[3];
    int n = vk_state_module_keys(st, r->use_push_constants_for_uniform_attrs,
                                 keys);
    int i = 0;

    *geom = NULL;
    if (n == 3) {
        *geom = get_and_ref_shader_module_for_key(r, &keys[i++]);
    }
    *vsh = get_and_ref_shader_module_for_key(r, &keys[i++]);
    if (psh) {
        *psh = get_and_ref_shader_module_for_key(r, &keys[i]);
    }
}

static inline QEMU_ALWAYS_INLINE void shader_cache_entry_init_modules(
    Lru *lru, LruNode *node)
{
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    NV2A_VK_DPRINTF("cache miss");
    nv2a_profile_inc_counter(NV2A_PROF_SHADER_GEN);

    /* Prepared substitution belongs only to this explicitly mode-keyed draw
     * binding. Worker/prewarm/adoption refs retain their exact native keys. */
    ShaderModuleCacheKey keys[3];
    int n = vk_state_module_keys(&binding->state,
                    r->use_push_constants_for_uniform_attrs, keys);
    for (int j = 0; j < n; j++) keys[j].native_kind = binding->shader_object_route ? 1 : 0;
    int i = 0;
    binding->geom.module_info = NULL;
    if (n == 3) {
        ShaderModuleInfo *geometry = binding->shader_object_route ?
                                     vk_ready_geometry_find(r, &keys[i]) : NULL;
        if (geometry) {
            pgraph_vk_ref_shader_module(geometry);
            binding->geom.module_info = geometry;
        } else binding->geom.module_info = get_and_ref_shader_module_for_key(r, &keys[i]);
        i++;
    }
    ShaderModuleInfo *prepared = binding->ready_vertex_route ?
        vk_ready_vertex_find(r, &keys[i]) : NULL;
    if (prepared) {
        pgraph_vk_ref_shader_module(prepared);
        binding->vsh.module_info = prepared;
    } else {
        binding->vsh.module_info = get_and_ref_shader_module_for_key(r, &keys[i]);
    }
    prepared = binding->ready_fragment_route ?
        vk_ready_fragment_find(r, &binding->state.psh) : NULL;
    if (prepared) {
        pgraph_vk_ref_shader_module(prepared);
        binding->psh.module_info = prepared;
    } else binding->psh.module_info = get_and_ref_shader_module_for_key(r, &keys[++i]);

    if (!binding->vsh.module_info || !binding->psh.module_info ||
        (n == 3 && !binding->geom.module_info)) {
        ShaderModuleInfo **parts[] = { &binding->vsh.module_info,
            &binding->geom.module_info, &binding->psh.module_info };
        for (unsigned j = 0; j < ARRAY_SIZE(parts); j++) {
            if (*parts[j]) pgraph_vk_unref_shader_module(r, *parts[j]);
            *parts[j] = NULL;
        }
        return;
    }
    update_shader_uniform_locs(binding);
}

static void shader_cache_entry_init(Lru *lru, LruNode *node, const void *state)
{
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    binding->ready_vertex_route = r->ready_vertex.route;
    binding->ready_fragment_route = r->ready_fragment.route;
    binding->shader_object_route = r->shader_objects.enabled && !r->shader_objects.ordinary_lookup;
    memcpy(&binding->state, state, sizeof(ShaderState));
    shader_cache_entry_init_modules(lru, node);
}

static void shader_cache_entry_init_view(Lru *lru, LruNode *node, const void *key)
{
    const ShaderStateView *view = key;
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    binding->ready_vertex_route = r->ready_vertex.route;
    binding->ready_fragment_route = r->ready_fragment.route;
    binding->shader_object_route = r->shader_objects.enabled && !r->shader_objects.ordinary_lookup;
    memcpy(&binding->state, view->head, VK_SHADER_HEAD_BYTES);
    memcpy((uint8_t *)&binding->state + VK_SHADER_HEAD_BYTES,
           &view->tail, sizeof(view->tail));
    shader_cache_entry_init_modules(lru, node);
}

static bool shader_cache_entry_compare_view(Lru *lru, LruNode *node, const void *key)
{
    const ShaderStateView *view = key;
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    return binding->shader_object_route != (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) ||
           binding->ready_fragment_route != r->ready_fragment.route ||
           binding->ready_vertex_route != r->ready_vertex.route ||
           memcmp(&binding->state, view->head, VK_SHADER_HEAD_BYTES) ||
           memcmp((const uint8_t *)&binding->state + VK_SHADER_HEAD_BYTES,
                  &view->tail, sizeof(view->tail));
}

static void shader_cache_entry_post_evict(Lru *lru, LruNode *node)
{
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    ShaderBinding *snode = container_of(node, ShaderBinding, node);

    ShaderModuleInfo *modules[] = {
        snode->vsh.module_info,
        snode->geom.module_info,
        snode->psh.module_info,
    };
    for (int i = 0; i < ARRAY_SIZE(modules); i++) {
        if (modules[i]) {
            pgraph_vk_unref_shader_module(r, modules[i]);
        }
    }
}

static bool shader_cache_entry_compare(Lru *lru, LruNode *node, const void *key)
{
    ShaderBinding *snode = container_of(node, ShaderBinding, node);
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    return snode->shader_object_route != (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) ||
           snode->ready_fragment_route != r->ready_fragment.route ||
           snode->ready_vertex_route != r->ready_vertex.route ||
           memcmp(&snode->state, key, sizeof(ShaderState));
}

static void shader_module_cache_entry_init(Lru *lru, LruNode *node,
                                           const void *key)
{
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_module_cache);
    ShaderModuleCacheEntry *module =
        container_of(node, ShaderModuleCacheEntry, node);
    memcpy(&module->key, key, sizeof(ShaderModuleCacheKey));

    /* the worker's SPIR-V when it made this module, else compiled here */
    /* lru_lookup assigns node->hash before invoking this initializer. */
    ShaderSource *spv = vk_spec_take_ready(&module->key, node->hash);
    if (!spv) {
        spv = vk_module_spirv(&module->key);
    }
    module->module_info = module->key.native_kind == 1 ?
        pgraph_vk_create_shader_object_from_spirv(r, module->key.kind, spv, false) :
        pgraph_vk_create_shader_module_from_spirv(r, spv);
    if (module->module_info) pgraph_vk_ref_shader_module(module->module_info);
}

/* Installed only during the render-thread owner's ready-request adoption.
 * There is no compiler fallback here, and the ordinary cache initializer
 * gains no prewarm branch or lookup. Words transfer directly from their
 * request owner into the native module creation call. */
static void shader_module_cache_entry_init_pre(Lru *lru, LruNode *node,
                                               const void *key)
{
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_module_cache);
    ShaderModuleCacheEntry *module =
        container_of(node, ShaderModuleCacheEntry, node);
    memcpy(&module->key, key, sizeof(module->key));
    ShaderModuleInfo *prepared = vk_pre_take_prepared(&module->key, node->hash);
    if (prepared) {
        module->module_info = pgraph_vk_install_shader_object_metadata(r, prepared);
    } else {
        ShaderSource *spv = vk_pre_take_ready(&module->key, node->hash);
        assert(spv);
        module->module_info = module->key.native_kind == 1 ?
            pgraph_vk_create_shader_object_from_spirv(r, module->key.kind, spv, false) :
            pgraph_vk_create_shader_module_from_spirv(r, spv);
    }
    if (module->module_info) pgraph_vk_ref_shader_module(module->module_info);
}

static void shader_module_cache_entry_post_evict(Lru *lru, LruNode *node)
{
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_module_cache);
    ShaderModuleCacheEntry *module =
        container_of(node, ShaderModuleCacheEntry, node);
    if (module->module_info) pgraph_vk_unref_shader_module(r, module->module_info);
    module->module_info = NULL;
}

static bool shader_module_cache_entry_pre_evict(Lru *lru, LruNode *node)
{
    (void)lru;
    ShaderModuleInfo *module = container_of(node, ShaderModuleCacheEntry, node)->module_info;
    /* SO owners may not outlive their admitted pool entry. Binding/GPU pins
     * decline optional admission; ordinary module semantics stay unchanged. */
    return !module || !module->shader_object ||
           (module->refcnt == 1 && !module->object_gpu_ref);
}

static bool shader_module_cache_entry_compare(Lru *lru, LruNode *node,
                                              const void *key)
{
    ShaderModuleCacheEntry *module =
        container_of(node, ShaderModuleCacheEntry, node);
    return memcmp(&module->key, key, sizeof(ShaderModuleCacheKey));
}

static void shader_cache_init(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    /* A cache smaller than a game's working set of shader states
     * recompiles forever. */
    const size_t shader_cache_size = 16384;
    pgraph_glsl_forget_shader_states();
    lru_init(&r->shader_cache);
    r->shader_cache_entries = g_malloc_n(shader_cache_size, sizeof(ShaderBinding));
    assert(r->shader_cache_entries != NULL);
    for (int i = 0; i < shader_cache_size; i++) {
        lru_add_free(&r->shader_cache, &r->shader_cache_entries[i].node);
    }
    r->shader_cache.init_node = shader_cache_entry_init;
    r->shader_cache.compare_nodes = shader_cache_entry_compare;
    r->shader_cache.post_node_evict = shader_cache_entry_post_evict;

    /* FIXME: Make this configurable */
    const size_t shader_module_cache_size = 50 * 1024;
    lru_init(&r->shader_module_cache);
    r->shader_module_cache_entries =
        g_malloc_n(shader_module_cache_size, sizeof(ShaderModuleCacheEntry));
    assert(r->shader_module_cache_entries != NULL);
    unsigned vertices = pgraph_vk_prepared_vertex_supported(r) ? VK_READY_VERTEX_STAGES : 0;
    unsigned geometry = vertices && r->has_gs_ubo_binding ? VK_READY_GEOMETRY_STAGES : 0;
    unsigned fragments = vertices ? VK_READY_FRAGMENT_STAGES : 0;
    unsigned reserved = vertices + geometry + fragments;
    if (vertices) r->ready_vertex.stages = r->shader_module_cache_entries;
    if (geometry) r->ready_geometry.stages = r->shader_module_cache_entries + vertices;
    if (fragments) r->ready_fragment.stages = r->shader_module_cache_entries + vertices + geometry;
    if (reserved) memset(r->shader_module_cache_entries, 0,
                         reserved * sizeof(ShaderModuleCacheEntry));
    for (int i = reserved; i < shader_module_cache_size; i++) {
        lru_add_free(&r->shader_module_cache,
                     &r->shader_module_cache_entries[i].node);
    }

    r->shader_module_cache.init_node = shader_module_cache_entry_init;
    r->shader_module_cache.compare_nodes = shader_module_cache_entry_compare;
    r->shader_module_cache.pre_node_evict = shader_module_cache_entry_pre_evict;
    r->shader_module_cache.post_node_evict =
        shader_module_cache_entry_post_evict;
}

static void shader_cache_finalize(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    lru_flush(&r->shader_cache);
    g_free(r->shader_cache_entries);
    r->shader_cache_entries = NULL;

    vk_ready_fragment_finalize(r);
    vk_ready_geometry_finalize(r);
    vk_ready_vertex_finalize(r);
    lru_flush(&r->shader_module_cache);
    g_free(r->shader_module_cache_entries);
    r->shader_module_cache_entries = NULL;
}

static ShaderBinding *get_shader_binding_for_state(PGRAPHVkState *r,
                                                   const ShaderState *state,
                                                   uint64_t hash)
{
    LruNode *node = lru_lookup(&r->shader_cache, hash, state);
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    NV2A_VK_DPRINTF("shader state hash: %016" PRIx64 " %p", hash, binding);
    return binding;
}

/* ...for a state that may have been met before, which has its binding then.
 * As the cache compares, but for the state itself: it has the hash. */
static ShaderBinding *get_shader_binding_found(PGRAPHVkState *r,
                                               ShaderFound *found)
{
    LruNode *node = found->owner;
    ShaderBinding *binding = node ? container_of(node, ShaderBinding, node)
                                  : NULL;

    if (node && node->hash == found->hash &&
        lru_is_node_in_use(&r->shader_cache, node) &&
        binding->shader_object_route ==
            (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) &&
        binding->ready_fragment_route == r->ready_fragment.route &&
        binding->ready_vertex_route == r->ready_vertex.route) {
        lru_use_node(&r->shader_cache, node);
        return binding;
    }
    binding = get_shader_binding_for_state(r, &found->state, found->hash);
    found->owner = &binding->node;
    return binding;
}

static ShaderBinding *get_shader_binding_for_view(PGRAPHVkState *r,
                                                 const ShaderStateView *view,
                                                 uint64_t hash)
{
    static const LruKeyOps ops = {
        .init_node = shader_cache_entry_init_view,
        .compare_nodes = shader_cache_entry_compare_view,
    };
    LruNode *node = lru_lookup_with_ops(&r->shader_cache, hash, view, &ops);
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    NV2A_VK_DPRINTF("shader state hash: %016" PRIx64 " %p", hash, binding);
    return binding;
}

/* An unseen state draws with its canonical dynamic sibling (same image,
 * state carried in uniforms, as on GL) while a worker compiles its SPIR-V
 * off the draw path and hands the words over, which the next meeting takes.
 * vk_seen holds the states whose modules are known resident (their binding
 * went through get_shader_binding_for_state at least once). Open
 * addressing; a slot lost to collision only means one extra sibling
 * detour. */
#define VK_SEEN_SLOTS 32768
static uint64_t vk_seen[VK_SEEN_SLOTS];

static bool vk_seen_contains(uint64_t h)
{
    unsigned i = h % VK_SEEN_SLOTS;
    for (unsigned p = 0; p < 8; p++, i = (i + 1) % VK_SEEN_SLOTS) {
        if (vk_seen[i] == h) {
            return true;
        }
        if (!vk_seen[i]) {
            return false;
        }
    }
    return false;
}

static void vk_seen_add(uint64_t h)
{
    unsigned i = h % VK_SEEN_SLOTS;
    for (unsigned p = 0; p < 8; p++, i = (i + 1) % VK_SEEN_SLOTS) {
        if (vk_seen[i] == h) {
            return;
        }
        if (!vk_seen[i]) {
            vk_seen[i] = h;
            return;
        }
    }
}

/* The first-meet worker: compiles a state's modules to SPIR-V, off the
 * render thread, and hands the words over. No lock anywhere: states go
 * to the worker through one SPSC ring, the modules come back through
 * another, the worker sleeps on an eventcount, and the track of what is
 * queued and what has landed is the render thread's alone. */
#define VK_SPEC_QUEUED 1      /* its SPIR-V is being compiled */
#define VK_SPEC_ADOPTED 2     /* its SPIR-V landed: its modules can be made */
#define VK_SPEC_PIPE_QUEUED 3 /* its pipeline is being made (draw.c) */
#define VK_SPEC_PIPE_LANDED 4 /* its pipeline is in the cache: draw with it */
static struct { uint64_t hash; int phase; } vk_spec_track[1024];

typedef struct VkSpecDone {
    uint64_t key_hash;
    ShaderModuleCacheKey key;
    ShaderSource *spirv; /* immutable; this record owns one reference */
    uint64_t state_hash; /* set on the record that ends a state */
} VkSpecDone;

#define VK_SPEC_RING 256   /* states queued and not yet drained, at most */
#define VK_SPEC_READY (3 * VK_SPEC_RING) /* modules landed, to be made */
#define VK_SPEC_PENDING_WORDS 12
#define VK_SPEC_PENDING_STATES 4
static retro_spsc_t vk_spec_in;   /* ShaderState: render thread -> worker */
static retro_spsc_t vk_spec_out;  /* VkSpecDone: worker -> render thread */
static retro_eventcount_t vk_spec_ec;      /* the worker's sleep */
static retro_eventcount_t vk_spec_idle_ec; /* quiesce waits here */
static retro_atomic_int_t vk_spec_inflight; /* states queued, not handed back */
static retro_atomic_int_t vk_spec_cancel;   /* finalize: skip what is queued */
static unsigned vk_spec_undrained; /* states queued, not yet drained: what
                                      the out ring must have room for (render
                                      thread only) */
static bool vk_spec_started;
static bool vk_spec_push_constants;
static unsigned vk_spec_requested_native_kind; /* render-thread enqueue target */
static unsigned vk_spec_native_kind[VK_SPEC_RING];
static unsigned vk_spec_native_write; /* producer-owned; never reset while live */
static unsigned vk_spec_native_read;  /* worker-owned; same publication sequence */

/* Eight immutable key owners, not a second shader payload queue. Only
 * pointers enter the small SPSC ring. QUEUED owns keys through the compiler's
 * last read; READY publishes words or private final native metadata to the
 * render owner. ADOPTED retains modules while the pipeline queue is full. */
#define VK_PRE_REQUESTS 8
#define VK_PRE_FREE 0
#define VK_PRE_QUEUED 1
#define VK_PRE_READY 2
#define VK_PRE_ADOPTED 3
#define VK_PRE_CANCELLED 4
#define VK_PRE_PRERASTER 0
#define VK_PRE_FRAGMENT_NATIVE 1
typedef struct VkPreRequest {
    unsigned kind;
    unsigned fragment_index;
    VkShaderObjectCreateContext context;
    VkShaderEXT object;
    ShaderModuleInfo *prepared;
    VkResult status;
    ShaderModuleCacheKey keys[2];
    uint64_t hashes[2];
    ShaderSource *words[2];
    ShaderModuleInfo *modules[2];
    VkPrewarmState pipeline;
    unsigned count;
    retro_atomic_int_t phase;
} VkPreRequest;
static VkPreRequest vk_pre_requests[VK_PRE_REQUESTS];
static VkPreRequest *vk_pre_ring[VK_PRE_REQUESTS];
static retro_atomic_int_t vk_pre_write, vk_pre_read;
static unsigned vk_pre_write_local;
static unsigned vk_pre_live; /* render thread only */
static VkPreRequest *vk_pre_ready_lend; /* scoped to synchronous cache adoption */
/* Native PGRAPH owner, render thread only; quiesce clears it before draining
 * results so cache finalization cannot enqueue new device work. */
static PGRAPHState *vk_pre_owner;
static void vk_pre_service(PGRAPHState *pg);
static void vk_fragment_complete(PGRAPHVkState *r, const ShaderModuleCacheKey *key, bool ready);
static unsigned vk_fragment_count;
static bool vk_fragment_dirty;
static uint64_t vk_fragment_last_draw;

static ShaderSource *vk_pre_take_ready(const ShaderModuleCacheKey *key,
                                       uint64_t hash)
{
    VkPreRequest *request = vk_pre_ready_lend;
    if (request) {
        for (unsigned i = 0; i < request->count; i++) {
            if (request->words[i] && request->hashes[i] == hash &&
                !memcmp(&request->keys[i], key, sizeof(*key))) {
                ShaderSource *words = request->words[i];
                request->words[i] = NULL;
                return words;
            }
        }
    }
    return NULL;
}

static ShaderModuleInfo *vk_pre_take_prepared(const ShaderModuleCacheKey *key,
                                                uint64_t hash)
{
    VkPreRequest *request = vk_pre_ready_lend;
    if (request && request->kind == VK_PRE_FRAGMENT_NATIVE && request->prepared &&
        request->hashes[0] == hash &&
        !memcmp(&request->keys[0], key, sizeof(*key))) {
        ShaderModuleInfo *prepared = request->prepared;
        request->prepared = NULL;
        return prepared;
    }
    return NULL;
}

/* Modules the worker made, keyed by their cache key's hash: looked up
 * when the module cache makes a module, so that takes the words rather
 * than compiling */
static VkSpecDone vk_spec_ready[VK_SPEC_READY];
static unsigned vk_spec_ready_n;
#define VK_SPEC_READY_HEADROOM 32
/* The window's active prefix is oldest first; its suffix contains free slots.
 * Small headroom amortizes eviction shifts while keeping lookups contiguous. */
static unsigned vk_spec_ready_order_storage[VK_SPEC_READY + VK_SPEC_READY_HEADROOM];
static unsigned *vk_spec_ready_order = vk_spec_ready_order_storage;

static void vk_spec_ready_remove_order(unsigned i, unsigned slot)
{
    if (i == 0 && vk_spec_ready_n > VK_SPEC_READY_HEADROOM) {
        /* Small queues cost less to shift than a window compaction.
         * Keep the active FIFO contiguous without shifting it on adoption.
         * Rotate this free slot behind the existing free suffix. */
        vk_spec_ready_order[VK_SPEC_READY] = slot;
        --vk_spec_ready_n;
        if (++vk_spec_ready_order == vk_spec_ready_order_storage + VK_SPEC_READY_HEADROOM) {
            memmove(vk_spec_ready_order_storage, vk_spec_ready_order,
                    VK_SPEC_READY * sizeof(vk_spec_ready_order[0]));
            vk_spec_ready_order = vk_spec_ready_order_storage;
        }
        return;
    }
    unsigned count = --vk_spec_ready_n - i;
    if (count) {
        memmove(vk_spec_ready_order + i, vk_spec_ready_order + i + 1,
                count * sizeof(vk_spec_ready_order[0]));
    }
    vk_spec_ready_order[vk_spec_ready_n] = slot;
}

static void vk_spec_ready_clear(void)
{
    for (unsigned i = 0; i < vk_spec_ready_n; i++) {
        VkSpecDone *d = &vk_spec_ready[vk_spec_ready_order[i]];
        pgraph_vk_shader_source_unref(d->spirv);
        d->spirv = NULL;
    }
    vk_spec_ready_n = 0;
    if (vk_spec_ready_order != vk_spec_ready_order_storage) {
        memmove(vk_spec_ready_order_storage, vk_spec_ready_order,
                VK_SPEC_READY * sizeof(vk_spec_ready_order[0]));
    }
    vk_spec_ready_order = vk_spec_ready_order_storage;
}

static int vk_spec_find(uint64_t h)
{
    for (unsigned i = 0; i < ARRAY_SIZE(vk_spec_track); i++) {
        if (vk_spec_track[i].phase && vk_spec_track[i].hash == h) {
            return i;
        }
    }
    return -1;
}

/* The pre-rasterization prefix shared by prewarm and full module keys. */
static inline int vk_pre_state_module_keys(const ShaderState *st,
                                            bool push_constants,
                                            ShaderModuleCacheKey *keys)
{
    int n = 0;
    bool need_gs = pgraph_glsl_need_geom(&st->geom);
    if (need_gs) {
        memset(&keys[n], 0, sizeof(keys[n]));
        keys[n].kind = VK_SHADER_STAGE_GEOMETRY_BIT;
        keys[n].geom.state = st->geom;
        keys[n].geom.glsl_opts.vulkan = true;
        keys[n].geom.glsl_opts.ui_clamp_stage = pgraph_glsl_ui_clamp_stage(&st->psh);
        keys[n].geom.motion = vk_motion;
        n++;
    }
    /* The vertex state is copied next; clear only its surrounding bytes. */
    memset(&keys[n], 0, offsetof(ShaderModuleCacheKey, vsh.state));
    const size_t after_vsh = offsetof(ShaderModuleCacheKey, vsh.state) +
                             sizeof(keys[n].vsh.state);
    memset((char *)&keys[n] + after_vsh, 0, sizeof(keys[n]) - after_vsh);
    keys[n].kind = VK_SHADER_STAGE_VERTEX_BIT;
    keys[n].vsh.state = st->vsh;
    keys[n].vsh.glsl_opts.vulkan = true;
    keys[n].vsh.glsl_opts.prefix_outputs = need_gs;
    keys[n].vsh.glsl_opts.use_push_constants_for_uniform_attrs = push_constants;
    keys[n].vsh.glsl_opts.ubo_binding = VSH_UBO_BINDING;
    keys[n].vsh.motion = vk_motion;
    n++;
    return n;
}

static int vk_state_module_keys(const ShaderState *st, bool push_constants,
                                ShaderModuleCacheKey *keys)
{
    int n = vk_pre_state_module_keys(st, push_constants, keys);
    /* The fragment state is copied next; retain zeros in the unused union. */
    memset(&keys[n], 0, offsetof(ShaderModuleCacheKey, psh.state));
    const size_t after_psh = offsetof(ShaderModuleCacheKey, psh.state) +
                             sizeof(keys[n].psh.state);
    memset((char *)&keys[n] + after_psh, 0, sizeof(keys[n]) - after_psh);
    keys[n].kind = VK_SHADER_STAGE_FRAGMENT_BIT;
    keys[n].psh.state = st->psh;
    keys[n].psh.glsl_opts.vulkan = true;
    keys[n].psh.glsl_opts.ubo_binding = PSH_UBO_BINDING;
    keys[n].psh.glsl_opts.tex_binding = PSH_TEX_BINDING;
    keys[n].psh.motion = vk_motion;
    n++;
    return n;
}

/* The GLSL of a module key */
static MString *vk_module_glsl(const ShaderModuleCacheKey *key)
{
    switch (key->kind) {
    case VK_SHADER_STAGE_VERTEX_BIT:
        if (key->vsh.motion) {
            return pgraph_glsl_motion_source(
                pgraph_glsl_gen_vsh(&key->vsh.state, key->vsh.glsl_opts),
                PGRAPH_MOTION_VERTEX);
        }
        return pgraph_glsl_gen_vsh(&key->vsh.state, key->vsh.glsl_opts);
    case VK_SHADER_STAGE_GEOMETRY_BIT:
        if (key->geom.motion) {
            return pgraph_glsl_motion_source(
                pgraph_glsl_gen_geom(&key->geom.state, key->geom.glsl_opts),
                PGRAPH_MOTION_GEOMETRY);
        }
        if (key->geom.ready_kind) {
            assert(key->geom.ready_kind == 1 &&
                   key->geom.ready_version == VK_READY_GEOMETRY_VERSION &&
                   key->geom.glsl_opts.control_ubo_binding == GSH_UBO_BINDING);
            return pgraph_glsl_gen_geom_dynamic(&key->geom.state, key->geom.glsl_opts);
        }
        return pgraph_glsl_gen_geom(&key->geom.state, key->geom.glsl_opts);
    case VK_SHADER_STAGE_FRAGMENT_BIT:
        if (key->psh.ready_kind) {
            assert(key->psh.ready_kind == 1 &&
                   key->psh.ready_version == VK_READY_FRAGMENT_VERSION);
            return pgraph_glsl_gen_psh_ready_vk2d(&key->psh.state, key->psh.glsl_opts);
        }
        if (key->psh.motion) {
            return pgraph_glsl_motion_source(
                pgraph_glsl_gen_psh(&key->psh.state, key->psh.glsl_opts),
                PGRAPH_MOTION_FRAGMENT);
        }
        return pgraph_glsl_gen_psh(&key->psh.state, key->psh.glsl_opts);
    default:
        assert(!"Invalid shader module kind");
        return NULL;
    }
}

/* Both render-thread misses and worker prewarming use the same emitter.
 * Unsupported stages/states retain the established GLSL compiler. */
static bool vk_module_line_options(const ShaderModuleCacheKey *key,
                                    SpvLineGeomOptions *opts)
{
    if (key->kind != VK_SHADER_STAGE_GEOMETRY_BIT || key->geom.ready_kind ||
        (!key->geom.glsl_opts.vulkan || key->geom.glsl_opts.ui_clamp_stage)) {
        return false;
    }
    const GeomState *state = &key->geom.state;
    bool line = state->primitive_mode == PRIM_TYPE_LINES ||
                state->primitive_mode == PRIM_TYPE_LINE_LOOP ||
                state->primitive_mode == PRIM_TYPE_LINE_STRIP;
    bool polygon_line = state->primitive_mode == PRIM_TYPE_POLYGON &&
                        state->polygon_front_mode == POLY_MODE_LINE;
    if (!(line || polygon_line) || state->wide_lines || state->cylwrap ||
        state->polygon_front_mode != state->polygon_back_mode) {
        return false;
    }
    *opts = (SpvLineGeomOptions) {
        .smooth_shading = state->smooth_shading,
        .provoking_vertex = polygon_line || state->first_vertex_is_provoking ? 0 : 1,
        .spirv_1_6 = pgraph_vk_spirv_1_6,
    };
    return true;
}

static bool vk_module_triangle_options(const ShaderModuleCacheKey *key,
                                        SpvTriangleGeomOptions *opts)
{
    if (key->kind != VK_SHADER_STAGE_GEOMETRY_BIT || key->geom.ready_kind ||
        (!key->geom.glsl_opts.vulkan || key->geom.glsl_opts.ui_clamp_stage > 4)) {
        return false;
    }
    const GeomState *state = &key->geom.state;
    unsigned mode = state->primitive_mode;
    if ((mode != PRIM_TYPE_TRIANGLES && mode != PRIM_TYPE_TRIANGLE_STRIP &&
         mode != PRIM_TYPE_TRIANGLE_FAN && mode != PRIM_TYPE_POLYGON) ||
        state->wide_lines || state->cylwrap ||
        state->polygon_front_mode != state->polygon_back_mode ||
        (state->polygon_front_mode != POLY_MODE_FILL &&
         state->polygon_front_mode != POLY_MODE_LINE && state->polygon_front_mode != POLY_MODE_POINT) ||
        (mode == PRIM_TYPE_POLYGON && state->polygon_front_mode != POLY_MODE_FILL)) {
        return false;
    }
    unsigned provoking = mode == PRIM_TYPE_POLYGON ? 2 :
                          state->first_vertex_is_provoking ? 0 :
                          mode == PRIM_TYPE_TRIANGLE_FAN ? 1 : 2;
    *opts = (SpvTriangleGeomOptions) {
        .smooth_shading = state->smooth_shading,
        .spirv_1_6 = pgraph_vk_spirv_1_6,
        .z_perspective = state->z_perspective,
        .ui_clamp_stage = key->geom.glsl_opts.ui_clamp_stage,
        .polygon_mode = state->polygon_front_mode == POLY_MODE_LINE ? SPV_GEOM_LINE :
                        state->polygon_front_mode == POLY_MODE_POINT ? SPV_GEOM_POINT : SPV_GEOM_FILL,
        /* Match get_vertex_order(), including its else case. */
        .rotation_even = state->tri_rot0 == 0 ? 0 : state->tri_rot0 == 1 ? 1 : 2,
        .rotation_odd = state->tri_rot1 == 0 ? 0 : state->tri_rot1 == 1 ? 1 : 2,
        .provoking_even = provoking,
        .provoking_odd = mode == PRIM_TYPE_TRIANGLE_STRIP &&
                         !state->first_vertex_is_provoking ? 1 : provoking,
    };
    return true;
}

static bool vk_module_quad_options(const ShaderModuleCacheKey *key,
                                    SpvQuadGeomOptions *opts)
{
    if (key->kind != VK_SHADER_STAGE_GEOMETRY_BIT || key->geom.ready_kind ||
        (!key->geom.glsl_opts.vulkan || key->geom.glsl_opts.ui_clamp_stage > 4)) {
        return false;
    }
    const GeomState *state = &key->geom.state;
    if ((state->primitive_mode != PRIM_TYPE_QUADS &&
         state->primitive_mode != PRIM_TYPE_QUAD_STRIP) ||
        state->wide_lines || state->cylwrap ||
        state->polygon_front_mode != state->polygon_back_mode ||
        (state->polygon_front_mode != POLY_MODE_FILL &&
         state->polygon_front_mode != POLY_MODE_LINE && state->polygon_front_mode != POLY_MODE_POINT)) {
        return false;
    }
    *opts = (SpvQuadGeomOptions) {
        .smooth_shading = state->smooth_shading,
        .spirv_1_6 = pgraph_vk_spirv_1_6,
        .z_perspective = state->z_perspective,
        .ui_clamp_stage = key->geom.glsl_opts.ui_clamp_stage,
        .polygon_mode = state->polygon_front_mode == POLY_MODE_LINE ? SPV_GEOM_LINE :
                        state->polygon_front_mode == POLY_MODE_POINT ? SPV_GEOM_POINT : SPV_GEOM_FILL,
        .strip = state->primitive_mode == PRIM_TYPE_QUAD_STRIP,
    };
    return true;
}

static ShaderSource *vk_module_spirv(const ShaderModuleCacheKey *key)
{
    if (key->kind == VK_SHADER_STAGE_VERTEX_BIT ? key->vsh.motion :
        key->kind == VK_SHADER_STAGE_GEOMETRY_BIT ? key->geom.motion :
                                                    key->psh.motion) {
        /* the generators' text rewritten (glsl/motion.c): none of the
         * emitters below writes motion vectors */
        MString *text = vk_module_glsl(key);
        ShaderSource *words = pgraph_vk_compile_shader(key->kind,
                                                      mstring_get_str(text));
        mstring_unref(text);
        return words;
    }
    if (key->kind == VK_SHADER_STAGE_VERTEX_BIT && key->vsh.glsl_opts.vulkan) {
        SpvVshOptions vertex = {
            .spirv_1_6 = pgraph_vk_spirv_1_6,
            .preserve_float32 = pgraph_vk_preserve_float32,
            .push_constants = key->vsh.glsl_opts.use_push_constants_for_uniform_attrs,
            .ubo_binding = key->vsh.glsl_opts.ubo_binding,
        };
        GlslcResult result;
        /* The worker job or render-thread module owns this immutable key
         * through both emission passes. No key or temporary lend escapes. */
        if (pgraph_spv_vsh(&key->vsh.state, vertex, &result)) {
            return pgraph_vk_shader_source_take(&result);
        }
    }
    if (key->kind == VK_SHADER_STAGE_FRAGMENT_BIT && key->psh.glsl_opts.vulkan &&
        !key->psh.ready_kind) {
        SpvPshOptions fragment = {
            .spirv_1_6 = pgraph_vk_spirv_1_6,
            .ubo_binding = key->psh.glsl_opts.ubo_binding,
            .tex_binding = key->psh.glsl_opts.tex_binding,
        };
        GlslcResult result;
        /* The cache entry or worker job owns this same immutable key through
         * count/write. Final word/layout owners move without a payload copy. */
        if (pgraph_spv_psh(&key->psh.state, fragment, &result)) {
            return pgraph_vk_shader_source_take(&result);
        }
    }
    SpvLineGeomOptions opts;
    if (vk_module_line_options(key, &opts)) {
        SpvDirectModule module;
        if (!pgraph_spv_line_geom(opts, &module)) {
            abort(); /* selector and emitter disagree */
        }
        return pgraph_vk_shader_source_new(module.words, module.num_words);
    }
    SpvTriangleGeomOptions triangle;
    if (vk_module_triangle_options(key, &triangle)) {
        SpvDirectModule module;
        if (!pgraph_spv_triangle_geom(triangle, &module)) {
            abort();
        }
        return pgraph_vk_shader_source_new(module.words, module.num_words);
    }
    SpvQuadGeomOptions quad;
    if (vk_module_quad_options(key, &quad)) {
        SpvDirectModule module;
        if (!pgraph_spv_quad_geom(quad, &module)) {
            abort();
        }
        return pgraph_vk_shader_source_new(module.words, module.num_words);
    }
    MString *code = vk_module_glsl(key);
    ShaderSource *spirv = pgraph_vk_compile_shader(key->kind,
                                                  mstring_get_str(code));
    mstring_unref(code);
    return spirv;
}

/* Worker-owned memo of immutable module words and layouts, not Vulkan objects.
 * Keys include all generator options; device changes clear it at quiescence.
 * Repeated states share a module without recompiling or copying its words.
 * Direct mapping bounds lookup work; the byte cap bounds retained payload. */
#define VK_SPEC_MODULE_SLOTS 64
#define VK_SPEC_MODULE_BYTES (4u << 20)
static struct {
    uint64_t hash;
    ShaderModuleCacheKey key;
    bool spirv_1_6, preserve_float32;
    ShaderSource *spirv;
} vk_spec_modules[VK_SPEC_MODULE_SLOTS];
static size_t vk_spec_module_bytes;
static unsigned vk_spec_module_victim;

static void vk_spec_module_evict(unsigned slot)
{
    if (vk_spec_modules[slot].spirv) {
        vk_spec_module_bytes -= vk_spec_modules[slot].spirv->len;
        pgraph_vk_shader_source_unref(vk_spec_modules[slot].spirv);
        vk_spec_modules[slot].spirv = NULL;
    }
}

/* Called by the worker, or after cancellation and acquire-observing zero
 * in-flight states: the producer alone can queue work, so it stays idle. */
static void vk_spec_modules_clear(void)
{
    for (unsigned i = 0; i < ARRAY_SIZE(vk_spec_modules); i++) {
        vk_spec_module_evict(i);
    }
    vk_spec_module_victim = 0;
    assert(vk_spec_module_bytes == 0);
}

/* The caller shares this immutable key digest with the completion record. */
static ShaderSource *vk_spec_compile_module(const ShaderModuleCacheKey *key,
                                             uint64_t hash)
{
    unsigned slot = hash % ARRAY_SIZE(vk_spec_modules);
    if (vk_spec_modules[slot].spirv &&
        vk_spec_modules[slot].hash == hash &&
        vk_spec_modules[slot].spirv_1_6 == pgraph_vk_spirv_1_6 &&
        vk_spec_modules[slot].preserve_float32 == pgraph_vk_preserve_float32 &&
        !memcmp(&vk_spec_modules[slot].key, key, sizeof(*key))) {
        return pgraph_vk_shader_source_ref(vk_spec_modules[slot].spirv);
    }
    ShaderSource *spirv = vk_module_spirv(key);
    if (spirv->len > VK_SPEC_MODULE_BYTES) {
        return spirv; /* do not retain unusually large programs */
    }
    vk_spec_module_evict(slot);
    while (vk_spec_module_bytes + spirv->len > VK_SPEC_MODULE_BYTES) {
        vk_spec_module_evict(vk_spec_module_victim);
        vk_spec_module_victim =
            (vk_spec_module_victim + 1) % ARRAY_SIZE(vk_spec_modules);
    }
    vk_spec_modules[slot].hash = hash;
    vk_spec_modules[slot].key = *key;
    vk_spec_modules[slot].spirv_1_6 = pgraph_vk_spirv_1_6;
    vk_spec_modules[slot].preserve_float32 = pgraph_vk_preserve_float32;
    vk_spec_modules[slot].spirv = pgraph_vk_shader_source_ref(spirv);
    vk_spec_module_bytes += spirv->len;
    return spirv;
}

/* Obtain each state's immutable module words and hand a reference over.
 * Only the worker accesses the memo while active; compilation touches no
 * Vulkan object; the render thread receives words and layouts through the SPSC. */
static void vk_spec_compile_state(const ShaderState *st, unsigned native_kind)
{
    ShaderModuleCacheKey keys[3];
    int n = vk_state_module_keys(st, vk_spec_push_constants, keys);
    for (int i = 0; i < n; i++) keys[i].native_kind = native_kind;
    uint64_t state_hash = xxh3_64((const uint8_t *)st, sizeof(*st), 0);
    for (int i = 0; i < n; i++) {
        uint64_t key_hash = xxh3_64((const uint8_t *)&keys[i], sizeof(keys[i]), 0);
        ShaderSource *spv = vk_spec_compile_module(&keys[i], key_hash);
        VkSpecDone fallback;
        void *record;
        bool reserved = retro_spsc_write_reserve(&vk_spec_out, &record,
                                                sizeof(VkSpecDone));
        if (!reserved) {
            record = &fallback;
        }
        /* The ring is byte-addressed: do not require typed alignment.
         * Preserve padding exactly, then publish only the finished record. */
        char *bytes = record;
        const size_t after_key = offsetof(VkSpecDone, key) + sizeof(keys[i]);
        uint64_t done_hash = i == n - 1 ? state_hash : 0;
        memset(bytes, 0, offsetof(VkSpecDone, key));
        memset(bytes + after_key, 0, sizeof(VkSpecDone) - after_key);
        memcpy(bytes + offsetof(VkSpecDone, key), &keys[i], sizeof(keys[i]));
        memcpy(bytes + offsetof(VkSpecDone, key_hash),
               &key_hash, sizeof(key_hash));
        memcpy(bytes + offsetof(VkSpecDone, spirv), &spv, sizeof(spv));
        memcpy(bytes + offsetof(VkSpecDone, state_hash),
               &done_hash, sizeof(done_hash));
        /* The out ring holds three records for each state the render
         * thread may have queued and not drained (vk_spec_queue bounds
         * that), so it has room; were it ever short, the record is dropped
         * and the state stays drawn as its sibling. */
        if (reserved) {
            retro_spsc_write_end(&vk_spec_out, sizeof(VkSpecDone));
        } else if (retro_spsc_write_pair(&vk_spec_out, &fallback,
                                         sizeof(fallback), NULL, 0) !=
                   sizeof(fallback)) {
            pgraph_vk_shader_source_unref(spv);
        }
    }
}

/* The input ring owns the immutable state until read_end. Keep that lend
 * through the compiler's last read instead of copying every complete record
 * to the worker stack. Byte-addressed wrapped/unaligned records retain one
 * bounded snapshot; incomplete records are left for the producer. */
static bool vk_spec_process_input(void)
{
    const void *record;
    size_t contiguous = retro_spsc_read_begin(&vk_spec_in, &record);
    if (contiguous >= sizeof(ShaderState) &&
        (uintptr_t)record % _Alignof(ShaderState) == 0) {
        unsigned native_kind = vk_spec_native_kind[vk_spec_native_read++ % VK_SPEC_RING];
        if (!retro_atomic_load_acquire_int(&vk_spec_cancel)) {
            vk_spec_compile_state(record, native_kind);
        }
        retro_spsc_read_end(&vk_spec_in, sizeof(ShaderState));
    } else {
        retro_spsc_read_end(&vk_spec_in, 0);
        if (!contiguous ||
            retro_spsc_read_avail(&vk_spec_in) < sizeof(ShaderState)) {
            return false;
        }
        ShaderState state;
        if (retro_spsc_read(&vk_spec_in, &state, sizeof(state)) != sizeof(state)) {
            return false;
        }
        unsigned native_kind = vk_spec_native_kind[vk_spec_native_read++ % VK_SPEC_RING];
        if (!retro_atomic_load_acquire_int(&vk_spec_cancel)) {
            vk_spec_compile_state(&state, native_kind);
        }
    }
    retro_atomic_fetch_sub_int(&vk_spec_inflight, 1);
    retro_eventcount_notify(&vk_spec_idle_ec);
    return true;
}

static bool vk_pre_process_input(void)
{
    unsigned read = (unsigned)retro_atomic_load_relaxed_int(&vk_pre_read);
    if (read == (unsigned)retro_atomic_load_acquire_int(&vk_pre_write)) {
        return false;
    }
    VkPreRequest *request = vk_pre_ring[read % VK_PRE_REQUESTS];
    if (retro_atomic_load_acquire_int(&vk_spec_cancel)) {
        retro_atomic_store_release_int(&request->phase, VK_PRE_CANCELLED);
    } else {
        for (unsigned i = 0; i < request->count; i++) {
            request->words[i] = vk_spec_compile_module(&request->keys[i],
                                                       request->hashes[i]);
        }
        if (request->kind == VK_PRE_FRAGMENT_NATIVE &&
            !retro_atomic_load_acquire_int(&vk_spec_cancel)) {
            request->status = pgraph_vk_create_shader_object_handle(&request->context,
                VK_SHADER_STAGE_FRAGMENT_BIT, request->words[0], &request->object);
            if (request->status == VK_SUCCESS && request->object &&
                !retro_atomic_load_acquire_int(&vk_spec_cancel)) {
                request->prepared = pgraph_vk_prepare_shader_object_metadata(
                    VK_SHADER_STAGE_FRAGMENT_BIT, request->words[0], request->object);
                request->object = VK_NULL_HANDLE;
                request->words[0] = NULL;
            }
        }
        /* Native creation is inside the same in-flight lifetime as compilation.
         * No request read survives publication; a lost/cancelled result remains
         * owned by this slot until the render-thread drain destroys it. */
        retro_atomic_store_release_int(&request->phase, VK_PRE_READY);
    }
    retro_atomic_store_release_int(&vk_pre_read, (int)(read + 1));
    retro_atomic_fetch_sub_int(&vk_spec_inflight, 1);
    retro_eventcount_notify(&vk_spec_idle_ec);
    return true;
}

static void vk_spec_worker_fn(void *opaque)
{
    for (;;) {
        bool worked = vk_spec_process_input();
        worked |= vk_pre_process_input();
        if (worked) {
            continue;
        }
        int key = retro_eventcount_prepare_wait(&vk_spec_ec);
        if (retro_spsc_read_avail(&vk_spec_in) ||
            retro_atomic_load_relaxed_int(&vk_pre_read) !=
                retro_atomic_load_acquire_int(&vk_pre_write)) {
            retro_eventcount_cancel_wait(&vk_spec_ec);
            continue;
        }
        retro_eventcount_commit_wait(&vk_spec_ec, key);
    }
    qemu_thread_run_atexit();
    return;
}

static void vk_spec_ready_push(const VkSpecDone *done)
{
    unsigned slot;
    if (vk_spec_ready_n < VK_SPEC_READY) {
        slot = vk_spec_ready_order[vk_spec_ready_n++];
    } else {
        slot = vk_spec_ready_order[0];
        pgraph_vk_shader_source_unref(vk_spec_ready[slot].spirv);
        vk_spec_ready_order[VK_SPEC_READY] = slot;
        if (++vk_spec_ready_order == vk_spec_ready_order_storage + VK_SPEC_READY_HEADROOM) {
            memmove(vk_spec_ready_order_storage, vk_spec_ready_order,
                    VK_SPEC_READY * sizeof(vk_spec_ready_order[0]));
            vk_spec_ready_order = vk_spec_ready_order_storage;
        }
    }
    vk_spec_ready[slot] = *done;
}

/* Lands what the worker handed back: the modules into the ready table,
 * the states' tracks to ADOPTED. Render thread only. */
static inline void vk_spec_finish_word_state(const VkSpecDone *done)
{
    if (done->state_hash) {
        vk_spec_undrained--;
        int t = vk_spec_find(done->state_hash);
        if (t >= 0) {
            vk_spec_track[t].phase = VK_SPEC_ADOPTED;
        }
    }
}

static inline void vk_spec_accept_word(const VkSpecDone *done)
{
    vk_spec_ready_push(done);
    vk_spec_finish_word_state(done);
}

static void vk_spec_drain_words(void)
{
    if (!vk_spec_started || vk_spec_undrained == 0) {
        return;
    }
    VkSpecDone d;
    while (retro_spsc_read(&vk_spec_out, &d, sizeof(d)) == sizeof(d)) {
        vk_spec_accept_word(&d);
    }
}

/* PFIFO owner only, before subsequent methods. Never retire a ready source
 * under its lock: full storage defers optional adoption to the existing flip
 * drain. Bounds are per invocation, not per outer PFIFO service pass. */
void pgraph_vk_service_seed_words(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    if (!r || !r->shader_objects.enabled || !vk_spec_started ||
        !vk_spec_undrained || vk_spec_ready_n >= VK_SPEC_READY) {
        return;
    }
    unsigned records = MIN(VK_SPEC_PENDING_WORDS,
                           VK_SPEC_READY - vk_spec_ready_n);
    unsigned states = VK_SPEC_PENDING_STATES;
    while (records && states) {
        const void *first, *second;
        size_t first_bytes;
        size_t bytes = retro_spsc_read_begin_pair(&vk_spec_out, &first,
            &first_bytes, &second, sizeof(VkSpecDone));
        if (bytes != sizeof(VkSpecDone)) {
            if (bytes) {
                retro_spsc_read_end(&vk_spec_out, 0);
            }
            break;
        }
        VkSpecDone *done =
            &vk_spec_ready[vk_spec_ready_order[vk_spec_ready_n]];
        /* One copy into the final free owner, including a wrapped record.
         * Publish that owner before ending the queue's immutable lend. */
        memcpy(done, first, first_bytes);
        if (bytes > first_bytes) {
            memcpy((char *)done + first_bytes, second, bytes - first_bytes);
        }
        vk_spec_ready_n++;
        retro_spsc_read_end(&vk_spec_out, bytes);
        records--;
        vk_spec_finish_word_state(done);
        if (done->state_hash) {
            states--;
        }
    }
}

static void vk_spec_drain(void)
{
    if (!vk_spec_started) {
        return;
    }
    vk_spec_drain_words();
    /* Binding already services this completion path on unseen states. Adopt
     * pre-raster words here as well, before a draw could compile them again. */
    if (vk_pre_owner) {
        vk_pre_service(vk_pre_owner);
    }
}

/* Keep ownership/movement register pressure out of unsuccessful scans. */
static ShaderSource * __attribute__((noinline)) vk_spec_ready_take_at(unsigned i)
{
    unsigned slot = vk_spec_ready_order[i];
    VkSpecDone *d = &vk_spec_ready[slot];
    ShaderSource *spv = d->spirv;

    vk_spec_ready_remove_order(i, slot);
    d->spirv = NULL;
    return spv;
}

/* The worker's SPIR-V for a module key, taken out of the ready table,
 * or NULL: the caller then compiles it itself. The digest is reused from
 * the module-cache lookup. */
static ShaderSource *vk_spec_take_ready(const ShaderModuleCacheKey *key,
                                         uint64_t h)
{
    const unsigned *order = vk_spec_ready_order;
    for (unsigned i = 0; i < vk_spec_ready_n; i++) {
        unsigned slot = order[i];
        VkSpecDone *d = &vk_spec_ready[slot];
        if (d->key_hash == h && memcmp(&d->key, key, sizeof(*key)) == 0) {
            /* Keep ownership/movement register pressure out of miss scans. */
            return vk_spec_ready_take_at(i);
        }
    }
    return NULL;
}

/* The worker's track of state h: 0 when untracked. */
static int vk_spec_phase(uint64_t h)
{
    if (!vk_spec_started) {
        return 0;
    }
    vk_spec_drain();
    int t = vk_spec_find(h);
    return t >= 0 ? vk_spec_track[t].phase : 0;
}

/* Frees the track slot of a state whose words or pipeline have landed. */
static void vk_spec_release_adopted(uint64_t h)
{
    int t = vk_spec_find(h);
    if (t >= 0 && (vk_spec_track[t].phase == VK_SPEC_ADOPTED ||
                   vk_spec_track[t].phase == VK_SPEC_PIPE_LANDED)) {
        vk_spec_track[t].phase = 0;
    }
}

/* The pipeline worker's word on a state (draw.c): its whole pipeline is
 * being made, then is in the pipeline cache. */
void pgraph_vk_spec_pipeline_queued(uint64_t state_hash)
{
    int t = vk_spec_find(state_hash);
    if (t >= 0 && vk_spec_track[t].phase == VK_SPEC_ADOPTED) {
        vk_spec_track[t].phase = VK_SPEC_PIPE_QUEUED;
    }
}

void pgraph_vk_spec_pipeline_landed(uint64_t state_hash)
{
    int t = vk_spec_find(state_hash);
    if (t >= 0 && (vk_spec_track[t].phase == VK_SPEC_PIPE_QUEUED ||
                   vk_spec_track[t].phase == VK_SPEC_ADOPTED)) {
        vk_spec_track[t].phase = VK_SPEC_PIPE_LANDED;
    }
}

/* At finalize: the states queued are skipped, the one being compiled is
 * waited for (a fraction of a millisecond), then what landed and every
 * track are dropped. The worker stays, idle, for the next renderer. */
static GArray *vk_seed_pending;
static void vk_pre_clear(PGRAPHVkState *r)
{
    assert(!vk_pre_ready_lend);
    for (unsigned j = 0; j < VK_PRE_REQUESTS; j++) {
        VkPreRequest *request = &vk_pre_requests[j];
        if (request->prepared) {
            pgraph_vk_discard_shader_object_metadata(request->context.device, request->prepared);
            request->prepared = NULL;
        }
        if (request->object) {
            vkDestroyShaderEXT(request->context.device, request->object, NULL);
            request->object = VK_NULL_HANDLE;
        }
        for (unsigned i = 0; i < request->count; i++) {
            if (request->words[i]) {
                pgraph_vk_shader_source_unref(request->words[i]);
                request->words[i] = NULL;
            }
            if (request->modules[i]) {
                pgraph_vk_unref_shader_module(r, request->modules[i]);
                request->modules[i] = NULL;
            }
        }
        request->count = 0;
        retro_atomic_store_relaxed_int(&request->phase, VK_PRE_FREE);
    }
    vk_pre_live = 0;
    vk_pre_owner = NULL;
}

/* Optional native completion must not pass a negative exact cache entry to
 * the ordinary initializer: that path intentionally declines global mode. */
static int vk_pre_fragment_lookup(PGRAPHVkState *r, VkPreRequest *request)
{
    const ShaderModuleCacheKey *key = &request->keys[0];
    uint64_t hash = request->hashes[0];
    LruNode *node;
    QTAILQ_FOREACH(node, &r->shader_module_cache.bins[lru_hash_to_bin(&r->shader_module_cache, hash)], next_bin) {
        ShaderModuleCacheEntry *entry = container_of(node, ShaderModuleCacheEntry, node);
        if (node->hash != hash || memcmp(&entry->key, key, sizeof(*key))) continue;
        if (!entry->module_info || !entry->module_info->shader_object) return -1;
        pgraph_vk_ref_shader_module(entry->module_info);
        request->modules[0] = entry->module_info;
        return 1;
    }
    return 0;
}

/* Render-owner transfer only: no compiler/driver creation, heap allocation,
 * unrelated completion drains or global eviction. lookup_only leaves failed
 * and duplicate cleanup to the non-draw owner boundary. */
static bool vk_pre_finish_fragment(PGRAPHVkState *r, VkPreRequest *request,
                                  bool lookup_only)
{
    if (retro_atomic_load_acquire_int(&request->phase) != VK_PRE_READY ||
        request->kind != VK_PRE_FRAGMENT_NATIVE) return false;
    bool valid = r->shader_objects.enabled &&
        request->context.device == r->device &&
        request->context.generation == r->shader_objects.generation &&
        request->context.layout == r->descriptor_set_layout &&
        request->count == 1 && request->keys[0].kind == VK_SHADER_STAGE_FRAGMENT_BIT &&
        request->keys[0].native_kind == 1 && request->status == VK_SUCCESS &&
        request->prepared;
    int resident = valid ? vk_pre_fragment_lookup(r, request) : 0;
    if (resident < 0) valid = false;
    if (lookup_only && (!valid || resident)) {
        if (resident > 0) {
            pgraph_vk_unref_shader_module(r, request->modules[0]);
            request->modules[0] = NULL;
        }
        return resident > 0;
    }
    if (valid && !resident) {
        /* Optional admission cannot consume the last exact fallback
         * slots or poison shader-object mode on cache pressure. */
        if (r->shader_module_cache.num_free <= 3) {
            return false; /* optional work never walks the global LRU */
        }
        void (*saved_init)(Lru *, LruNode *, const void *) =
            r->shader_module_cache.init_node;
        r->shader_module_cache.init_node = shader_module_cache_entry_init_pre;
        vk_pre_ready_lend = request;
        request->modules[0] = get_and_ref_shader_module_for_key(r, &request->keys[0]);
        vk_pre_ready_lend = NULL;
        r->shader_module_cache.init_node = saved_init;
        valid = request->modules[0] != NULL;
    }
    if (request->prepared) {
        pgraph_vk_discard_shader_object_metadata(request->context.device, request->prepared);
        request->prepared = NULL;
    }
    if (request->object) {
        vkDestroyShaderEXT(request->context.device, request->object, NULL);
        request->object = VK_NULL_HANDLE;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(request->words); i++) {
        if (request->words[i]) {
            pgraph_vk_shader_source_unref(request->words[i]);
            request->words[i] = NULL;
        }
        if (request->modules[i]) {
            pgraph_vk_unref_shader_module(r, request->modules[i]);
            request->modules[i] = NULL;
        }
    }
    if (request->count == 1 && request->keys[0].kind == VK_SHADER_STAGE_FRAGMENT_BIT &&
        request->keys[0].native_kind == 1) vk_fragment_complete(r, &request->keys[0], valid);
    request->count = 0;
    retro_atomic_store_release_int(&request->phase, VK_PRE_FREE);
    vk_pre_live--;
    if (!vk_pre_live) vk_pre_owner = NULL;
    return valid;
}

void pgraph_vk_service_native_fragments(PGRAPHState *pg)
{
    if (!vk_pre_live) return;
    assert(!vk_pre_owner || vk_pre_owner == pg);
    for (unsigned j = 0; j < VK_PRE_REQUESTS; j++)
        vk_pre_finish_fragment(pg->vk_renderer_state, &vk_pre_requests[j], false);
}

static bool vk_pre_fragment_for_key(PGRAPHVkState *r,
                                     const ShaderModuleCacheKey *key)
{
    if (!vk_pre_live) return false;
    uint64_t hash = xxh3_64(key, sizeof(*key), 0);
    for (unsigned j = 0; j < VK_PRE_REQUESTS; j++) {
        VkPreRequest *request = &vk_pre_requests[j];
        if (retro_atomic_load_acquire_int(&request->phase) == VK_PRE_READY &&
            request->kind == VK_PRE_FRAGMENT_NATIVE && request->count == 1 &&
            request->hashes[0] == hash && !memcmp(&request->keys[0], key, sizeof(*key))) {
            return vk_pre_finish_fragment(r, request, true);
        }
    }
    return false;
}

static void vk_pre_service(PGRAPHState *pg)
{
    if (!vk_pre_live) {
        return;
    }
    PGRAPHVkState *r = pg->vk_renderer_state;
    for (unsigned j = 0; j < VK_PRE_REQUESTS; j++) {
        VkPreRequest *request = &vk_pre_requests[j];
        int phase = retro_atomic_load_acquire_int(&request->phase);
        if (phase == VK_PRE_READY && request->kind == VK_PRE_FRAGMENT_NATIVE) {
            vk_pre_finish_fragment(r, request, false);
            continue;
        }
        if (phase == VK_PRE_READY) {
            assert(!vk_pre_ready_lend);
            void (*saved_init)(Lru *, LruNode *, const void *) =
                r->shader_module_cache.init_node;
            assert(saved_init == shader_module_cache_entry_init);
            r->shader_module_cache.init_node = shader_module_cache_entry_init_pre;
            vk_pre_ready_lend = request;
            for (unsigned i = 0; i < request->count; i++) {
                request->modules[i] = get_and_ref_shader_module_for_key(r,
                                                        &request->keys[i]);
                /* A cache hit needs no words; the request still owns them. */
                if (request->words[i]) {
                    pgraph_vk_shader_source_unref(request->words[i]);
                    request->words[i] = NULL;
                }
            }
            vk_pre_ready_lend = NULL;
            r->shader_module_cache.init_node = saved_init;
            retro_atomic_store_relaxed_int(&request->phase, VK_PRE_ADOPTED);
            phase = VK_PRE_ADOPTED;
        }
        if (phase == VK_PRE_ADOPTED) {
            ShaderModuleInfo *geom = request->count == 2 ? request->modules[0] : NULL;
            ShaderModuleInfo *vsh = request->modules[request->count - 1];
            if (pgraph_vk_pre_library_ready(pg, &request->pipeline, vsh, geom)) {
                /* The pipeline slot consumed or released both references. */
                memset(request->modules, 0, sizeof(request->modules));
                request->count = 0;
                retro_atomic_store_relaxed_int(&request->phase, VK_PRE_FREE);
                vk_pre_live--;
            }
        }
    }
    if (!vk_pre_live) {
        vk_pre_owner = NULL;
    }
}

static void vk_spec_quiesce(PGRAPHVkState *r)
{
    vk_pre_owner = NULL;
    vk_fragment_count = 0;
    vk_fragment_dirty = false;
    vk_fragment_last_draw = 0;
    if (!vk_spec_started) {
        return;
    }
    retro_atomic_store_release_int(&vk_spec_cancel, 1);
    for (;;) {
        int key = retro_eventcount_prepare_wait(&vk_spec_idle_ec);
        if (retro_atomic_load_acquire_int(&vk_spec_inflight) == 0) {
            retro_eventcount_cancel_wait(&vk_spec_idle_ec);
            break;
        }
        retro_eventcount_commit_wait(&vk_spec_idle_ec, key);
    }
    retro_atomic_store_release_int(&vk_spec_cancel, 0);
    vk_pre_clear(r);
    vk_spec_drain();
    vk_spec_ready_clear();
    vk_spec_modules_clear();
    vk_spec_undrained = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(vk_spec_track); i++) {
        vk_spec_track[i].phase = 0;
    }
    if (vk_seed_pending) {
        g_array_free(vk_seed_pending, TRUE);
        vk_seed_pending = NULL;
    }
}

static bool vk_spec_start(void)
{
    if (!vk_spec_started) {
        if (!retro_spsc_init(&vk_spec_in, VK_SPEC_RING * sizeof(ShaderState)) ||
            !retro_spsc_init(&vk_spec_out, 3 * VK_SPEC_RING * sizeof(VkSpecDone)) ||
            !retro_eventcount_init(&vk_spec_ec) ||
            !retro_eventcount_init(&vk_spec_idle_ec)) {
            return false; /* no memory: retain the correct uncovered path */
        }
        for (unsigned i = 0; i < VK_SPEC_READY; i++) {
            vk_spec_ready_order[i] = i;
        }
        vk_spec_started = true;
        sthread_t *vk_spec_thread = sthread_create(vk_spec_worker_fn, NULL);
        if (!vk_spec_thread) abort();
        if (sthread_detach(vk_spec_thread)) abort();
    }
    return true;
}

/* The render thread exclusively owns the native module LRU. Borrow its
 * entries only during this scan, then pin all exact matches before calling
 * anything that can drain jobs or evict another cache owner. A partial hit
 * acquires nothing; worker preparation remains the miss path. */
static bool vk_pre_ref_resident_modules(PGRAPHVkState *r, VkPreRequest *request)
{
    ShaderModuleInfo *resident[2] = {0};
    for (unsigned i = 0; i < request->count; i++) {
        unsigned bin = lru_hash_to_bin(&r->shader_module_cache, request->hashes[i]);
        LruNode *node;
        QTAILQ_FOREACH(node, &r->shader_module_cache.bins[bin], next_bin) {
            if (node->hash != request->hashes[i]) {
                continue;
            }
            ShaderModuleCacheEntry *entry =
                container_of(node, ShaderModuleCacheEntry, node);
            if (entry->module_info &&
                !memcmp(&entry->key, &request->keys[i], sizeof(entry->key))) {
                resident[i] = entry->module_info;
                break;
            }
        }
        if (!resident[i]) {
            return false;
        }
    }
    for (unsigned i = 0; i < request->count; i++) {
        pgraph_vk_ref_shader_module(resident[i]);
        request->modules[i] = resident[i];
    }
    return true;
}

bool pgraph_vk_queue_pre_modules(PGRAPHState *pg, const ShaderState *state,
                                  const VkPrewarmState *pipeline)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    assert(!vk_pre_owner || vk_pre_owner == pg);
    vk_pre_service(pg);
    if (vk_pre_live == VK_PRE_REQUESTS ||
        vk_pre_write_local - (unsigned)retro_atomic_load_acquire_int(&vk_pre_read) >= VK_PRE_REQUESTS ||
        !vk_spec_start()) {
        return false;
    }
    for (unsigned j = 0; j < VK_PRE_REQUESTS; j++) {
        VkPreRequest *request = &vk_pre_requests[j];
        if (retro_atomic_load_relaxed_int(&request->phase) != VK_PRE_FREE) {
            continue;
        }
        request->kind = VK_PRE_PRERASTER;
        request->count = vk_pre_state_module_keys(state,
                                    r->use_push_constants_for_uniform_attrs, request->keys);
        for (unsigned i = 0; i < request->count; i++) {
            request->hashes[i] = xxh3_64((const uint8_t *)&request->keys[i],
                                           sizeof(request->keys[i]), 0);
        }
        /* Other live slots own immutable keys/pipeline metadata until their
         * final adoption. A digest only filters: preserve different shader
         * keys and pipeline states even when their hashes collide. The
         * caller's pipeline is lent only for this synchronous comparison;
         * duplicate requests need no second metadata snapshot or queue job. */
        for (unsigned k = 0; k < VK_PRE_REQUESTS; k++) {
            VkPreRequest *pending = &vk_pre_requests[k];
            int phase = retro_atomic_load_acquire_int(&pending->phase);
            if ((phase == VK_PRE_QUEUED || phase == VK_PRE_READY ||
                 phase == VK_PRE_ADOPTED) && pending->count == request->count &&
                !memcmp(pending->hashes, request->hashes,
                        request->count * sizeof(request->hashes[0])) &&
                !memcmp(pending->keys, request->keys,
                        request->count * sizeof(request->keys[0])) &&
                !memcmp(&pending->pipeline, pipeline, sizeof(*pipeline))) {
                request->count = 0;
                return true;
            }
        }
        if (vk_pre_ref_resident_modules(r, request)) {
            ShaderModuleInfo *geom = request->count == 2 ? request->modules[0] : NULL;
            ShaderModuleInfo *vsh = request->modules[request->count - 1];
            if (pgraph_vk_pre_library_ready(pg, pipeline, vsh, geom)) {
                /* Consumed by the native pipeline slot or released on hit. */
                memset(request->modules, 0, sizeof(request->modules));
                request->count = 0;
                return true;
            }
            /* Pipeline pressure: the final request slot owns both references
             * and this bounded snapshot through its later ADOPTED retry. */
            request->pipeline = *pipeline;
            retro_atomic_store_relaxed_int(&request->phase, VK_PRE_ADOPTED);
            vk_pre_owner = pg;
            vk_pre_live++;
            return true;
        }
        request->pipeline = *pipeline;
        /* Key storage is final before the pointer publication. No key or
         * shader payload clone crosses this queue handoff. */
        retro_atomic_store_relaxed_int(&request->phase, VK_PRE_QUEUED);
        vk_pre_ring[vk_pre_write_local % VK_PRE_REQUESTS] = request;
        vk_pre_owner = pg;
        vk_pre_live++;
        retro_atomic_fetch_add_int(&vk_spec_inflight, 1);
        retro_atomic_store_release_int(&vk_pre_write, (int)++vk_pre_write_local);
        retro_eventcount_notify(&vk_spec_ec);
        return true;
    }
    return false;
}

static inline QEMU_ALWAYS_INLINE void vk_spec_queue_impl(
    uint64_t h, const ShaderState *st, const ShaderStateView *view)
{
    if (!vk_spec_start()) {
        return;
    }
    if (vk_spec_find(h) >= 0) {
        return;
    }
    /* What landed is taken in first; then there is room for the state's
     * modules in the out ring only while fewer than the ring's states are
     * queued and undrained (a cancelled state leaves no record: its slot
     * frees with the tracks at quiesce). */
    vk_spec_drain();
    if (vk_spec_undrained >= VK_SPEC_RING) {
        return; /* full: the next meeting queues it */
    }
    for (unsigned i = 0; i < ARRAY_SIZE(vk_spec_track); i++) {
        if (!vk_spec_track[i].phase) {
            /* Publish target metadata before the SPSC state. A slot cannot
             * wrap until its state is drained (undrained < VK_SPEC_RING). */
            vk_spec_native_kind[vk_spec_native_write % VK_SPEC_RING] = vk_spec_requested_native_kind;
            size_t written = view ?
                retro_spsc_write_pair(&vk_spec_in, view->head, VK_SHADER_HEAD_BYTES,
                                      &view->tail, sizeof(view->tail)) :
                retro_spsc_write(&vk_spec_in, st, sizeof(*st));
            if (written != sizeof(ShaderState)) {
                return; /* full: the next meeting queues it */
            }
            vk_spec_native_write++;
            vk_spec_track[i].hash = h;
            vk_spec_track[i].phase = VK_SPEC_QUEUED;
            vk_spec_undrained++;
            retro_atomic_fetch_add_int(&vk_spec_inflight, 1);
            retro_eventcount_notify(&vk_spec_ec);
            break;
        }
    }
}

static void vk_spec_queue(uint64_t h, const ShaderState *st)
{
    vk_spec_queue_impl(h, st, NULL);
}

static void vk_spec_queue_view(uint64_t h, const ShaderStateView *view)
{
    vk_spec_queue_impl(h, NULL, view);
}

/* Only resolved ordinary native fragments used by an emitted guest draw enter
 * this section. Section3, sibling expansion and speculative worker keys are
 * deliberately not evidence of native fragment demand. No pointers persist. */
#define VK_FRAGMENT_DEMAND_VERSION 1u
#define VK_FRAGMENT_DEMAND_DRAW 1u
#define VK_FRAGMENT_DEMAND_CAP 64u
#define VK_FRAGMENT_WANT 0
#define VK_FRAGMENT_QUEUED 1
#define VK_FRAGMENT_READY 2
#define VK_FRAGMENT_FAILED 3
typedef struct VkFragmentDemand {
    uint32_t version, provenance;
    uint32_t spirv_1_6, preserve_float32;
    PshState state;
    GenPshGlslOptions options;
} VkFragmentDemand;
static VkFragmentDemand vk_fragment_demand[VK_FRAGMENT_DEMAND_CAP];
static unsigned vk_fragment_phase[VK_FRAGMENT_DEMAND_CAP];
static uint8_t vk_fragment_request_slot[VK_FRAGMENT_DEMAND_CAP];
static uint64_t vk_fragment_device_generation;

static void vk_fragment_key(const VkFragmentDemand *d, ShaderModuleCacheKey *key)
{
    memset(key, 0, sizeof(*key));
    key->kind = VK_SHADER_STAGE_FRAGMENT_BIT;
    key->native_kind = 1;
    key->psh.state = d->state;
    key->psh.glsl_opts = d->options;
}
static void vk_fragment_record(const PshState *state, VkFragmentDemand *d)
{
    memset(d, 0, sizeof(*d));
    d->version = VK_FRAGMENT_DEMAND_VERSION;
    d->provenance = VK_FRAGMENT_DEMAND_DRAW;
    d->spirv_1_6 = pgraph_vk_spirv_1_6;
    d->preserve_float32 = pgraph_vk_preserve_float32;
    d->state = *state;
    d->options.vulkan = true;
    d->options.ubo_binding = PSH_UBO_BINDING;
    d->options.tex_binding = PSH_TEX_BINDING;
}
static int vk_fragment_find(const VkFragmentDemand *d)
{
    for (unsigned i = 0; i < vk_fragment_count; i++)
        if (!memcmp(d, &vk_fragment_demand[i], sizeof(*d))) return i;
    return -1;
}
static bool vk_fragment_resident(PGRAPHVkState *r, const ShaderModuleCacheKey *key)
{
    uint64_t hash = xxh3_64(key, sizeof(*key), 0);
    LruNode *node;
    QTAILQ_FOREACH(node, &r->shader_module_cache.bins[lru_hash_to_bin(&r->shader_module_cache, hash)], next_bin) {
        ShaderModuleCacheEntry *entry = container_of(node, ShaderModuleCacheEntry, node);
        if (node->hash == hash && entry->module_info && entry->module_info->shader_object &&
            !memcmp(&entry->key, key, sizeof(*key))) return true;
    }
    return false;
}
static void vk_fragment_complete(PGRAPHVkState *r, const ShaderModuleCacheKey *key, bool ready)
{
    VkFragmentDemand d;
    vk_fragment_record(&key->psh.state, &d);
    int i = vk_fragment_find(&d);
    if (i >= 0) {
        vk_fragment_phase[i] = ready ? VK_FRAGMENT_READY : VK_FRAGMENT_FAILED;
        vk_fragment_request_slot[i] = 0;
    }
    (void)r;
}
static void vk_fragment_seed(void)
{
    unsigned n = 0;
    VkFragmentDemand *items = pgraph_seed_read(PGRAPH_SEED_VK_NATIVE_FRAGMENT_DRAW,
                                               sizeof(*items), &n);
    for (unsigned i = 0; items && i < n && vk_fragment_count < VK_FRAGMENT_DEMAND_CAP; i++) {
        VkFragmentDemand current;
        vk_fragment_record(&items[i].state, &current);
        /* Exact options and explicit provenance are mandatory. Legacy and
         * prepared/sibling state sections cannot implicitly opt into this. */
        if (memcmp(&current, &items[i], sizeof(current)) || vk_fragment_find(&current) >= 0) continue;
        vk_fragment_demand[vk_fragment_count] = current;
        vk_fragment_request_slot[vk_fragment_count] = 0;
        vk_fragment_phase[vk_fragment_count++] = VK_FRAGMENT_WANT;
    }
    g_free(items);
}
void pgraph_vk_fragment_native_draw(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    ShaderBinding *binding = r->shader_binding;
    if (!g_config.perf.shader_seeding || !r->shader_objects.draw || !binding ||
        !binding->shader_object_route || binding->ready_fragment_route ||
        !binding->psh.module_info || !binding->psh.module_info->shader_object ||
        binding->psh.module_info->ready_fragment_index) return;
    uint64_t identity = binding->psh.module_info->identity;
    if (identity == vk_fragment_last_draw) return;
    vk_fragment_last_draw = identity;
    if (vk_fragment_count == VK_FRAGMENT_DEMAND_CAP) return;
    VkFragmentDemand d;
    vk_fragment_record(&binding->state.psh, &d);
    if (vk_fragment_find(&d) >= 0) return;
    vk_fragment_demand[vk_fragment_count] = d;
    vk_fragment_request_slot[vk_fragment_count] = 0;
    vk_fragment_phase[vk_fragment_count++] = VK_FRAGMENT_READY;
    vk_fragment_dirty = true;
}
/* The session table contains only validated current-target records. Refill
 * from the current title before replacing: observations can precede seed
 * service or title identification. Stale targets cannot consume its cap. */
static void vk_fragment_write(void)
{
    if (!g_config.perf.shader_seeding || !vk_fragment_dirty ||
        !vk_fragment_count || !pgraph_seed_game_tag()) return;
    vk_fragment_seed();
    if (pgraph_seed_write(PGRAPH_SEED_VK_NATIVE_FRAGMENT_DRAW,
                         sizeof(VkFragmentDemand), vk_fragment_demand,
                         vk_fragment_count)) {
        vk_fragment_dirty = false;
    }
}

static bool vk_fragment_ordinary_needed(PGRAPHVkState *r, const PshState *state)
{
    if (!g_config.perf.shader_seeding || !vk_fragment_count) {
        r->shader_objects.waiting_fragment = 0;
        return false;
    }
    VkFragmentDemand d;
    vk_fragment_record(state, &d);
    int i = vk_fragment_find(&d);
    if (i < 0) { r->shader_objects.waiting_fragment = 0; return false; }
    r->shader_objects.waiting_fragment = i + 1;
    ShaderModuleCacheKey key;
    vk_fragment_key(&d, &key);
    if (vk_fragment_resident(r, &key) || vk_pre_fragment_for_key(r, &key)) {
        r->shader_objects.waiting_fragment = 0;
        return false;
    }
    if (vk_fragment_phase[i] == VK_FRAGMENT_READY) vk_fragment_phase[i] = VK_FRAGMENT_WANT;
    return true; /* optional preparation is never a draw-side wait */
}
static void vk_fragment_service(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    if (!r->shader_objects.enabled || !g_config.perf.shader_seeding) return;
    vk_pre_service(pg);
    for (unsigned i = 0; i < vk_fragment_count; i++) {
        if (vk_fragment_phase[i] != VK_FRAGMENT_WANT) continue;
        if (vk_pre_live == VK_PRE_REQUESTS ||
            vk_pre_write_local - (unsigned)retro_atomic_load_acquire_int(&vk_pre_read) >= VK_PRE_REQUESTS ||
            !vk_spec_start()) return;
        VkPreRequest *request = NULL;
        for (unsigned j = 0; j < VK_PRE_REQUESTS; j++)
            if (retro_atomic_load_acquire_int(&vk_pre_requests[j].phase) == VK_PRE_FREE) {
                request = &vk_pre_requests[j]; break;
            }
        if (!request) return;
        vk_fragment_key(&vk_fragment_demand[i], &request->keys[0]);
        if (vk_fragment_resident(r, &request->keys[0])) {
            vk_fragment_phase[i] = VK_FRAGMENT_READY;
            continue;
        }
        request->kind = VK_PRE_FRAGMENT_NATIVE;
        request->fragment_index = i + 1;
        vk_fragment_request_slot[i] = (uint8_t)(request - vk_pre_requests) + 1;
        request->count = 1;
        request->hashes[0] = xxh3_64(&request->keys[0], sizeof(request->keys[0]), 0);
        request->object = VK_NULL_HANDLE;
        request->status = VK_NOT_READY;
        request->context = (VkShaderObjectCreateContext) {
            .device = r->device, .layout = r->descriptor_set_layout,
            .generation = r->shader_objects.generation,
            .push_constants = r->use_push_constants_for_uniform_attrs,
            .geometry_shader = r->shader_objects.features.geometryShader,
        };
        retro_atomic_store_relaxed_int(&request->phase, VK_PRE_QUEUED);
        vk_pre_ring[vk_pre_write_local % VK_PRE_REQUESTS] = request;
        vk_pre_owner = pg;
        vk_pre_live++;
        vk_fragment_phase[i] = VK_FRAGMENT_QUEUED;
        retro_atomic_fetch_add_int(&vk_spec_inflight, 1);
        retro_atomic_store_release_int(&vk_pre_write, (int)++vk_pre_write_local);
        retro_eventcount_notify(&vk_spec_ec);
    }
}

static GArray *vk_pump_states; /* renderer-lifetime covers then seed states */
static bool vk_seed_done, vk_seed_title_done;

static void vk_pump_remember(const ShaderState *st)
{
    if (!vk_pump_states) {
        vk_pump_states = g_array_new(FALSE, FALSE, sizeof(ShaderState));
    }
    g_array_append_val(vk_pump_states, *st);
}

const ShaderState *pgraph_vk_seed_pump_states(unsigned *count)
{
    if (!vk_pump_states) {
        *count = 0;
        return NULL;
    }
    *count = vk_pump_states->len;
    return (const ShaderState *)vk_pump_states->data;
}

/* The states the seed names, in the order they are queued: the covers
 * (few dynamic siblings serve many specialised states) first, then the
 * states themselves, so a known state's words are there at its first
 * meeting rather than compiled then. Fed to the worker a ring's worth at a
 * time, per flip (vk_seed_step), as the ring frees. */
static unsigned vk_seed_next;

static void vk_seed_siblings(bool title)
{
    if (!g_config.perf.shader_seeding) {
        return;
    }
    const char *tag = pgraph_seed_game_tag();
    if (!tag) {
        return;
    }
    unsigned n = 0;
    ShaderState *states = title
        ? pgraph_seed_title_read(PGRAPH_SEED_VK_STATES, sizeof(ShaderState),
                                 &n)
        : pgraph_seed_dict_read(PGRAPH_SEED_VK_STATES, sizeof(ShaderState),
                                &n);

    /* Learn like GL: the game's own seed (Vulkan section) is queued with the
     * embedded dictionary, and what the session drew is written back at
     * shutdown (vk_seed_write). */
    unsigned n_local = 0;
    ShaderState *local = title
        ? NULL : pgraph_seed_read(PGRAPH_SEED_VK_STATES, sizeof(ShaderState),
                                  &n_local);
    if (!states && !local) {
        return;
    }
    vk_seed_pending = g_array_new(FALSE, FALSE, sizeof(ShaderState));
    vk_seed_next = 0;
    /* One queue slot per distinct cover. */
    GHashTable *seen = pgraph_seed_hash_set_new();
    for (int src = 0; src < 2; src++) {
        ShaderState *arr = src ? local : states;
        unsigned cnt = src ? n_local : n;
        for (unsigned i = 0; arr && i < cnt; i++) {
            pgraph_glsl_psh_migrate_seed(&arr[i].psh);
            ShaderState fb = arr[i];
            if (!pgraph_glsl_psh_canonicalize_dynamic(&fb.psh)) {
                continue;
            }
            uint64_t h = xxh3_64((const uint8_t *)&fb, sizeof(fb), 0);
            if (!pgraph_seed_hash_set_add(seen, h)) {
                continue;
            }
            g_array_append_val(vk_seed_pending, fb);
            vk_pump_remember(&fb);
        }
    }
    for (int src = 0; src < 2; src++) {
        ShaderState *arr = src ? local : states;
        unsigned cnt = src ? n_local : n;
        for (unsigned i = 0; arr && i < cnt; i++) {
            uint64_t h = xxh3_64((const uint8_t *)&arr[i], sizeof(arr[i]), 0);
            if (!pgraph_seed_hash_set_add(seen, h)) {
                continue;
            }
            g_array_append_val(vk_seed_pending, arr[i]);
            vk_pump_remember(&arr[i]);
        }
    }
    g_hash_table_destroy(seen);
    g_free(states);
    g_free(local);
}

/* Per flip: the next seed states, as many as the worker's ring takes. */
static void vk_seed_step(void)
{
    if (!vk_seed_pending) {
        /* The last worker may publish after the input array was released.
         * Service words only: native prewarm already has its own flip owner. */
        vk_spec_drain_words();
        return;
    }
    vk_spec_drain();
    while (vk_seed_next < vk_seed_pending->len &&
           vk_spec_undrained < VK_SPEC_RING) {
        const ShaderState *st =
            &g_array_index(vk_seed_pending, ShaderState, vk_seed_next);
        vk_spec_queue(xxh3_64((const uint8_t *)st, sizeof(*st), 0), st);
        vk_seed_next++;
    }
    if (vk_seed_next == vk_seed_pending->len) {
        g_array_free(vk_seed_pending, TRUE);
        vk_seed_pending = NULL;
    }
}

/* True once the worker has landed this state's SPIR-V (or a binding
 * already exists): module creation then takes the words, never compiles. */
bool pgraph_vk_seed_spv_ready_hash(uint64_t h)
{
    if (vk_seen_contains(h)) {
        return true;
    }
    return vk_spec_phase(h) >= VK_SPEC_ADOPTED;
}

struct VkSeedCollect {
    GArray *states;
};

static void vk_seed_collect(Lru *lru, LruNode *node, void *opaque)
{
    struct VkSeedCollect *c = opaque;
    ShaderBinding *b = container_of(node, ShaderBinding, node);
    g_array_append_val(c->states, b->state);
}

/* Union of the seed on disk and what this session drew, capped; a session
 * that met nothing new leaves the file alone (GL rule: a short session
 * must never shrink a seed learned over a long one). */
static void vk_seed_write(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    if (!g_config.perf.shader_seeding) {
        return;
    }
    struct VkSeedCollect c = {
        .states = g_array_new(FALSE, FALSE, sizeof(ShaderState)),
    };
    lru_visit_active(&r->shader_cache, vk_seed_collect, &c);
    unsigned total = 0;
    unsigned added = c.states->len ?
        pgraph_seed_merge(PGRAPH_SEED_VK_STATES, sizeof(ShaderState),
                          c.states->data, c.states->len, 4096, &total) : 0;
    if (added) {
        fprintf(stderr, "nv2a: vk shader seed written (%u states, %u new)\n",
                total, added);
    }
    g_array_free(c.states, TRUE);
    vk_fragment_write();
}

/* After a vmstate load/flush the source arrays changed behind every cache. */
void pgraph_vk_uniform_sources_invalidate(PGRAPHVkState *r)
{
    r->vsh_uni_src.valid = false;
    r->vsh_uni_src.ff_valid = false;
    r->uni_last_pushed[0] = NULL;
    r->uni_last_pushed[1] = NULL;
    r->uni_last_pushed[2] = NULL;
    r->uniform_epoch++;
    r->uniform_upload_epoch++;
}

/* Compare directly with this module's packed UBO, not a duplicate value
 * cache. Module lifetime owns the metadata; state loads invalidate it by
 * epoch without walking modules or clearing a large shadow allocation. */
static bool vk_apply_uniform_updates(PGRAPHVkState *r,
                                     ShaderUniformLayout *layout,
                                     const UniformInfo *info, int *locs,
                                     void *values, size_t count,
                                     ShaderModuleInfo *mod,
                                     const int8_t *sections, bool live)
{
    bool valid = mod->uniform_valid && mod->uniform_epoch == r->uniform_epoch;
    bool skip[UNISEC__COUNT] = { !live };
    if (sections && valid) {
        for (unsigned s = UNISEC_LIVE + 1; s < UNISEC__COUNT; s++) {
            skip[s] = mod->uniform_sec_gen[s] == r->vsh_uni_src.gen[s];
        }
    }
    bool changed = false;
    if (sections && locs[VshUniform_c] != -1) {
        const ShaderUniform *u = &layout->uniforms[locs[VshUniform_c] - 1];

        assert(u->offset + sizeof(r->vsh_uni_src.values.c) <=
               layout->total_size);
        if (!valid) {
            vsh_rows_read(&mod->reads, u->offset, &mod->uniform_rows);
        }
        changed = vsh_rows_write(&r->vsh_uni_src, &mod->uniform_rows, valid,
                                 mod->uniform_sec_gen[UNISEC_VSHC],
                                 (char *)layout->allocation + u->offset) ||
                  !valid;
        skip[UNISEC_VSHC] = true;
    }
    for (size_t i = 0; i < count; i++) {
        if (locs[i] == -1 || (sections && skip[(unsigned)sections[i]])) {
            continue;
        }
        const void *value = (const char *)values + info[i].val_offs;
        changed |= uniform_update(layout, locs[i], value,
                                   info[i].size * info[i].count, !valid);
    }
    if (changed) {
        mod->uniform_staged_valid = false;
    }
    mod->uniform_valid = true;
    mod->uniform_epoch = r->uniform_epoch;
    if (sections) {
        memcpy(mod->uniform_sec_gen, r->vsh_uni_src.gen,
                sizeof(mod->uniform_sec_gen));
    }
    return changed;
}

/* Whether the module holds the values of these inputs already */
static bool vk_uniforms_held(PGRAPHVkState *r, ShaderModuleInfo *mod,
                             const UniformInputs *in)
{
    bool same = uniform_inputs_same(&mod->uniform_inputs, in);

    return same && mod->uniform_valid && mod->uniform_epoch == r->uniform_epoch;
}

static void set_psh_texscale_values(PGRAPHState *pg,
                                    PshUniformValues *psh_values)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    for (int i = 0; i < 4; i++) {
        assert(r->texture_bindings[i] != NULL);
        float scale = r->texture_bindings[i]->key.scale;

        BasicColorFormatInfo f_basic =
            kelvin_color_format_info_map[r->texture_bindings[i]
                                             ->key.state.color_format];
        if (!f_basic.linear) {
            scale = 1.0;
        }

        if (r->texture_bindings[i]->key.state.color_format ==
                NV097_SET_TEXTURE_FORMAT_COLOR_LU_IMAGE_DEPTH_Y16_FLOAT &&
            pgraph_is_texture_enabled(pg, i) &&
            !r->texture_bindings[i]->depth_source_copy) {
            scale = -scale;
        }
        psh_values->texScale[i] = scale;
    }
}

/* The constants this draw had a frame ago behind its own, and the frame's
 * jitter in clip space (glsl/motion.c) */
static bool vk_motion_uniforms(PGRAPHState *pg, ShaderBinding *binding,
                               bool own_changed)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    ShaderModuleInfo *mod = binding->vsh.module_info;
    uint8_t *ubo = mod->uniforms.allocation;
    size_t own = mod->mv_own, size = mod->uniforms.total_size;
    const uint8_t *was;
    float j[4] = { 0, 0, 0, 0 };
    unsigned int w, h;
    bool changed = false, same;

    if (!mod->mv_members || !r->color_binding) {
        mod->mv_last.frame = 0;
        return false;
    }
    /* matched by the vertex stage, whose block this is: the draw keeps
     * its match when its state goes from a sibling's stages to its own */
    was = pgraph_motion_prev(r->mo, mod, pgraph_motion_geometry(pg), ubo, own,
                             &mod->mv_last, own_changed, &same);
    w = MAX(r->color_binding->image_ci.extent.width, 1);
    h = MAX(r->color_binding->image_ci.extent.height, 1);
    pgraph_motion_jitter(r->mo, &j[0], &j[1]);
    r->color_binding->mv_jitter[0] = j[0];
    r->color_binding->mv_jitter[1] = j[1];
    j[0] *= 2.0f / (float)w;
    j[1] *= 2.0f / (float)h;
    for (unsigned k = 0; !same && k < mod->mv_members; k++) {
        size_t from = mod->mv_map[k].from, to = mod->mv_map[k].to;
        size_t bytes = mod->mv_map[k].bytes;

        if (from + bytes <= own && to + bytes <= size &&
            memcmp(ubo + to, was + from, bytes)) {
            memcpy(ubo + to, was + from, bytes);
            changed = true;
        }
    }
    if (memcmp(ubo + mod->mv_jitter, j, sizeof(j))) {
        memcpy(ubo + mod->mv_jitter, j, sizeof(j));
        changed = true;
    }
    if (changed) {
        mod->uniform_staged_valid = false;
    }
    return changed;
}

/* Uniform sections tracked by their pgraph dirty markers
 * (glsl/uniform-cache.h; on VK only this path reads and clears them): a
 * clean section is not re-read, compared or copied, and no whole-block hash
 * runs per draw. */
static void update_shader_uniforms_tracked(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    ShaderBinding *binding = r->shader_binding;
    unsigned changed = 0;

    UniformInputs in;

    pgraph_vsh_uniform_inputs(pg, &binding->state.vsh,
                              binding->vsh.uniform_locs, &in);
    bool live = !vk_uniforms_held(r, binding->vsh.module_info, &in);
    pgraph_vsh_uniform_source_refresh(pg, &r->vsh_uni_src, &binding->state.vsh,
                                      binding->vsh.uniform_locs, live);
    if (vk_apply_uniform_updates(
        r, &binding->vsh.module_info->uniforms, VshUniformInfo,
        binding->vsh.uniform_locs, &r->vsh_uni_src.values, VshUniform__COUNT,
        binding->vsh.module_info, pgraph_vsh_uniform_section, live)) {
        changed |= 1;
    }

    if (vk_ready_vertex_parameters(pg, binding)) changed |= 1;
    if (r->motion && vk_motion_uniforms(pg, binding, changed)) changed |= 1;

    PshUniformValues psh_values;
    set_psh_texscale_values(pg, &psh_values);
    pgraph_psh_uniform_inputs(pg, binding->psh.uniform_locs, &in);
    for (int i = 0; i < 4; i++) {
        uniform_input_float(&in, psh_values.texScale[i]);
    }
    if (!vk_uniforms_held(r, binding->psh.module_info, &in)) {
        float scale[4];

        memcpy(scale, psh_values.texScale, sizeof(scale));
        pgraph_glsl_set_psh_uniform_values(pg, binding->psh.uniform_locs,
                                           &psh_values);
        memcpy(psh_values.texScale, scale, sizeof(scale));
        if (vk_apply_uniform_updates(
            r, &binding->psh.module_info->uniforms, PshUniformInfo,
            binding->psh.uniform_locs, &psh_values, PshUniform__COUNT,
            binding->psh.module_info, NULL, true)) {
            changed |= 2;
        }
    }
    if (vk_ready_fragment_parameters(binding)) changed |= 2;

    if (r->has_gs_ubo_binding) {
        if (vk_ready_geometry_parameters(pg, binding)) changed |= 4;
        ShaderModuleInfo *geometry = vk_ready_geometry_uniform_owner(r, binding);
        if (geometry != r->uni_last_pushed[2]) {
            r->uni_last_pushed[2] = geometry;
            changed |= 4;
        }
    }

    /* Track stage selection for draw-change statistics. Descriptor setup
     * can reuse an immutable snapshot when a selected module is unchanged. */
    if (binding->vsh.module_info != r->uni_last_pushed[0]) {
        changed |= 1;
        r->uni_last_pushed[0] = binding->vsh.module_info;
    }
    if (binding->psh.module_info != r->uni_last_pushed[1]) {
        changed |= 2;
        r->uni_last_pushed[1] = binding->psh.module_info;
    }

    r->uniforms_changed |= changed;
}

static void update_shader_uniforms(PGRAPHState *pg)
{
    NV2A_VK_DGROUP_BEGIN("%s", __func__);

    PGRAPHVkState *r = pg->vk_renderer_state;
    nv2a_profile_inc_counter(NV2A_PROF_SHADER_BIND);

    assert(r->shader_binding);
    update_shader_uniforms_tracked(pg);
    nv2a_profile_inc_counter(r->uniforms_changed ?
                                 NV2A_PROF_SHADER_UBO_DIRTY :
                                 NV2A_PROF_SHADER_UBO_NOTDIRTY);

    NV2A_VK_DGROUP_END();
}

/* Readiness is an exact cache query, never a cache initializer. The render
 * thread owns these nodes through the caller's synchronous selection. */
ShaderBinding *pgraph_vk_ready_shader_binding(PGRAPHVkState *r,
                                              const ShaderState *state,
                                              uint64_t hash)
{
    unsigned bin = lru_hash_to_bin(&r->shader_cache, hash);
    LruNode *node;
    QTAILQ_FOREACH(node, &r->shader_cache.bins[bin], next_bin) {
        if (node->hash != hash) {
            continue;
        }
        ShaderBinding *binding = container_of(node, ShaderBinding, node);
        if (binding->shader_object_route == (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) &&
            binding->ready_fragment_route == r->ready_fragment.route &&
            binding->ready_vertex_route == r->ready_vertex.route &&
            !memcmp(&binding->state, state, sizeof(*state)) &&
            binding->vsh.module_info && binding->psh.module_info &&
            (!pgraph_glsl_need_geom(&state->geom) || binding->geom.module_info)) {
            return binding;
        }
    }
    return NULL;
}

typedef struct ReadyBindingInput {
    const ShaderState *state;
    ShaderModuleInfo *vsh, *geom, *psh;
} ReadyBindingInput;

static bool ready_binding_compare(Lru *lru, LruNode *node, const void *key)
{
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    const ReadyBindingInput *input = key;
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    return binding->shader_object_route != (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) ||
           binding->ready_fragment_route != r->ready_fragment.route ||
           binding->ready_vertex_route != r->ready_vertex.route || memcmp(&binding->state, input->state, sizeof(binding->state));
}

static void ready_binding_init(Lru *lru, LruNode *node, const void *key)
{
    PGRAPHVkState *r = container_of(lru, PGRAPHVkState, shader_cache);
    const ReadyBindingInput *input = key;
    ShaderBinding *binding = container_of(node, ShaderBinding, node);
    binding->ready_vertex_route = r->ready_vertex.route;
    binding->ready_fragment_route = r->ready_fragment.route;
    binding->shader_object_route = r->shader_objects.enabled && !r->shader_objects.ordinary_lookup;
    /* Final cache identity owns its state; the synchronous input is a lend.
     * References were acquired together before publishing this owner. */
    memcpy(&binding->state, input->state, sizeof(binding->state));
    binding->vsh.module_info = input->vsh;
    binding->geom.module_info = input->geom;
    binding->psh.module_info = input->psh;
    update_shader_uniform_locs(binding);
}

/* Only called for a proven ready PSO after ordinary shader selection has
 * completed. Never invoke the module/compiler initializer to fill a miss. */
ShaderBinding *pgraph_vk_materialize_ready_shader_binding(PGRAPHVkState *r,
                                  const ShaderState *state, uint64_t hash)
{
    ShaderBinding *ready = pgraph_vk_ready_shader_binding(r, state, hash);
    if (ready) {
        return ready;
    }
    /* An incomplete exact entry is not a miss we may initialize through a
     * second lookup: it would hit without consuming the new references. */
    LruNode *node;
    unsigned bin = lru_hash_to_bin(&r->shader_cache, hash);
    QTAILQ_FOREACH(node, &r->shader_cache.bins[bin], next_bin) {
        ShaderBinding *binding = container_of(node, ShaderBinding, node);
        if (node->hash == hash && binding->shader_object_route == (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) &&
            binding->ready_fragment_route == r->ready_fragment.route &&
            binding->ready_vertex_route == r->ready_vertex.route &&
            !memcmp(&binding->state, state, sizeof(*state))) {
            return NULL;
        }
    }
    ShaderBinding *full = r->shader_binding;
    if (!r->shader_cache.num_free || !full ||
        full->shader_object_route != (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) ||
        full->ready_fragment_route != r->ready_fragment.route ||
        full->ready_vertex_route != r->ready_vertex.route || !full->vsh.module_info ||
        memcmp(&full->state, state, offsetof(ShaderState, psh)) ||
        pgraph_glsl_ui_clamp_stage(&full->state.psh) !=
            pgraph_glsl_ui_clamp_stage(&state->psh) ||
        (pgraph_glsl_need_geom(&state->geom) && !full->geom.module_info)) {
        return NULL;
    }
    /* Vertex/geometry modules are borrowed from the exact current binding.
     * Only a fragment lookup key is constructed; no vertex program clone.
     * The unused union tail is canonical zero metadata, not shader words. */
    ShaderModuleCacheKey key = {0};
    key.kind = VK_SHADER_STAGE_FRAGMENT_BIT;
    key.native_kind = (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) ? 1 : 0;
    key.psh.state = state->psh;
    key.psh.glsl_opts.vulkan = true;
    key.psh.glsl_opts.ubo_binding = PSH_UBO_BINDING;
    key.psh.glsl_opts.tex_binding = PSH_TEX_BINDING;
    uint64_t module_hash = xxh3_64((const uint8_t *)&key, sizeof(key), 0);
    ShaderModuleInfo *psh = r->ready_fragment.route ? vk_ready_fragment_find(r, &state->psh) : NULL;
    bin = lru_hash_to_bin(&r->shader_module_cache, module_hash);
    QTAILQ_FOREACH(node, &r->shader_module_cache.bins[bin], next_bin) {
        if (psh) break;
        ShaderModuleCacheEntry *entry =
            container_of(node, ShaderModuleCacheEntry, node);
        if (node->hash == module_hash && entry->module_info &&
            !memcmp(&entry->key, &key, sizeof(key))) {
            psh = entry->module_info;
            break;
        }
    }
    if (!psh) {
        return NULL;
    }
    ReadyBindingInput input = {
        .state = state, .vsh = full->vsh.module_info,
        .geom = full->geom.module_info, .psh = psh,
    };
    pgraph_vk_ref_shader_module(input.vsh);
    if (input.geom) {
        pgraph_vk_ref_shader_module(input.geom);
    }
    pgraph_vk_ref_shader_module(input.psh);
    static const LruKeyOps ops = {
        .init_node = ready_binding_init,
        .compare_nodes = ready_binding_compare,
    };
    /* The preceding exact miss and free-node check preclude eviction of
     * the current binding. No draining/reentrant initializer runs here. */
    node = lru_lookup_with_ops(&r->shader_cache, hash, &input, &ops);
    return container_of(node, ShaderBinding, node);
}

/* Called only after an exact ready pipeline and binding have been proven.
 * No shader-cache mutation occurs between probe and this proven-hit touch. */
void pgraph_vk_use_ready_shader_binding(PGRAPHState *pg, ShaderBinding *binding)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    assert(binding->shader_object_route == (r->shader_objects.enabled && !r->shader_objects.ordinary_lookup) &&
           binding->ready_fragment_route == r->ready_fragment.route &&
           binding->ready_vertex_route == r->ready_vertex.route);
    ShaderBinding *ready = get_shader_binding_for_state(r, &binding->state,
                                                        binding->node.hash);
    assert(ready == binding);
    r->shader_binding = ready;
    r->shader_bindings_changed = true;
    update_shader_uniforms(pg);
}

static __attribute__((noinline)) ShaderBinding *vk_try_sibling_binding(
    PGRAPHVkState *r, const ShaderState *state, uint64_t h, int phase)
{
    ShaderStateView fb;
    fb.head = state;
    memcpy(&fb.tail.psh, &state->psh, sizeof(fb.tail.psh));
    if (pgraph_glsl_psh_canonicalize_dynamic(&fb.tail.psh)) {
        memcpy(fb.tail.prefix,
               (const uint8_t *)state + VK_SHADER_HEAD_BYTES,
               sizeof(fb.tail.prefix));
        uint64_t fh = xxh3_64_pair(fb.head, VK_SHADER_HEAD_BYTES,
                                   &fb.tail, sizeof(fb.tail), 0);
        int sphase = fh != h ? vk_spec_phase(fh) : 0;
        bool sib_ready =
            fh != h &&
            (vk_seen_contains(fh) ||
             sphase == VK_SPEC_ADOPTED ||
             sphase == VK_SPEC_PIPE_LANDED);
        if (sib_ready) {
            if (sphase == VK_SPEC_ADOPTED ||
                sphase == VK_SPEC_PIPE_LANDED) {
                vk_spec_release_adopted(fh);
            }
            if (!phase) {
                vk_spec_queue(h, state);
            } else if (phase == VK_SPEC_ADOPTED) {
                /* Its words landed: the draw path
                 * hands its pipeline to the worker
                 * under this draw's key. */
                r->ahead_state = *state;
                r->ahead_hash = h;
                r->ahead_valid = true;
            }
            nv2a_profile_inc_counter(
                NV2A_PROF_SHADER_FALLBACK);
            /* Keep the hashed sibling alive through lookup;
             * the cache owns its copy before this scope ends. */
            return get_shader_binding_for_view(r, &fb, fh);
        } else if (fh != h && !sphase) {
            /* The sibling, interpreter code, compiles
             * slower than the state: queue it; the
             * normal path serves until it lands. */
            vk_spec_queue_view(fh, &fb);
        } else if (phase == VK_SPEC_ADOPTED) {
            /* no sibling to draw with: the modules are
             * made from the words, the pipeline here */
            vk_spec_release_adopted(h);
        }
    } else if (phase == VK_SPEC_ADOPTED) {
        vk_spec_release_adopted(h);
    }
    return NULL;
}

static bool vk_try_pending_binding(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    uint64_t hash;
    const ShaderState *state = pgraph_vk_pending_shader_state(pg, &hash);
    if (state && !pgraph_glsl_check_shader_state_dirty(pg, state)) {
        ShaderBinding *binding = pgraph_vk_ready_shader_binding(r, state, hash);
        if (binding) {
            /* End the ring lend at this exact cache query. Only the proven
             * ready binding's own state enters the hit/promotion below. */
            r->shader_binding = get_shader_binding_for_state(r, &binding->state,
                                                             binding->node.hash);
            r->shader_bindings_changed = true;
            return true;
        }
    }
    /* Guest changes, generation changes, completion/reuse or owner eviction
     * must recapture real state, including a no-register-write completion. */
    r->sibling_retry = false;
    pg->program_data_dirty = true;
    return false;
}

void pgraph_vk_shader_objects_disable(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    if (!r->shader_objects.enabled) return;
    r->shader_objects.enabled = false; r->shader_objects.failed = true;
    r->ready_vertex.ready = r->ready_vertex.route = false;
    r->ready_fragment.ready = r->ready_fragment.route = false;
    r->shader_objects.draw = false;
    r->vi_last.valid = r->dyn_last.valid = false;
    r->sibling_retry = r->ahead_valid = false;
    r->uniforms_changed = r->has_gs_ubo_binding ? 7 : 3; pg->program_data_dirty = true;
    /* Already queued jobs retain their captured object-key target. Their
     * words can finish unused; new ordinary lookups cannot alias them. */
    vk_spec_requested_native_kind = 0;
    /* Release obsolete binding pins once, without waiting for recorded GPU
     * consumers. Their intrusive references retain the exact native owners. */
    r->shader_binding = NULL;
    lru_flush(&r->shader_cache);
    fprintf(stderr, "nv2a: shader-object admission declined; exact ordinary draw path selected\n");
}

void pgraph_vk_bind_shaders(PGRAPHState *pg)
{
    NV2A_VK_DGROUP_BEGIN("%s", __func__);

    PGRAPHVkState *r = pg->vk_renderer_state;
    r->shader_objects.ordinary_lookup = false;
    r->shader_bindings_changed = false;
    unsigned waiting = r->shader_objects.waiting_fragment;
    if (!g_config.perf.shader_seeding) r->shader_objects.waiting_fragment = waiting = 0;
    if (waiting && waiting <= vk_fragment_count &&
        vk_fragment_phase[waiting - 1] != VK_FRAGMENT_READY && r->shader_binding &&
        !r->shader_binding->shader_object_route &&
        !pgraph_glsl_check_shader_state_dirty(pg, &r->shader_binding->state)) {
        /* An unchanged ordinary fallback checks only its recorded slot's
         * publication: no state clone, hash or residency scan while waiting. */
        unsigned slot = vk_fragment_request_slot[waiting - 1];
        bool installed = slot && slot <= VK_PRE_REQUESTS &&
            vk_pre_requests[slot - 1].fragment_index == waiting &&
            vk_pre_finish_fragment(r, &vk_pre_requests[slot - 1], true);
        if (!installed) {
            r->shader_objects.ordinary_lookup = true;
            goto ordinary_binding;
        }
        /* The phase edge forces the normal fresh state capture below. A
         * dynamic ordinary binding may cover a different live program. */
    }

    bool route = vk_ready_vertex_route(pg);
    if (route != r->ready_vertex.route) {
        r->ready_vertex.route = route;
        r->sibling_retry = false;
        pg->program_data_dirty = true;
        r->uniforms_changed |= 1;
        r->vi_last.valid = false;
    }
    r->shader_bindings_changed = false;

    if (r->shader_objects.enabled) {
        bool dirty = !r->shader_binding || !r->shader_binding->shader_object_route ||
            r->shader_binding->ready_vertex_route != r->ready_vertex.route ||
            r->shader_binding->ready_fragment_route != r->ready_fragment.route ||
            pgraph_glsl_check_shader_state_dirty(pg, &r->shader_binding->state);
        ShaderFound *found = NULL;
        bool captured = dirty;
        if (captured) found = pgraph_glsl_find_shader_state(pg);
        const PshState *fragment = captured ? &found->state.psh : &r->shader_binding->state.psh;
        bool fragment_route = vk_ready_fragment_route(pg, fragment);
        if (fragment_route != r->ready_fragment.route) {
            /* A dirty-free edge used cached static fields for its probe.
             * Revalidate the fresh raw owner before publishing its namespace. */
            if (!captured) {
                found = pgraph_glsl_find_shader_state(pg);
                fragment = &found->state.psh;
                captured = true;
                fragment_route = vk_ready_fragment_route(pg, fragment);
            }
            r->ready_fragment.route = fragment_route;
            r->sibling_retry = false;
            r->uniforms_changed |= 2;
            /* Capture before any cache initializer can evict the old binding.
             * Live admissibility has its own edge even after dirty bits clear. */
            dirty = true;
        }
        /* A clean bound native owner is O(1) evidence of exact residency. */
        if (dirty && !fragment_route && vk_fragment_ordinary_needed(r, fragment)) {
            /* Known actual demand, but no final same-device native owner yet.
             * Keep the established exact ordinary route; optional jobs never
             * make a draw wait, spin, or create a duplicate VkShaderEXT. */
            r->shader_objects.ordinary_lookup = true;
            r->ready_vertex.route = r->ready_fragment.route = false;
            r->sibling_retry = r->ahead_valid = false;
            r->uniforms_changed |= r->has_gs_ubo_binding ? 7 : 3;
            pg->program_data_dirty = true;
            goto ordinary_binding;
        }
        if (dirty) {
            r->shader_binding = get_shader_binding_found(r, found);
            r->shader_bindings_changed = true;
        }
        ShaderBinding *binding = r->shader_binding;
        if (!r->shader_objects.failed && binding && binding->vsh.module_info &&
            binding->psh.module_info && (!pgraph_glsl_need_geom(&binding->state.geom) ||
                                       binding->geom.module_info)) {
            r->sibling_retry = r->ahead_valid = false;
            goto shader_selected;
        }
        pgraph_vk_shader_objects_disable(pg);
    }
ordinary_binding:
    if (!r->shader_objects.ordinary_lookup && r->sibling_retry && vk_try_pending_binding(pg)) {
        goto shader_selected;
    }
    if (!r->shader_binding || r->shader_binding->shader_object_route ||
        r->shader_binding->ready_fragment_route != r->ready_fragment.route ||
        r->shader_binding->ready_vertex_route != r->ready_vertex.route ||
        pgraph_glsl_check_shader_state_dirty(pg, &r->shader_binding->state)) {
        ShaderFound *found = pgraph_glsl_find_shader_state(pg);
        if (!r->shader_binding || r->shader_binding->shader_object_route ||
            r->shader_binding->ready_fragment_route != r->ready_fragment.route ||
            r->shader_binding->ready_vertex_route != r->ready_vertex.route ||
            memcmp(&r->shader_binding->state, &found->state,
                                         sizeof(ShaderState))) {
            uint64_t h = found->hash;
            uint64_t bound_h = h; /* of the state drawn with, below */
            if (!r->shader_objects.ordinary_lookup && unlikely(!vk_seen_contains(h))) {
                int phase = vk_spec_phase(h);
                if (phase == VK_SPEC_PIPE_LANDED) {
                    /* Its pipeline is in the cache, its modules made
                     * from the worker's words: the normal path below
                     * compiles nothing. */
                    vk_spec_release_adopted(h);
                } else {
                    ShaderBinding *sibling = vk_try_sibling_binding(
                        r, &found->state, h, phase);
                    if (sibling) {
                        r->shader_binding = sibling;
                        bound_h = sibling->node.hash;
                        goto binding_selected;
                    }
                }
            }
            r->shader_binding = get_shader_binding_found(r, found);
        binding_selected:
            vk_seen_add(bound_h);
            r->shader_bindings_changed = true;
        }
    } else {
        nv2a_profile_inc_counter(NV2A_PROF_SHADER_BIND_NOTDIRTY);
    }

shader_selected:
    update_shader_uniforms(pg);

    NV2A_VK_DGROUP_END();
}

void pgraph_vk_init_shaders(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    /* The optional descriptor ABI is immutable until device teardown. A
     * preparation failure or pressure decline must retain its third offset. */
    r->has_gs_ubo_binding = pgraph_vk_prepared_vertex_supported(r) &&
                           r->shader_objects.features.geometryShader;
    if (r->has_gs_ubo_binding) {
        ShaderModuleInfo *zero = &r->ready_geometry.zero_uniform;
        memset(zero, 0, sizeof(*zero));
        memset(r->ready_geometry.zero_values, 0, sizeof(r->ready_geometry.zero_values));
        zero->uniforms.total_size = VK_READY_GEOMETRY_BYTES;
        zero->uniforms.allocation = r->ready_geometry.zero_values;
        void *data = zero->uniforms.allocation;
        VkDeviceSize size = VK_READY_GEOMETRY_BYTES;
        zero->uniform_staged_offset = pgraph_vk_append_to_buffer(pg,
            BUFFER_UNIFORM_STAGING, &data, &size, 1,
            r->device_props.limits.minUniformBufferOffsetAlignment);
        zero->uniform_staged_epoch = r->uniform_upload_epoch;
        zero->uniform_staged_valid = true;
        r->uniform_buffer_offsets[2] = zero->uniform_staged_offset;
        r->uni_last_pushed[2] = zero;
    }
    create_descriptor_pool(pg);
    create_descriptor_set_layout(pg);
    create_descriptor_sets(pg);
    shader_cache_init(pg);

    r->use_push_constants_for_uniform_attrs =
        (r->device_props.limits.maxPushConstantsSize >=
         MAX_UNIFORM_ATTR_VALUES_SIZE);
    vk_spec_push_constants = r->use_push_constants_for_uniform_attrs;
    vk_motion = r->motion;
    vk_ready_vertex_init(r);
    if (!r->ready_vertex.ready || !vk_ready_geometry_init(r) || !vk_ready_fragment_init(r)) {
        vk_ready_fragment_decline(r);
        vk_ready_geometry_decline(r);
        ShaderModuleCacheEntry *vertices = r->ready_vertex.stages;
        vk_ready_vertex_finalize(r);
        if (vertices) for (unsigned i = 0; i < VK_READY_VERTEX_STAGES; i++)
            lru_add_free(&r->shader_module_cache, &vertices[i].node);
        r->shader_objects.enabled = false;
    }
    assert(vk_fragment_device_generation != UINT64_MAX);
    r->shader_objects.generation = ++vk_fragment_device_generation;
    vk_spec_requested_native_kind = r->shader_objects.enabled ? 1 : 0;
    retro_eventcount_init(&r->seed_writeback_complete);
    retro_atomic_store_relaxed_int(&r->seed_writeback_pending, 0);
}

/* Per flip: once the game is named (retail disc name from startup, or
 * Chihiro's detected title), read its seeds and feed the worker a ring's
 * worth per flip. */
void pgraph_vk_seed_service(PGRAPHState *pg)
{
    if (!pg->vk_renderer_state->shader_objects.enabled) vk_pre_service(pg);
    if (!vk_seed_done && g_config.perf.shader_seeding && pgraph_seed_game_tag()) {
        vk_seed_done = true;
        vk_seed_siblings(false);
        if (pg->vk_renderer_state->shader_objects.enabled) vk_fragment_seed();
    } else if (vk_seed_done && !vk_seed_title_done && !vk_seed_pending &&
               g_config.perf.shader_seeding && pgraph_seed_title_known()) {
        /* what the dictionary has for the title that runs */
        vk_seed_title_done = true;
        vk_seed_siblings(true);
    }
    if (g_config.perf.shader_seeding) {
        vk_fragment_service(pg);
        vk_seed_step();
    }
}

/* Shutdown writeback, on the pfifo thread (see pgraph_vk_process_pending):
 * write the learned seed, then release the UI thread waiting in
 * pre_shutdown_wait. Always signals, even when learning is off. */
void pgraph_vk_shader_seed_writeback(PGRAPHState *pg)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    vk_seed_write(pg);
    pgraph_clear_and_notify(&r->seed_writeback_complete,
                            &r->seed_writeback_pending);
}

void pgraph_vk_finalize_shaders(PGRAPHState *pg)
{
    vk_seed_write(pg);
    retro_eventcount_free(&pg->vk_renderer_state->seed_writeback_complete);
    vk_spec_quiesce(pg->vk_renderer_state);
    shader_cache_finalize(pg);
    destroy_descriptor_sets(pg);
    destroy_descriptor_set_layout(pg);
    destroy_descriptor_pool(pg);
    /* Pipeline finalization already drained jobs, whose keys are owned by
     * their slots/cache entries. No lend into this bank survives a step. */
    if (vk_pump_states) {
        g_array_free(vk_pump_states, TRUE);
        vk_pump_states = NULL;
    }
    vk_seed_done = vk_seed_title_done = false;
}
