/* What draws bind and push, by the renderer's own functions: whatever the
 * draws before had, each has its vertex buffers, indices, descriptor set and
 * push constants, and nothing is bound twice over.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define NV2A_VERTEXSHADER_ATTRIBUTES 16
#define TARGET_PAGE_SIZE 4096
#define TARGET_PAGE_MASK ~4095ull
#define TARGET_PAGE_ALIGN(a) (((a) + 4095) & TARGET_PAGE_MASK)
enum { BUFFER_VERTEX_RAM, BUFFER_VERTEX_INLINE, BUFFER_INDEX, BUFFERS };
enum { VSH_UBO_BINDING, PSH_UBO_BINDING, GSH_UBO_BINDING };
typedef struct { struct { struct { unsigned uniform_attrs; } vsh; } state;
                 struct { struct { unsigned ready_vertex_index; } *module_info; } vsh; } ShaderBinding;
typedef struct { VkPipelineLayout layout; } PipelineBinding;
typedef struct PGRAPHVkState {
    VkCommandBuffer command_buffer;
    ShaderBinding *shader_binding;
    PipelineBinding *pipeline_binding;
    struct { bool draw; } shader_objects;
    bool use_push_constants_for_uniform_attrs, has_gs_ubo_binding;
    unsigned vertex_arena_pending, submit_count;
    bool vertex_arena_used;
    int num_active_vertex_binding_descriptions;
    VkVertexInputAttributeDescription vertex_attribute_descriptions[16];
    struct { VkBuffer buffer; } storage_buffers[BUFFERS], vertex_arena[2];
    uint64_t vertex_attribute_offsets[16], vertex_attr_cow_offset[16];
    bool vertex_attr_cow[16];
    int vertex_attr_cow_slot[16];
    unsigned vertex_arena_reader[2];
    struct { uint64_t addr, size; } vertex_attr_span[16];
    int descriptor_set_bound, descriptor_set_base, descriptor_set_index;
    VkDescriptorSet descriptor_sets[8];
    uint64_t uniform_buffer_offsets[3];
    /* BOUND */
} PGRAPHVkState;
typedef struct { PGRAPHVkState *vk_renderer_state; float inline_value[16][4]; } PGRAPHState;

/* what the command buffer has, by the commands it got */
static struct {
    VkBuffer vertex[16], index;
    VkDeviceSize at[16], index_at;
    VkIndexType type;
    VkPipelineLayout layout;
    VkDescriptorSet set;
    uint32_t offsets[3], dynamic;
    float push[16][4];
} has;
static unsigned commands, reads;

static void pgraph_vk_vertex_mirror_read(PGRAPHVkState *r, size_t s, size_t e)
{ (void)r; assert(s < e); reads++; }
static VkPipelineLayout create_pipeline_layout(PGRAPHVkState *r, const void *s)
{ (void)r; (void)s; assert(false); return VK_NULL_HANDLE; }
static void pgraph_get_inline_values(PGRAPHState *pg, unsigned attrs, float v[16][4], int *count)
{
    *count = 0;
    for (unsigned i = 0; i < 16; i++) {
        if (attrs & (1u << i)) {
            memcpy(v[(*count)++], pg->inline_value[i], 16);
        }
    }
}
static void vkCmdBindVertexBuffers(VkCommandBuffer c, uint32_t first, uint32_t n,
                                   const VkBuffer *b, const VkDeviceSize *at)
{
    (void)c; assert(n && first + n <= 16);
    memcpy(has.vertex + first, b, n * sizeof(*b));
    memcpy(has.at + first, at, n * sizeof(*at));
    commands++;
}
static void vkCmdBindIndexBuffer(VkCommandBuffer c, VkBuffer b, VkDeviceSize at, VkIndexType type)
{ (void)c; has.index = b; has.index_at = at; has.type = type; commands++; }
static void vkCmdBindDescriptorSets(VkCommandBuffer c, VkPipelineBindPoint p, VkPipelineLayout l,
                                    uint32_t first, uint32_t n, const VkDescriptorSet *s,
                                    uint32_t dynamic, const uint32_t *offsets)
{
    (void)c; assert(p == VK_PIPELINE_BIND_POINT_GRAPHICS && !first && n == 1);
    has.layout = l; has.set = *s; has.dynamic = dynamic;
    memcpy(has.offsets, offsets, dynamic * 4);
    commands++;
}
static void vkCmdPushConstants(VkCommandBuffer c, VkPipelineLayout l, VkShaderStageFlags f,
                               uint32_t at, uint32_t bytes, const void *v)
{
    (void)c; (void)l; assert(f == VK_SHADER_STAGE_VERTEX_BIT && !at);
    memcpy(has.push, v, bytes);
    commands++;
}
/* PRODUCTION */

static uint32_t seed = 88172645u;
static uint32_t rnd(uint32_t n)
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return (seed >> 8) % n;
}
#define H(t, v) ((t)(uintptr_t)(v))

int main(void)
{
    static PGRAPHVkState r;
    PGRAPHState pg = { &r, { { 0 } } };
    __typeof__(*r.shader_binding->vsh.module_info) module = { 0 };
    ShaderBinding shader = { .vsh.module_info = &module };
    PipelineBinding pipes[2] = { { H(VkPipelineLayout, 1) }, { H(VkPipelineLayout, 2) } };
    unsigned draws = 400000, i, k, all = 0, readers = 0;

    r.shader_binding = &shader;
    r.pipeline_binding = &pipes[0];
    r.use_push_constants_for_uniform_attrs = true;
    r.descriptor_set_index = 8;
    for (i = 0; i < 8; i++) r.descriptor_sets[i] = H(VkDescriptorSet, 100 + i);
    for (i = 0; i < BUFFERS; i++) r.storage_buffers[i].buffer = H(VkBuffer, 200 + i);
    for (i = 0; i < 2; i++) r.vertex_arena[i].buffer = H(VkBuffer, 300 + i);
    for (i = 0; i < 16; i++) r.vertex_attribute_descriptions[i].location = i;

    for (i = 0; i < draws; i++) {
        bool ready, wide = rnd(8) == 0;
        uint16_t map = rnd(16) ? 0 : (uint16_t)rnd(65536);
        uint64_t offset = rnd(16) ? 0 : 64 * rnd(3);
        uint32_t first, at = 4 * rnd(1000), n;
        float want[16][4];
        int pushed;

        if (!rnd(500)) { /* a new command buffer has nothing */
            memset(&has, 0xA5, sizeof(has));
            memset(&r.bound, 0, sizeof(r.bound));
            r.submit_count++;
            r.has_gs_ubo_binding = rnd(2); /* (the device's) */
        }
        if (!rnd(300)) { /* a compute pass and its own push constants */
            memset(has.push, 0x5A, sizeof(has.push));
            r.bound.push_layout = VK_NULL_HANDLE;
        }
        if (!rnd(6)) r.num_active_vertex_binding_descriptions = rnd(16);
        if (!rnd(4)) {
            k = rnd(16);
            r.vertex_attribute_offsets[k] = 32 * rnd(64);
            r.vertex_attr_cow[k] = rnd(2);
            r.vertex_attr_cow_slot[k] = rnd(2);
            r.vertex_attr_cow_offset[k] = 16 * rnd(8);
            r.vertex_attr_span[k].addr = 4096 * rnd(9);
            r.vertex_attr_span[k].size = 100;
        }
        if (!rnd(5)) r.uniform_buffer_offsets[rnd(3)] = 256 * rnd(9);
        if (!rnd(20)) r.descriptor_set_bound = rnd(8);
        if (!rnd(20)) r.pipeline_binding = &pipes[rnd(2)];
        if (!rnd(20)) shader.state.vsh.uniform_attrs = rnd(2) ? rnd(65536) : 0;
        if (!rnd(20)) pg.inline_value[rnd(16)][rnd(4)] = rnd(100);
        n = r.num_active_vertex_binding_descriptions;

        /* a prepared draw binds its own constants after the last */
        ready = !rnd(10) && n < 16;
        module.ready_vertex_index = ready;
        if (ready) {
            has.vertex[n] = H(VkBuffer, 999);
            has.at[n] = i;
        }
        bind_descriptor_sets(&pg);
        push_vertex_attr_values(&pg);
        bind_vertex_buffer(&pg, map, offset);
        first = bind_index_buffer(&r, at, wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
        all += 3;

        for (k = 0; k < n; k++) {
            VkBuffer b = r.storage_buffers[(map >> k & 1) ? BUFFER_VERTEX_INLINE : BUFFER_VERTEX_RAM].buffer;
            uint64_t from = offset + r.vertex_attribute_offsets[k];

            if (!(map >> k & 1) && r.vertex_attr_cow[k]) {
                b = r.vertex_arena[r.vertex_attr_cow_slot[k]].buffer;
                from = r.vertex_attr_cow_offset[k];
                /* noted, bound anew or not */
                assert(r.vertex_arena_reader[r.vertex_attr_cow_slot[k]] == r.submit_count + 1);
            } else if (!(map >> k & 1) && r.vertex_attr_span[k].size) {
                readers++;
            }
            assert(has.vertex[k] == b && has.at[k] == from);
        }
        assert(reads == readers);
        if (ready) assert(has.vertex[n] == H(VkBuffer, 999) && has.at[n] == i);
        assert(has.index == r.storage_buffers[BUFFER_INDEX].buffer &&
               has.type == (wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16) &&
               has.index_at + (uint64_t)first * (wide ? 4 : 2) == at);
        assert(has.layout == r.pipeline_binding->layout &&
               has.set == r.descriptor_sets[r.descriptor_set_bound] &&
               has.dynamic == (r.has_gs_ubo_binding ? 3u : 2u));
        for (k = 0; k < has.dynamic; k++) {
            assert(has.offsets[k] == r.uniform_buffer_offsets[k]);
        }
        if (!ready) {
            pgraph_get_inline_values(&pg, shader.state.vsh.uniform_attrs, want, &pushed);
            assert(!memcmp(has.push, want, pushed * 16));
        }
        if (!rnd(200)) r.storage_buffers[BUFFER_INDEX].buffer = H(VkBuffer, 400 + rnd(3));
    }
    /* the same draw again: not one command */
    k = commands;
    for (i = 0; i < 10; i++) {
        module.ready_vertex_index = 0;
        bind_descriptor_sets(&pg);
        push_vertex_attr_values(&pg);
        bind_vertex_buffer(&pg, 0, 0);
        bind_index_buffer(&r, 8 * i, VK_INDEX_TYPE_UINT16);
        if (!i) k = commands;
    }
    assert(commands == k && commands < all);
    printf("What draws bind: %u draws of any order have what they need, by %u commands PASS\n", draws, commands);
    return 0;
}
