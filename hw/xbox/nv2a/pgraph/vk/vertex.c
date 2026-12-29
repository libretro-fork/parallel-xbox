/*
 * Geforce NV2A PGRAPH Vulkan Renderer
 *
 * Copyright (c) 2024 Matt Borgerson
 *
 * Based on GL implementation:
 *
 * Copyright (c) 2012 espes
 * Copyright (c) 2015 Jannik Vogel
 * Copyright (c) 2018-2024 Matt Borgerson
 * Copyright (c) 2026 Réda Chérif-Touil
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

#include "renderer.h"

uint32_t *pgraph_vk_inline_array_begin(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;
    StorageBuffer *b = &r->storage_buffers[BUFFER_VERTEX_INLINE_STAGING];

    /* Opportunistic: no new recording, submission, growth or wait. */
    if (!r->in_command_buffer || r->in_draw || r->vertex_conversion_required ||
        !b->mapped ||
        ((uintptr_t)(b->mapped + b->buffer_offset) & 3) ||
        !pgraph_vk_buffer_has_space_for(pg, BUFFER_VERTEX_INLINE_STAGING,
                                       sizeof(pg->inline_array), 1)) {
        return NULL;
    }
    /* Leave the offset unchanged until flush: pending data is not submitted. */
    return (uint32_t *)(b->mapped + b->buffer_offset);
}

bool pgraph_vk_commit_inline_array(PGRAPHState *pg, VkDeviceSize size,
                                  VkDeviceSize *offset)
{
    if (!pg->inline_array_external) {
        return false;
    }
    PGRAPHVkState *r = pg->vk_renderer_state;
    StorageBuffer *b = &r->storage_buffers[BUFFER_VERTEX_INLINE_STAGING];
    assert(r->in_command_buffer && b->mapped);
    assert((uintptr_t)pg->inline_array_external >= (uintptr_t)b->mapped);
    *offset = (uintptr_t)pg->inline_array_external - (uintptr_t)b->mapped;
    assert(*offset <= b->buffer_size && size <= b->buffer_size - *offset);
    if (pg->inline_array_external_committed) {
        assert(*offset <= b->buffer_offset && size <= b->buffer_offset - *offset);
    } else {
        assert(*offset == b->buffer_offset);
        b->buffer_offset += size;
        pg->inline_array_external_committed = true;
        nv2a_profile_inc_counter(NV2A_PROF_GEOM_BUFFER_UPDATE_3);
    }
    return true;
}

VkDeviceSize pgraph_vk_update_index_buffer(PGRAPHState *pg, void *data,
                                           VkDeviceSize size)
{
    nv2a_profile_inc_counter(NV2A_PROF_GEOM_BUFFER_UPDATE_2);
    return pgraph_vk_append_to_buffer(pg, BUFFER_INDEX_STAGING, &data, &size, 1,
                                      1);
}

/* Pack directly into the owned staging ring. Pad odd counts so subsequent
 * 32-bit index uploads retain their required four-byte alignment. */
VkDeviceSize pgraph_vk_update_index_buffer_u16(PGRAPHState *pg,
                                               const uint32_t *indices,
                                               size_t count)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    StorageBuffer *b = &r->storage_buffers[BUFFER_INDEX_STAGING];
    size_t padded = ROUND_UP(count, 2);
    nv2a_profile_inc_counter(NV2A_PROF_GEOM_BUFFER_UPDATE_2);
    assert(pgraph_vk_buffer_has_space_for(pg, BUFFER_INDEX_STAGING,
                                          padded * sizeof(uint16_t), 1));
    VkDeviceSize offset = b->buffer_offset;
    assert(offset % 4 == 0);
    uint16_t *dst = (uint16_t *)(b->mapped + offset);
    for (size_t i = 0; i < count; i++) {
        dst[i] = indices[i];
    }
    if (padded != count) {
        dst[count] = 0;
    }
    b->buffer_offset = offset + padded * sizeof(uint16_t);
    return offset;
}

VkDeviceSize pgraph_vk_update_vertex_inline_buffer(PGRAPHState *pg, void **data,
                                                   VkDeviceSize *sizes,
                                                   size_t count)
{
    nv2a_profile_inc_counter(NV2A_PROF_GEOM_BUFFER_UPDATE_3);
    return pgraph_vk_append_to_buffer(pg, BUFFER_VERTEX_INLINE_STAGING, data,
                                      sizes, count, 1);
}

void pgraph_vk_vertex_mirror_read(PGRAPHVkState *r, size_t page, size_t end)
{
    uint32_t reader = r->submit_count + 1;

    for (; page < end; page++) {
        r->vertex_mirror_reader[page] = reader;
    }
}

bool pgraph_vk_vertex_mirror_busy(PGRAPHVkState *r, size_t page, size_t end)
{
    uint32_t settled = r->settled_submit, ahead = 0;

    for (; page < end; page++) {
        uint32_t n = r->vertex_mirror_reader[page] - settled;

        ahead = (int32_t)n > 0 ? MAX(ahead, n) : ahead;
    }
    if (ahead && ahead <= r->submit_count - settled) {
        /* (the open recording's draws cannot have run) */
        pgraph_vk_poll_submissions(r);
        return (int32_t)(settled + ahead - r->settled_submit) > 0;
    }
    return ahead != 0;
}

void pgraph_vk_update_vertex_ram_buffer(PGRAPHState *pg, hwaddr offset,
                                        void *data, VkDeviceSize size)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    pgraph_vk_download_surfaces_in_range_if_dirty(pg, offset, size);

    size_t start_bit = offset / TARGET_PAGE_SIZE;
    size_t end_bit = TARGET_PAGE_ALIGN(offset + size) / TARGET_PAGE_SIZE;
    size_t nbits = end_bit - start_bit;

    /* The mirror is never overwritten under an unsettled reader: the draw
     * path sends such ranges to the arena, other callers settle here. */
    if (pgraph_vk_vertex_mirror_busy(r, start_bit, end_bit)) {
        pgraph_vk_finish(pg, VK_FINISH_REASON_VERTEX_BUFFER_DIRTY);
        /* finish() is a no-op without an open recording (flush/loadvm
         * path); pending fences must still settle before the overwrite. */
        pgraph_vk_settle_all_slots(pg);
    }

    nv2a_profile_inc_counter(NV2A_PROF_GEOM_BUFFER_UPDATE_1);
    memcpy(r->storage_buffers[BUFFER_VERTEX_RAM].mapped + offset, data, size);
    if (!r->vertex_ram_coherent && size) {
        /* Downloads/settlement above can submit and flush older writes.
         * Add this write only after they finish and the bytes are copied. */
        MemorySyncRequirement *dirty = &r->vertex_ram_dirty;
        hwaddr end = offset + size;
        if (dirty->size) {
            end = MAX(end, dirty->addr + dirty->size);
            dirty->addr = MIN(dirty->addr, offset);
        } else {
            dirty->addr = offset;
        }
        dirty->size = end - dirty->addr;
    }

    bitmap_clear(r->vertex_stale_bitmap, start_bit, nbits);
    /* Mirror is now newer than any cached snapshot of these bytes. */
    pgraph_vk_vertex_cow_cache_invalidate(r, offset, size);
}

/* Drop cached COW snapshots overlapping [addr, addr+size): their content
 * generation no longer matches guest RAM (or the mirror). */
void pgraph_vk_vertex_cow_cache_invalidate(PGRAPHVkState *r, hwaddr addr,
                                           VkDeviceSize size)
{
    size_t page = addr / TARGET_PAGE_SIZE;
    size_t end = (addr + size + TARGET_PAGE_SIZE - 1) / TARGET_PAGE_SIZE;
    bool all = false;

    for (size_t p = page; p < end && !all; p++) {
        unsigned key = r->vertex_cow_page[p];

        if (key & VERTEX_COW_SHARED) {
            all = true;
        } else if (key) {
            VertexCowCacheEntry *e = &r->vertex_cow_cache[key - 1];
            if (e->addr < addr + size && addr < e->addr + e->size) {
                e->valid = false;
            }
        }
    }
    for (int i = 0; all && i < ARRAY_SIZE(r->vertex_cow_cache); i++) {
        VertexCowCacheEntry *e = &r->vertex_cow_cache[i];
        if (e->valid && e->addr < addr + size && addr < e->addr + e->size) {
            e->valid = false;
        }
    }
    /* Nothing has bytes of the pages that are in the range as a whole */
    page = (addr + TARGET_PAGE_SIZE - 1) / TARGET_PAGE_SIZE;
    end = (addr + size) / TARGET_PAGE_SIZE;
    if (page < end) {
        memset(r->vertex_cow_page + page, 0,
               (end - page) * sizeof(*r->vertex_cow_page));
    }
}

/* Vertices a game writes every frame. To see a write the page is protected
 * once it was read, and the next write to it faults: for the emulated CPU an
 * exception and two system calls a page and frame, to learn what the frames
 * before told. A page found written in VERTEX_HOT_AFTER frames one after
 * another is left writable instead, its dirty bit as it is, and compared
 * with what it held; after VERTEX_HOT_QUIET frames without a change it is
 * protected again. */
#define VERTEX_HOT_PAGES 2048
#define VERTEX_HOT_AFTER 8
#define VERTEX_HOT_QUIET 30

void pgraph_vk_vertex_hot_init(PGRAPHVkState *r)
{
    r->vertex_hot.map = bitmap_new(r->bitmap_size);
    r->vertex_hot.slot = g_new0(uint16_t, r->bitmap_size);
    r->vertex_hot.seen = g_new0(struct VertexHotSeen, r->bitmap_size);
    r->vertex_hot.slots = g_new0(struct VertexHotSlot, VERTEX_HOT_PAGES);
    r->vertex_hot.data = g_malloc0((size_t)VERTEX_HOT_PAGES *
                                   TARGET_PAGE_SIZE);
    r->vertex_hot.free = g_new0(uint16_t, VERTEX_HOT_PAGES);
    for (unsigned i = 0; i < VERTEX_HOT_PAGES; i++) {
        r->vertex_hot.free[i] = VERTEX_HOT_PAGES - 1 - i;
    }
    r->vertex_hot.nfree = VERTEX_HOT_PAGES;
}

void pgraph_vk_vertex_hot_finalize(PGRAPHVkState *r)
{
    g_free(r->vertex_hot.map);
    g_free(r->vertex_hot.slot);
    g_free(r->vertex_hot.seen);
    g_free(r->vertex_hot.slots);
    g_free(r->vertex_hot.data);
    g_free(r->vertex_hot.free);
    memset(&r->vertex_hot, 0, sizeof(r->vertex_hot));
}

/* A page that is compared: whether it is other than at the last look. The
 * game can count on a draw to read what was written before it gave the GPU
 * the draw, not on more: with nothing given since, nothing is compared. */
static bool vertex_hot_changed(NV2AState *d, size_t page, bool again)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;
    unsigned slot = r->vertex_hot.slot[page];
    struct VertexHotSlot *h = &r->vertex_hot.slots[slot];
    uint8_t *held = r->vertex_hot.data + (size_t)slot * TARGET_PAGE_SIZE;
    const uint8_t *now = d->vram_ptr + page * TARGET_PAGE_SIZE;
    unsigned put = (unsigned)retro_atomic_load_acquire_int(
        &d->pfifo.regs[NV_PFIFO_CACHE1_DMA_PUT]);
    unsigned kicks =
        (unsigned)retro_atomic_load_acquire_int(&d->pfifo.guest_kicks);

    if (!again && h->put == put && h->kicks == kicks) {
        return false;
    }
    h->put = put;
    h->kicks = kicks;
    if (memcmp(held, now, TARGET_PAGE_SIZE)) {
        /* (before the caller copies the page: a write in between is seen
         * at the next look) */
        memcpy(held, now, TARGET_PAGE_SIZE);
        h->frame = pg->frame_time;
        h->quiet = 0;
        return true;
    }
    if (h->frame != pg->frame_time) {
        h->frame = pg->frame_time;
        if (++h->quiet == VERTEX_HOT_QUIET) {
            /* its bit is set yet: the next look clears it, and protects */
            clear_bit(page, r->vertex_hot.map);
            r->vertex_hot.free[r->vertex_hot.nfree++] = slot;
            r->vertex_hot.seen[page].run = 0;
        }
    }
    return false;
}

/* Pages found written, and protected again */
static void vertex_pages_written(void *opaque, hwaddr addr, hwaddr size)
{
    NV2AState *d = opaque;
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;
    size_t page = (r->vertex_hot_base + addr) / TARGET_PAGE_SIZE;
    size_t end = (r->vertex_hot_base + addr + size - 1) / TARGET_PAGE_SIZE + 1;

    for (; page < end; page++) {
        struct VertexHotSeen *s = &r->vertex_hot.seen[page];
        struct VertexHotSlot *h;
        unsigned slot;

        if (s->run && s->frame == pg->frame_time) {
            continue;
        }
        s->run = s->run && s->frame == pg->frame_time - 1 ? s->run + 1 : 1;
        s->frame = pg->frame_time;
        if (s->run < VERTEX_HOT_AFTER || !r->vertex_hot.nfree) {
            continue;
        }
        slot = r->vertex_hot.free[--r->vertex_hot.nfree];
        h = &r->vertex_hot.slots[slot];
        r->vertex_hot.slot[page] = slot;
        set_bit(page, r->vertex_hot.map);
        /* written, for good: one more fault, and none after. Then the
         * copy: a write that came before the bit is in it. */
        memory_region_set_client_dirty(d->vram, page * TARGET_PAGE_SIZE,
                                       TARGET_PAGE_SIZE, DIRTY_MEMORY_NV2A);
        retro_atomic_thread_fence_seq_cst();
        memcpy(r->vertex_hot.data + (size_t)slot * TARGET_PAGE_SIZE,
               d->vram_ptr + page * TARGET_PAGE_SIZE, TARGET_PAGE_SIZE);
        h->put = h->kicks = 0;
        h->frame = pg->frame_time;
        h->quiet = 0;
    }
}

/* Whether the guest wrote to whole pages of vertices since they were last
 * asked about. again: at any time since, not only before it gave the GPU
 * its last work. */
bool pgraph_vk_vertex_range_dirty(NV2AState *d, hwaddr addr, hwaddr size,
                                  bool again)
{
    PGRAPHVkState *r = d->pgraph.vk_renderer_state;
    size_t page = addr / TARGET_PAGE_SIZE;
    size_t end = (addr + size + TARGET_PAGE_SIZE - 1) / TARGET_PAGE_SIZE;
    bool dirty = false;

    while (page < end) {
        size_t hot = find_next_bit(r->vertex_hot.map, end, page);

        if (hot > page) {
            r->vertex_hot_base = page * TARGET_PAGE_SIZE;
            dirty |= memory_region_test_and_clear_dirty_ranges(
                d->vram, r->vertex_hot_base, (hot - page) * TARGET_PAGE_SIZE,
                DIRTY_MEMORY_NV2A, vertex_pages_written, d);
        }
        for (page = hot; page < end && test_bit(page, r->vertex_hot.map);
             page++) {
            dirty |= vertex_hot_changed(d, page, again);
        }
    }
    return dirty;
}

/* For a foreign consumer of the NV2A dirty bit on this range: declare the
 * vertex mirror behind guest RAM, so the next draw refreshes it. */
void pgraph_vk_vertex_mark_stale(PGRAPHState *pg, hwaddr addr,
                                 VkDeviceSize size)
{
    PGRAPHVkState *r = pg->vk_renderer_state;

    size_t start_bit = addr / TARGET_PAGE_SIZE;
    size_t end_bit = TARGET_PAGE_ALIGN(addr + size) / TARGET_PAGE_SIZE;
    end_bit = MIN(end_bit, r->bitmap_size);
    if (start_bit < end_bit) {
        bitmap_set(r->vertex_stale_bitmap, start_bit, end_bit - start_bit);
    }
    pgraph_vk_vertex_cow_cache_invalidate(r, addr, size);
}

static void update_memory_buffer(NV2AState *d, int attr_index, hwaddr addr,
                                 hwaddr size)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;

    /* Zero-stride attributes become uniforms, not vertex-buffer readers.
     * Do not turn their empty spans into page-wide uploads/consumed marks. */
    if (size) {
        assert(r->num_vertex_ram_buffer_syncs <
               ARRAY_SIZE(r->vertex_ram_buffer_syncs));
        r->vertex_ram_buffer_syncs[r->num_vertex_ram_buffer_syncs++] =
            (MemorySyncRequirement){ .addr = addr, .size = size };
    }
    r->vertex_attr_span[attr_index] =
        (MemorySyncRequirement){ .addr = addr, .size = size };
}

static const VkFormat float_to_count[] = {
    VK_FORMAT_R32_SFLOAT,
    VK_FORMAT_R32G32_SFLOAT,
    VK_FORMAT_R32G32B32_SFLOAT,
    VK_FORMAT_R32G32B32A32_SFLOAT,
};

static const VkFormat ub_to_count[] = {
    VK_FORMAT_R8_UNORM,
    VK_FORMAT_R8G8_UNORM,
    VK_FORMAT_R8G8B8_UNORM,
    VK_FORMAT_R8G8B8A8_UNORM,
};

static const VkFormat s1_to_count[] = {
    VK_FORMAT_R16_SNORM,
    VK_FORMAT_R16G16_SNORM,
    VK_FORMAT_R16G16B16_SNORM,
    VK_FORMAT_R16G16B16A16_SNORM,
};

static const VkFormat s32k_to_count[] = {
    VK_FORMAT_R16_SSCALED,
    VK_FORMAT_R16G16_SSCALED,
    VK_FORMAT_R16G16B16_SSCALED,
    VK_FORMAT_R16G16B16A16_SSCALED,
};

static char const * const vertex_data_array_format_to_str[] = {
    [NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D] = "UB_D3D",
    [NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL] = "UB_OGL",
    [NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1] = "S1",
    [NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F] = "F",
    [NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S32K] = "S32K",
    [NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_CMP] = "CMP",
};

/* Query once per renderer/device, never on the draw path. The fallback's
 * format must be supported too, rather than deferring failure to a PSO. */
void pgraph_vk_init_vertex_formats(PGRAPHState *pg, Error **errp)
{
    PGRAPHVkState *r = pg->vk_renderer_state;
    const VkFormat *tables[] = { float_to_count, ub_to_count,
                                s1_to_count, s32k_to_count };
    memset(r->vertex_format_conversion, 0, sizeof(r->vertex_format_conversion));
    r->vertex_conversion_required = false;
    /* D3D byte colors can share the unswizzled shader interface when vertex
     * fetch supplies BGRA. Keep the shader swizzle on devices without it.
     * This changes no source bytes, buffer owner or upload lifetime. */
    VkFormatProperties bgra;
    vkGetPhysicalDeviceFormatProperties(r->physical_device,
                                       VK_FORMAT_B8G8R8A8_UNORM, &bgra);
    r->vertex_native_bgra =
        (bgra.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) != 0;
    for (unsigned t = 0; t <= ARRAY_SIZE(tables); t++) {
        for (unsigned c = 0; c < (t == ARRAY_SIZE(tables) ? 1 : 4); c++) {
            VkFormat format = t == ARRAY_SIZE(tables) ? VK_FORMAT_R32_SINT : tables[t][c];
            VkFormatProperties props;
            vkGetPhysicalDeviceFormatProperties(r->physical_device, format, &props);
            if (props.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) {
                continue;
            }
            enum VertexConvert convert;
            VkFormat fallback = pgraph_vk_vertex_substitute_format(format, &convert);
            if (fallback != VK_FORMAT_UNDEFINED) {
                vkGetPhysicalDeviceFormatProperties(r->physical_device, fallback, &props);
            }
            if (fallback == VK_FORMAT_UNDEFINED ||
                !(props.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT)) {
                error_setg(errp, "Vulkan vertex format %u has no supported fallback", format);
                return;
            }
            r->vertex_format_conversion[format] = convert;
            r->vertex_conversion_required = true;
        }
    }
}

void pgraph_vk_bind_vertex_attributes(NV2AState *d, unsigned int min_element,
                                      unsigned int max_element,
                                      bool inline_data,
                                      unsigned int inline_stride,
                                      unsigned int provoking_element)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;

    unsigned int num_elements = max_element - min_element + 1;

    if (inline_data) {
        NV2A_VK_DGROUP_BEGIN("%s (num_elements: %d inline stride: %d)",
                             __func__, num_elements, inline_stride);
    } else {
        NV2A_VK_DGROUP_BEGIN("%s (num_elements: %d)", __func__, num_elements);
    }

    pg->compressed_attrs = 0;
    pg->uniform_attrs = 0;
    pg->swizzle_attrs = 0;

    r->num_active_vertex_attribute_descriptions = 0;
    r->num_active_vertex_binding_descriptions = 0;
    memset(r->vertex_attr_cow, 0, sizeof(r->vertex_attr_cow));
    memset(r->vertex_attr_span, 0, sizeof(r->vertex_attr_span));

    for (int i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        VertexAttribute *attr = &pg->vertex_attributes[i];
        NV2A_VK_DGROUP_BEGIN("[attr %02d] format=%s, count=%d, stride=%d", i,
                             vertex_data_array_format_to_str[attr->format],
                             attr->count, attr->stride);
        r->vertex_attribute_to_description_location[i] = -1;
        if (!attr->count) {
            pg->uniform_attrs |= 1 << i;
            NV2A_VK_DPRINTF("inline_value = {%f, %f, %f, %f}",
                            attr->inline_value[0], attr->inline_value[1],
                            attr->inline_value[2], attr->inline_value[3]);
            NV2A_VK_DGROUP_END();
            continue;
        }

        VkFormat vk_format;
        bool needs_conversion = false;
        bool d3d_swizzle = false;

        switch (attr->format) {
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_D3D:
            assert(attr->count == 4);
            if (r->vertex_native_bgra) {
                vk_format = VK_FORMAT_B8G8R8A8_UNORM;
                break;
            }
            d3d_swizzle = true;
            /* fallthru */
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_UB_OGL:
            assert(attr->count <= ARRAY_SIZE(ub_to_count));
            vk_format = ub_to_count[attr->count - 1];
            break;
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S1:
            assert(attr->count <= ARRAY_SIZE(s1_to_count));
            vk_format = s1_to_count[attr->count - 1];
            break;
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_F:
            assert(attr->count <= ARRAY_SIZE(float_to_count));
            vk_format = float_to_count[attr->count - 1];
            break;
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_S32K:
            assert(attr->count <= ARRAY_SIZE(s32k_to_count));
            vk_format = s32k_to_count[attr->count - 1];
            break;
        case NV097_SET_VERTEX_DATA_ARRAY_FORMAT_TYPE_CMP:
            vk_format =
                VK_FORMAT_R32_SINT; // VK_FORMAT_B10G11R11_UFLOAT_PACK32 ??
            /* 3 signed, normalized components packed in 32-bits. (11,11,10) */
            assert(attr->count == 1);
            needs_conversion = true;
            break;
        default:
            fprintf(stderr, "Unknown vertex type: 0x%x\n", attr->format);
            assert(!"Unknown vertex type");
            break;
        }

        nv2a_profile_inc_counter(NV2A_PROF_ATTR_BIND);
        hwaddr attrib_data_addr;
        size_t stride;
        size_t element_size = attr->size * attr->count;
        assert(element_size <= sizeof(attr->inline_value));

        hwaddr start = 0;
        if (inline_data) {
            attrib_data_addr = attr->inline_array_offset;
            stride = inline_stride;
        } else {
            hwaddr dma_len;
            uint8_t *attr_data = (uint8_t *)nv_dma_map(
                d, attr->dma_select ? pg->dma_vertex_b : pg->dma_vertex_a,
                &dma_len);
            assert(attr->offset < dma_len);
            attrib_data_addr = attr_data + attr->offset - d->vram_ptr;
            stride = attr->stride;
            start = attrib_data_addr + min_element * stride;
            update_memory_buffer(d, i, start, pgraph_vertex_fetch_span(
                num_elements, stride, element_size));
        }

        uint32_t provoking_element_index = provoking_element - min_element;
        const uint8_t *last_entry;

        if (inline_data) {
            last_entry =
                (uint8_t *)pgraph_inline_array_data(pg) + attr->inline_array_offset;
        } else {
            last_entry = d->vram_ptr + start;
        }
        if (!stride) {
            // Stride of 0 indicates that only the first element should be
            // used.
            pg->uniform_attrs |= 1 << i;
            pgraph_update_inline_value(attr, last_entry);
            NV2A_VK_DPRINTF("inline_value = {%f, %f, %f, %f}",
                            attr->inline_value[0], attr->inline_value[1],
                            attr->inline_value[2], attr->inline_value[3]);
            NV2A_VK_DGROUP_END();
            continue;
        }

        NV2A_VK_DPRINTF("offset = %08" HWADDR_PRIx, attrib_data_addr);
        last_entry += stride * provoking_element_index;
        pgraph_update_inline_value(attr, last_entry);

        r->vertex_attribute_to_description_location[i] =
            r->num_active_vertex_binding_descriptions;

        r->vertex_binding_descriptions
            [r->num_active_vertex_binding_descriptions++] =
            (VkVertexInputBindingDescription){
                .binding = r->vertex_attribute_to_description_location[i],
                .stride = stride,
                .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
            };

        r->vertex_attribute_descriptions
            [r->num_active_vertex_attribute_descriptions++] =
            (VkVertexInputAttributeDescription){
                .binding = r->vertex_attribute_to_description_location[i],
                .location = i,
                .format = vk_format,
            };

        r->vertex_attribute_offsets[i] = attrib_data_addr;

        if (needs_conversion) {
            pg->compressed_attrs |= (1 << i);
        }
        if (d3d_swizzle) {
            pg->swizzle_attrs |= (1 << i);
        }

        NV2A_VK_DGROUP_END();
    }

    NV2A_VK_DGROUP_END();
}

void pgraph_vk_bind_vertex_attributes_inline(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    PGRAPHVkState *r = pg->vk_renderer_state;

    pg->compressed_attrs = 0;
    pg->uniform_attrs = 0;
    pg->swizzle_attrs = 0;

    r->num_active_vertex_attribute_descriptions = 0;
    r->num_active_vertex_binding_descriptions = 0;
    memset(r->vertex_attr_cow, 0, sizeof(r->vertex_attr_cow));
    memset(r->vertex_attr_span, 0, sizeof(r->vertex_attr_span));

    for (int i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        VertexAttribute *attr = &pg->vertex_attributes[i];
        if (attr->inline_buffer_populated) {
            r->vertex_attribute_to_description_location[i] =
                r->num_active_vertex_binding_descriptions;
            r->vertex_binding_descriptions
                [r->num_active_vertex_binding_descriptions++] =
                (VkVertexInputBindingDescription){
                    .binding =
                        r->vertex_attribute_to_description_location[i],
                    .stride = 4 * sizeof(float),
                    .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
                };
            r->vertex_attribute_descriptions
                [r->num_active_vertex_attribute_descriptions++] =
                (VkVertexInputAttributeDescription){
                    .binding =
                        r->vertex_attribute_to_description_location[i],
                    .location = i,
                    .format = VK_FORMAT_R32G32B32A32_SFLOAT,
                };
            memcpy(attr->inline_value,
                   attr->inline_buffer + (pg->inline_buffer_length - 1) * 4,
                   sizeof(attr->inline_value));
        } else {
            r->vertex_attribute_to_description_location[i] = -1;
            pg->uniform_attrs |= 1 << i;
        }
    }
}
