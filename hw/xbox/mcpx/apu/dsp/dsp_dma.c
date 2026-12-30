/*
 * MCPX DSP DMA
 *
 * Copyright (c) 2015 espes
 * Copyright (c) 2020-2021 Matt Borgerson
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
#include "qemu/compiler.h"
#include "debug.h"
#include "dsp_dma.h"
#include "dsp_dma_regs.h"
#include "interp/dsp_cpu_regs.h"

#ifdef DEBUG

const char *buffer_names[] = {
    "fifo0",            /* 0x0 */
    "fifo1",            /* 0x1 */
    "fifo2",            /* 0x2 */
    "fifo3",            /* 0x3 */
    "<unknown-0x4>",    /* 0x4 */
    "<unknown-0x5>",    /* 0x5 */
    "<unknown-0x6>",    /* 0x6 */
    "<unknown-0x7>",    /* 0x7 */
    "scratch-alias",    /* 0x8 */
    "scratch-alias",    /* 0x9 */
    "scratch-alias",    /* 0xA */
    "scratch-alias",    /* 0xB */
    "<unknown-0xc>",    /* 0xC */
    "<unknown-0xd>",    /* 0xD */
    "scratch-circular", /* 0xE */
    "scratch"           /* 0xF */
};

const char *format_names[] = {
    "8 bit",         /* 0x0 */
    "16 bit",        /* 0x1 */
    "24 bit msb",    /* 0x2 */
    "32 bit",        /* 0x3 */
    "<invalid-0x4>", /* 0x4 */
    "<invalid-0x5>", /* 0x5 */
    "24 bit lsb",    /* 0x6 */
    "<invalid-0x7>"  /* 0x7 */
};

const char *space_names[] = {
    "x", /* DSP_SPACE_X, 0x0 */
    "y", /* DSP_SPACE_Y, 0x1 */
    "p"  /* DSP_SPACE_P, 0x2 */
};

#endif

/* A transfer under way: the DSP's words it is at, and how each becomes
 * host bytes (or the other way), run by run of the host's memory */
typedef struct DmaTransfer {
    DSPDMAState *s;
    int space;
    uint32_t addr;          /* the DSP address of item 0 */
    uint32_t *mem;          /* the words in place, or NULL: by callbacks */
    unsigned int item_size;
    uint32_t item_mask;
    bool to_host;
    bool zero_aperture;     /* bounded compatibility space: generate/discard */
    bool interleave;        /* item n is channel n % channels, block n / channels */
    uint32_t channels;
    uint32_t blocks;
    uint32_t n;             /* items done */
    int32_t step;           /* signed 10-bit item/channel stride */
    uint32_t flat_addr;     /* item zero in the DMA's flat DSP map */
    uint32_t borrow_base;   /* flat start of mem's validated envelope */
    uint32_t borrow_words;
    /* A split sample owns at most four bytes between synchronous
     * host lends. No host pointer survives a callback; this node owns it. */
    uint8_t fragment[4];
    unsigned fragment_used;
    dsp_dma_run_func convert;
} DmaTransfer;

static inline uint32_t dma_item_index(const DmaTransfer *t, uint32_t n)
{
    return t->interleave ? (n % t->channels) * t->blocks + n / t->channels : n;
}

static inline uint32_t dma_word_read(const DmaTransfer *t, uint32_t n)
{
    uint32_t idx = dma_item_index(t, n);
    return t->mem ? t->mem[idx] : t->s->mem_read(t->s->mem_opaque, t->space, t->addr + idx);
}

static inline void dma_word_write(const DmaTransfer *t, uint32_t n, uint32_t v)
{
    uint32_t idx = dma_item_index(t, n);
    if (t->mem) {
        t->mem[idx] = v;
    } else {
        t->s->mem_write(t->s->mem_opaque, t->space, t->addr + idx, v);
    }
}

/* one run of the host's memory: the items in it converted */
static void dma_run(void *user, uint8_t *host, size_t bytes)
{
    DmaTransfer *t = user;
    size_t items = bytes / t->item_size;

    assert(bytes % t->item_size == 0);
    if (t->zero_aperture) {
        if (t->to_host) {
            memset(host, 0, bytes);
        }
        t->n += items;
        return;
    }
    /* Outbound 32-bit slots preserve raw DSP words, including upper bits.
     * Keep conversion/callback/interleaved paths and overlapping transfers
     * ordered word by word. The walker still owns fencing and dirty tracking. */
    if (t->to_host && t->item_size == 4 && t->mem && !t->interleave) {
        const uint32_t *src = t->mem + t->n;
        uintptr_t a = (uintptr_t)host, b = (uintptr_t)src;
        if (a >= b ? a - b >= bytes : b - a >= bytes) {
            memcpy(host, src, bytes);
            t->n += items;
            return;
        }
    }
    /* Start at the current scatter-gather item, then walk channels without
     * dividing every sample. Read and publish each word in the original order
     * so even overlapping host/DSP spans retain their scalar semantics. */
    if (t->mem && t->to_host && t->interleave && items) {
        uint32_t channel = t->n % t->channels;
        uint32_t block = t->n / t->channels;
        uint32_t idx = channel * t->blocks + block;
        if (t->item_size == 2) {
            for (size_t i = 0; i < items; i++) {
                uint16_t v = t->mem[idx] >> 8;
                memcpy(host + i * 2, &v, 2);
                idx += t->blocks;
                if (++channel == t->channels) {
                    channel = 0;
                    idx = ++block;
                }
            }
        } else {
            for (size_t i = 0; i < items; i++) {
                uint32_t v = t->mem[idx];
                memcpy(host + i * 4, &v, 4);
                idx += t->blocks;
                if (++channel == t->channels) {
                    channel = 0;
                    idx = ++block;
                }
            }
        }
        t->n += items;
        return;
    }
    /* Callback-backed spans cannot be borrowed, but their channel indexing
     * can still advance without per-item division. Keep each device/mapped
     * read immediately before its corresponding host store. */
    if (!t->mem && t->to_host && t->interleave && items) {
        uint32_t channel = t->n % t->channels;
        uint32_t block = t->n / t->channels;
        uint32_t idx = channel * t->blocks + block;
        if (t->item_size == 2) {
            for (size_t i = 0; i < items; i++) {
                uint16_t v = t->s->mem_read(t->s->mem_opaque, t->space, t->addr + idx) >> 8;
                memcpy(host + i * 2, &v, 2);
                idx += t->blocks;
                if (++channel == t->channels) {
                    channel = 0;
                    idx = ++block;
                }
            }
        } else {
            for (size_t i = 0; i < items; i++) {
                uint32_t v = t->s->mem_read(t->s->mem_opaque, t->space, t->addr + idx);
                memcpy(host + i * 4, &v, 4);
                idx += t->blocks;
                if (++channel == t->channels) {
                    channel = 0;
                    idx = ++block;
                }
            }
        }
        t->n += items;
        return;
    }
    /* Plain sequential RAM needs neither callback dispatch nor channel
     * indexing per item. Keep aliasing legal: overlapping runs must retain
     * scalar ordering, and unaligned host words still use memcpy. */
    if (t->mem && !t->interleave) {
        uint32_t *mem = t->mem + t->n;
        if (t->to_host) {
            if (t->item_size == 2) {
                for (size_t i = 0; i < items; i++) {
                    uint16_t v = mem[i] >> 8;
                    memcpy(host + i * 2, &v, 2);
                }
            } else {
                for (size_t i = 0; i < items; i++) {
                    uint32_t v = mem[i];
                    memcpy(host + i * 4, &v, 4);
                }
            }
        } else if (t->item_size == 2) {
            for (size_t i = 0; i < items; i++) {
                uint16_t v;
                memcpy(&v, host + i * 2, 2);
                mem[i] = (uint32_t)v << 8;
            }
        } else {
            uint32_t mask = t->item_mask;
            for (size_t i = 0; i < items; i++) {
                uint32_t v;
                memcpy(&v, host + i * 4, 4);
                mem[i] = v & mask;
            }
        }
        t->n += items;
        return;
    }
    /* The earlier paths consumed plain RAM and interleaved output. A
     * sequential callback span needs no direct-memory test or channel-index
     * calculation per item; keep the actual read/write callbacks per word. */
    if (!t->interleave) {
        uint32_t addr = t->addr + t->n;
        if (t->to_host) {
            if (t->item_size == 2) {
                for (size_t i = 0; i < items; i++) {
                    uint16_t v = t->s->mem_read(t->s->mem_opaque, t->space, addr + i) >> 8;
                    memcpy(host + i * 2, &v, 2);
                }
            } else {
                for (size_t i = 0; i < items; i++) {
                    uint32_t v = t->s->mem_read(t->s->mem_opaque, t->space, addr + i);
                    memcpy(host + i * 4, &v, 4);
                }
            }
        } else if (t->item_size == 2) {
            for (size_t i = 0; i < items; i++) {
                uint16_t v;
                memcpy(&v, host + i * 2, 2);
                t->s->mem_write(t->s->mem_opaque, t->space, addr + i, (uint32_t)v << 8);
            }
        } else {
            for (size_t i = 0; i < items; i++) {
                uint32_t v;
                memcpy(&v, host + i * 4, 4);
                t->s->mem_write(t->s->mem_opaque, t->space, addr + i, v & t->item_mask);
            }
        }
        t->n += items;
        return;
    }
    if (t->to_host) {
        if (t->item_size == 2) {
            for (size_t i = 0; i < items; i++) {
                uint16_t v = dma_word_read(t, t->n + i) >> 8;
                memcpy(host + i * 2, &v, 2);
            }
        } else {
            for (size_t i = 0; i < items; i++) {
                uint32_t v = dma_word_read(t, t->n + i);
                memcpy(host + i * 4, &v, 4);
            }
        }
    } else {
        if (t->item_size == 2) {
            for (size_t i = 0; i < items; i++) {
                uint16_t v;
                memcpy(&v, host + i * 2, 2);
                dma_word_write(t, t->n + i, (uint32_t)v << 8);
            }
        } else {
            for (size_t i = 0; i < items; i++) {
                uint32_t v;
                memcpy(&v, host + i * 4, 4);
                dma_word_write(t, t->n + i, v & t->item_mask);
            }
        }
    }
    t->n += items;
}

/* Map only a complete envelope in one DMA window. Backend borrowing still
 * validates actual RAM, aliases, byte order and program-memory permissions. */
static bool dma_map_span(uint32_t addr, uint32_t words, int *space, uint32_t *offset)
{
    uint32_t end;
    if (addr < 0x1800) {
        *space = DSP_SPACE_X; *offset = addr; end = 0x1800;
    } else if (addr < 0x2000) {
        *space = DSP_SPACE_Y; *offset = addr - 0x1800; end = 0x2000;
    } else if (addr >= 0x2800 && addr < 0x3800) {
        *space = DSP_SPACE_P; *offset = addr - 0x2800; end = 0x3800;
    } else {
        return false;
    }
    return words <= end - addr;
}

/* Descriptors share the payload's flat map. Keep the synchronous backend
 * snapshot for a whole window; boundary nodes snapshot each mapped word into
 * the same seven-word owner before any payload or writeback can change it. */
static void dma_read_descriptor(DSPDMAState *s, uint32_t addr,
                                DSPDMADescriptor *node)
{
    int space;
    uint32_t offset;
    if (s->mem_descriptor &&
        dma_map_span(addr, DSP_DMA_DESC_WORDS, &space, &offset)) {
        s->mem_descriptor(s->mem_opaque, space, offset, node);
        return;
    }
    for (unsigned i = 0; i < DSP_DMA_DESC_WORDS; i++) {
        node->words[i] = dma_map_span(addr + i, 1, &space, &offset) ?
            s->mem_read(s->mem_opaque, space, offset) : 0;
    }
}

static void dma_flat_write(DSPDMAState *s, uint32_t addr, uint32_t value)
{
    int space;
    uint32_t offset;
    if (dma_map_span(addr, 1, &space, &offset)) {
        s->mem_write(s->mem_opaque, space, offset, value);
    }
}

static uint8_t dma_pack_u8(uint32_t word)
{
    /* Bias signed 24-bit PCM before rounding, avoiding signed right shift.
     * The positive endpoint rounds to 256 and saturates to unsigned 255. */
    uint32_t rounded = (((word & 0xffffff) ^ 0x800000) + 0x8000) >> 16;
    return rounded > 255 ? 255 : rounded;
}

/* Irregular strides and byte PCM use the same host lend, with no staging
 * payload. Every callback precedes its matching store, preserving overlaps.
 * A strided envelope may cross mapped spaces and holes. */
static void dma_strided_run(void *user, uint8_t *host, size_t bytes)
{
    DmaTransfer *t = user;
    assert(bytes % t->item_size == 0);
    size_t items = bytes / t->item_size;
    for (size_t i = 0; i < items; i++) {
        uint32_t n = t->n++;
        int64_t delta = t->interleave ?
            (int64_t)(n / t->channels) + (int64_t)(n % t->channels) * t->step :
            (int64_t)n * t->step;
        uint32_t addr = t->flat_addr + (uint32_t)delta;
        int space = 0;
        uint32_t offset = 0;
        uint32_t index = addr - t->borrow_base;
        assert(!t->mem || index < t->borrow_words);
        bool mapped = !t->mem && dma_map_span(addr, 1, &space, &offset);
        uint32_t value = 0;
        if (t->to_host) {
            if (t->mem) value = t->mem[index];
            else if (mapped) value = t->s->mem_read(t->s->mem_opaque, space, offset);
            if (t->item_size == 1) {
                host[i] = dma_pack_u8(value);
            } else if (t->item_size == 2) {
                uint16_t half = value >> 8;
                memcpy(host + i * 2, &half, 2);
            } else {
                memcpy(host + i * 4, &value, 4);
            }
        } else {
            if (t->item_size == 1) {
                value = (uint32_t)(host[i] ^ 0x80) << 16;
            } else if (t->item_size == 2) {
                uint16_t half;
                memcpy(&half, host + i * 2, 2);
                value = (uint32_t)half << 8;
            } else {
                memcpy(&value, host + i * 4, 4);
                value &= t->item_mask;
            }
            if (t->mem) t->mem[index] = value;
            else if (mapped) t->s->mem_write(t->s->mem_opaque, space, offset, value);
        }
    }
}

/* Format 2 between the host and DSP words in place: item by item in order,
 * for the two may overlap, or two at a time where they do not */
static void dma_msb_lent(DmaTransfer *t, uint8_t *host, size_t items)
{
    uint32_t channel = t->interleave ? t->n % t->channels : 0;
    int64_t first = t->interleave ? t->n / t->channels :
                                    (int64_t)t->n * t->step;
    int64_t at = (int64_t)t->flat_addr - t->borrow_base;
    int64_t index = at + first + (int64_t)channel * t->step;
    size_t i = 0;

    t->n += items;
    if (!t->interleave && t->step == 1) {
        uint32_t *mem = t->mem + index;
        uintptr_t a = (uintptr_t)host, b = (uintptr_t)mem;

        assert(index >= 0 && index + (int64_t)items <= t->borrow_words);
        if (a >= b ? a - b >= items * 4 : b - a >= items * 4) {
            for (; i + 2 <= items; i += 2) {
                uint64_t two;
                if (t->to_host) {
                    memcpy(&two, mem + i, 8);
                    two = (two << 8) & UINT64_C(0xffffff00ffffff00);
                    memcpy(host + i * 4, &two, 8);
                } else {
                    memcpy(&two, host + i * 4, 8);
                    two = (two >> 8) & UINT64_C(0x00ffffff00ffffff);
                    memcpy(mem + i, &two, 8);
                }
            }
            index += (int64_t)i;
        }
    }
    for (; i < items; i++) {
        uint32_t value;

        assert(index >= 0 && index < t->borrow_words);
        if (t->to_host) {
            value = t->mem[index] << 8;
            memcpy(host + i * 4, &value, 4);
        } else {
            memcpy(&value, host + i * 4, 4);
            t->mem[index] = value >> 8;
        }
        index += t->step;
        if (t->interleave && ++channel == t->channels) {
            channel = 0;
            index = at + ++first;
        }
    }
}

/* Format 2 aligns the 24-bit word above a padding byte. Keep the whole item
 * in a scalar before publishing, including when host and DSP lends overlap. */
static void dma_msb_run(void *user, uint8_t *host, size_t bytes)
{
    DmaTransfer *t = user;
    assert(bytes % 4 == 0);
    if (t->mem) {
        dma_msb_lent(t, host, bytes / 4);
        return;
    }
    for (size_t i = 0; i < bytes / 4; i++) {
        uint32_t n = t->n++;
        int64_t delta = t->interleave ?
            (int64_t)(n / t->channels) + (int64_t)(n % t->channels) * t->step :
            (int64_t)n * t->step;
        uint32_t addr = t->flat_addr + (uint32_t)delta;
        int space = 0;
        uint32_t offset = 0;
        bool mapped = dma_map_span(addr, 1, &space, &offset);
        uint8_t *slot = host + i * 4;
        if (t->to_host) {
            uint32_t value = mapped ?
                t->s->mem_read(t->s->mem_opaque, space, offset) : 0;
            slot[0] = 0;
            slot[1] = value;
            slot[2] = value >> 8;
            slot[3] = value >> 16;
        } else {
            uint32_t value = (uint32_t)slot[1] | (uint32_t)slot[2] << 8 |
                             (uint32_t)slot[3] << 16;
            if (mapped) t->s->mem_write(t->s->mem_opaque, space, offset, value);
        }
    }
}

/* Format 3 consumes intact word pairs. Capture one complete item before any
 * destination write: overlapping host/DSP lends must not tear its two words.
 * This is two scalar conversion values, never a staged transfer payload. */
static void dma_pair_run(void *user, uint8_t *host, size_t bytes)
{
    DmaTransfer *t = user;
    assert(bytes % 4 == 0);
    for (size_t i = 0; i < bytes / 4; i++) {
        uint32_t n = t->n++;
        int64_t item = t->interleave ?
            (int64_t)(n / t->channels) + (int64_t)(n % t->channels) * t->step :
            (int64_t)n * t->step;
        uint32_t first = t->flat_addr + (uint32_t)(item * 2);
        uint8_t *slot = host + i * 4;
        uint32_t words[2];
        if (!t->to_host) {
            words[0] = (uint32_t)slot[0] << 16;
            words[1] = (uint32_t)slot[1] | (uint32_t)slot[2] << 8 |
                       (uint32_t)slot[3] << 16;
        }
        for (unsigned w = 0; w < 2; w++) {
            uint32_t addr = first + w, index = addr - t->borrow_base;
            int space = 0;
            uint32_t offset = 0;
            assert(!t->mem || index < t->borrow_words);
            bool mapped = !t->mem && dma_map_span(addr, 1, &space, &offset);
            if (t->to_host) {
                words[w] = t->mem ? t->mem[index] : mapped ?
                    t->s->mem_read(t->s->mem_opaque, space, offset) : 0;
            } else if (t->mem) {
                t->mem[index] = words[w];
            } else if (mapped) {
                t->s->mem_write(t->s->mem_opaque, space, offset, words[w]);
            }
        }
        if (t->to_host) {
            slot[0] = words[0] >> 16;
            slot[1] = words[1];
            slot[2] = words[1] >> 8;
            slot[3] = words[1] >> 16;
        }
    }
}

/* Preserve the converters' whole-item contract across arbitrary SGE splits.
 * Aligned prefixes still convert directly in the current host lend. */
static void dma_fragment_run(void *user, uint8_t *host, size_t bytes)
{
    DmaTransfer *t = user;
    unsigned width = t->item_size;
    assert(width == 2 || width == 4);
    assert(t->fragment_used < width && t->convert && t->convert != dma_fragment_run);
    if (t->fragment_used && bytes) {
        size_t part = MIN(bytes, width - t->fragment_used);
        if (t->to_host) memcpy(host, t->fragment + t->fragment_used, part);
        else memcpy(t->fragment + t->fragment_used, host, part);
        t->fragment_used += part;
        host += part;
        bytes -= part;
        if (t->fragment_used == width) {
            /* Publish input before touching later bytes: they may alias its
             * DSP destination. Output similarly drains before its next read. */
            if (!t->to_host) t->convert(t, t->fragment, width);
            t->fragment_used = 0;
        }
    }
    size_t whole = bytes - bytes % width;
    if (whole) {
        t->convert(t, host, whole);
        host += whole;
        bytes -= whole;
    }
    if (bytes) {
        assert(!t->fragment_used);
        if (t->to_host) {
            t->convert(t, t->fragment, width);
            memcpy(host, t->fragment, bytes);
        } else {
            memcpy(t->fragment, host, bytes);
        }
        t->fragment_used = bytes;
    }
}

/* Scratch descriptor addresses and the published cursor are DSP words.
 * Keep arithmetic in the scratch address space before the SGE lookup.
 * A zero ring size selects a linear buffer, whose offset is byte precise. */
static void dma_scratch_walk(DSPDMAState *s, uint32_t base, uint32_t *offset,
                             uint32_t ring_size, size_t bytes, bool direction,
                             DmaTransfer *t, dsp_dma_run_func run)
{
    const uint32_t address_space = 1u << 24;
    const uint32_t ring_end = (MIN(ring_size, address_space) + 3u) & ~3u;
    *offset &= address_space - 1;
    if (ring_size) {
        *offset &= ~3u;
    }
    while (bytes) {
        uint32_t address = (base + *offset) & (address_space - 1);
        /* Outside the ring, the cursor advances to the end of its word.
         * Crossing zero can put the next byte back inside the ring. */
        uint32_t end = *offset < ring_end ? ring_end : address_space;
        size_t chunk = MIN(bytes, end - *offset);
        chunk = MIN(chunk, address_space - address);
        s->scratch_walk(s->rw_opaque, address, chunk, direction, run, t);
        *offset += chunk;
        if (*offset == end) {
            *offset = 0;
        }
        bytes -= chunk;
    }
}

static void dsp_dma_run(DSPDMAState *s)
{
    unsigned nodes = 0;
    if (!(s->control & DMA_CONTROL_RUNNING)
        || (s->control & DMA_CONTROL_FROZEN)) {
        return;
    }

    while (!(s->next_block & NODE_POINTER_EOL)) {
        /* Hardware DMA runs beside the DSP, which can STOP a looping chain.
         * Bound synchronous work, retaining NEXT_BLOCK for a later poll. */
        if (nodes++ == 4096) {
            return;
        }
        uint32_t current_block = s->next_block;
        bool previous_eol = s->eol;
        uint32_t addr = current_block & NODE_POINTER_VAL;

        /* Snapshot every field before payload callbacks or writeback can
         * alter an overlapping descriptor. No borrowed header survives here. */
        DSPDMADescriptor node;
        dma_read_descriptor(s, addr, &node);
        uint32_t next_block = node.words[DSP_DMA_DESC_NEXT], control = node.words[DSP_DMA_DESC_CONTROL], count = node.words[DSP_DMA_DESC_COUNT];
        uint32_t dsp_offset = node.words[DSP_DMA_DESC_DSP_OFFSET], scratch_offset = node.words[DSP_DMA_DESC_SCRATCH_OFFSET];
        uint32_t scratch_base = node.words[DSP_DMA_DESC_SCRATCH_BASE], scratch_size = node.words[DSP_DMA_DESC_SCRATCH_SIZE] + 1;

        s->next_block = next_block;
        if (s->next_block & NODE_POINTER_EOL) {
            s->eol = true;
        }

        /* Decode control word */
        bool     dsp_interleave          = (control >> 0) & 1;
        bool     direction               = control & NODE_CONTROL_DIRECTION;
        uint32_t intr_sel                = (control >>  2) & 0x3;
        bool     buffer_offset_writeback = (control >>  4) & 1;
        uint32_t buf_id                  = (control >>  5) & 0xf;
        uint32_t format                  = (control >> 10) & 0x7;
        /* Bits 9 and 13 have no observed effect on silicon. */
        int32_t dsp_step = (control >> 14) & 0x3ff;
        if (dsp_step & 0x200) dsp_step -= 0x400;

        /* Invalid node encodings are guest data, not host invariants. Reject
         * before borrowing payload memory or applying optional writeback. */
        bool buffer_valid = buf_id <= 3 || (buf_id >= 8 && buf_id <= 11) ||
                            buf_id >= 14;
        if (!buffer_valid || format == 4 || format == 5 || format == 7) {
            s->error = true;
            continue;
        }

        /* Decode count for interleaved mode */
        uint32_t channel_count = (count & 0xF) + 1;
        uint32_t block_count = count >> 4;

        unsigned int item_size = 4;
        uint32_t item_mask = 0xffffffff;
        // bool lsb = (format == 6); // FIXME

        switch(format) {
        case 0:
            item_size = 1;
            item_mask = 0x000000ff;
            break;
        case 1:
            item_size = 2;
            item_mask = 0x0000ffff;
            break;
        case 2:
        case 6:
            item_size = 4;
            item_mask = 0x00ffffff;
            break;
        case 3:
            break; /* Four host bytes consume two DSP words. */
        default:
            fprintf(stderr, "Unknown dsp dma format: 0x%x\n", format);
            assert(!"Unknown dsp dma format");
            break;
        }

        uint32_t words = dsp_interleave ? block_count * channel_count : count;
        size_t transfer_size = (size_t)words * item_size;
        /* The buffer bus moves whole 32-bit units, even for narrow samples.
         * A rejected node still contributes its next pointer and EOL latch. */
        if (transfer_size & 3) {
            s->error = true;
            continue;
        }

        /* An unmapped descriptor is all zeroes and follows NEXT=$0000.
         * Empty nodes need neither sample conversion nor a host-memory lend. */
        if (!words) {
            if (buf_id == 0xe) scratch_offset &= ~3u;
            if (buffer_offset_writeback) {
                dma_flat_write(s, addr + DSP_DMA_DESC_SCRATCH_OFFSET, scratch_offset);
            }
            goto node_done;
        }

        /* Preserve the observed non-completion for an out-of-range FIFO
         * cursor, and contain unusable bounds without a synthetic stop.
         * One retry per poll bounds host work and leaves STOP effective.
         * Later reprogramming may make a retry possible (unprobed recovery). */
        if (buf_id <= 3 && s->fifo_valid &&
            !s->fifo_valid(s->rw_opaque, buf_id, transfer_size, direction)) {
            s->next_block = current_block;
            s->eol = previous_eol;
            return;
        }

        /* Bound the actually visited words, including negative and zero
         * strides. No signed overflow or speculative cross-window pointer. */
        int64_t low = 0, high = 0;
        if (words) {
            int64_t reach = (int64_t)(dsp_interleave ? channel_count - 1 : words - 1) * dsp_step;
            low = reach < 0 ? reach : 0;
            high = (reach > 0 ? reach : 0) + (dsp_interleave ? block_count - 1 : 0);
        }
        low += dsp_offset;
        high += dsp_offset;
        if (format == 3) {
            low = (low - dsp_offset) * 2 + dsp_offset;
            high = (high - dsp_offset) * 2 + dsp_offset + 1;
        }
        int mem_space = 0;
        uint32_t mem_address = 0;
        uint32_t span = words ? (uint32_t)(high - low + 1) : 0;
        bool one_window = low >= 0 && high <= UINT32_MAX && high - low < 0x1800 &&
            dma_map_span((uint32_t)low, span, &mem_space, &mem_address);
        bool regular = dsp_interleave ? dsp_step == (int32_t)block_count : dsp_step == 1;
        /* The existing zero/discard shortcut is valid only when the entire
         * visited envelope stays in this compatibility aperture. */
        bool zero_aperture = low >= 0x4000 && high < 0x8000;
        dsp_dma_run_func run = (regular && one_window) || zero_aperture ? dma_run : dma_strided_run;
        /* Byte PCM has its own rounding/bias, including silence in holes.
         * Keep the optimized wider conversion callback unchanged. */
        if (item_size == 1) run = dma_strided_run;
        if (format == 3) run = dma_pair_run;
        DmaTransfer t = {
            .s = s, .space = mem_space, .addr = mem_address,
            .item_size = item_size, .item_mask = item_mask,
            .to_host = direction, .zero_aperture = zero_aperture,
            .interleave = dsp_interleave, .channels = channel_count,
            .blocks = block_count, .step = dsp_step, .flat_addr = dsp_offset,
            .borrow_base = (uint32_t)low, .borrow_words = span,
        };
        assert(item_size == 1 || item_size == 2 || item_size == 4);
        /* Irregular P reads validate only visited instruction words; lending
         * a sparse envelope would scan unrelated code. P writes must always
         * use the backend's invalidation path. Ordinary P reads keep bulk. */
        bool borrow = run == dma_run || mem_space != DSP_SPACE_P;
        if (one_window && !zero_aperture && borrow && s->mem_ptr) {
            t.mem = s->mem_ptr(s->mem_opaque, mem_space, mem_address, span, !direction);
        }
        /* Preserve regular P-window validation/lending above, then select
         * the MSB conversion without changing the existing wider callback. */
        if (format == 2) run = dma_msb_run;
        if (item_size > 1) {
            t.convert = run;
            run = dma_fragment_run;
        }

        if (direction) {
            switch (buf_id) {
            case 0x0:
            case 0x1:
            case 0x2:
            case 0x3:
                s->fifo_walk(s->rw_opaque, buf_id, transfer_size, true, run, &t);
                break;
            case 0xE:
                dma_scratch_walk(s, scratch_base, &scratch_offset, scratch_size, transfer_size, true, &t, run);
                break;
            case 0x8:
            case 0x9:
            case 0xA:
            case 0xB:
            case 0xF:
                dma_scratch_walk(s, 0, &scratch_offset, 0, transfer_size, true, &t, run);
                break;
            default:
                fprintf(stderr, "Unknown DSP DMA buffer: 0x%x\n", buf_id);
                assert(!"Unknown dsp dma buffer");
                break;
            }
        } else {
            if (buf_id <= 3) {
                s->fifo_walk(s->rw_opaque, buf_id, transfer_size, false, run, &t);
            } else if (buf_id == 0xe) {
                dma_scratch_walk(s, scratch_base, &scratch_offset, scratch_size, transfer_size, false, &t, run);
            } else if (buf_id == 0xf || (buf_id >= 0x8 && buf_id <= 0xb)) {
                dma_scratch_walk(s, 0, &scratch_offset, 0, transfer_size, false, &t, run);
            } else {
                fprintf(stderr, "Unhandled DSP DMA buffer: 0x%x\n", buf_id);
                assert(!"Unhandled dsp dma buffer");
            }
        }

        assert(!t.fragment_used);
        if (buffer_offset_writeback) {
            dma_flat_write(s, addr + DSP_DMA_DESC_SCRATCH_OFFSET, scratch_offset);
        }
node_done:
        /* A valid completed node latches bits 4..6 independently of EOL. */
        if (intr_sel && s->interrupt) {
            s->interrupt(s->interrupt_opaque, 1u << (3 + intr_sel));
        }
    }
}

/* Only pending work needs another bounded slice. Polling an already completed
 * engine must never repeat data movement or consume polling credit here. */
void dsp_dma_poll(DSPDMAState *s)
{
    if ((s->control & DMA_CONTROL_RUNNING) &&
        !(s->next_block & NODE_POINTER_EOL)) {
        dsp_dma_run(s);
    }
}

/* Observing the latched completion ends the emulated START visibility window.
 * EOL itself remains latched until the DSP acknowledges its interrupt bit. */
void dsp_dma_completion_seen(DSPDMAState *s)
{
    if (!(s->next_block & NODE_POINTER_EOL)) {
        return;
    }
    if (s->eol && !(s->control & DMA_CONTROL_FROZEN)) {
        s->control &= ~DMA_CONTROL_RUNNING;
        s->dma_read_count = 0;
    }
}

uint32_t dsp_dma_read(DSPDMAState *s, DSPDMARegister reg)
{
    switch (reg) {
    case DMA_CONFIGURATION:
        return s->configuration;
    case DMA_CONTROL:
        /* A long or looping chain yields between bounded slices so the DSP
         * can issue STOP. Completed chains never replay their payload. */
        dsp_dma_poll(s);
        /* Preserve START credit until the chain finishes, and while frozen. */
        if ((s->next_block & NODE_POINTER_EOL) &&
            (s->control & DMA_CONTROL_RUNNING) &&
            !(s->control & DMA_CONTROL_FROZEN)) {
            s->dma_read_count++;
            if (s->dma_read_count > 2) {
                s->control &= ~DMA_CONTROL_RUNNING;
                s->dma_read_count = 0;
            }
        }
        return s->control;
    case DMA_START_BLOCK:
        return s->start_block;
    case DMA_NEXT_BLOCK:
        return s->next_block;
    default:
        assert(!"Invalid register for dsp_dma_read");
    }
    return 0;
}

void dsp_dma_write(DSPDMAState *s, DSPDMARegister reg, uint32_t v)
{
    switch (reg) {
    case DMA_CONFIGURATION:
        s->configuration = v;
        break;
    case DMA_CONTROL:
        switch(v & DMA_CONTROL_ACTION) {
        case DMA_CONTROL_ACTION_START:
            s->control |= DMA_CONTROL_RUNNING;
            s->control &= ~DMA_CONTROL_STOPPED;
            s->dma_read_count = 0;
            break;
        case DMA_CONTROL_ACTION_STOP:
            /* Silicon returns idle (zero), never a synthetic STOPPED bit. */
            s->control &= ~(DMA_CONTROL_RUNNING | DMA_CONTROL_STOPPED);
            s->dma_read_count = 0;
            break;
        case DMA_CONTROL_ACTION_FREEZE:
            s->control |= DMA_CONTROL_FROZEN;
            /* START already moved the data. Keep its completion pending,
             * rather than letting a frozen status read acknowledge it. */
            if (s->eol) {
                s->eol = false;
                s->eol_held = true;
            }
            break;
        case DMA_CONTROL_ACTION_UNFREEZE:
            s->control &= ~DMA_CONTROL_FROZEN;
            if (s->eol_held) {
                s->eol_held = false;
                s->eol = true;
            }
            break;
        default:
            /* NOP, ABORT and reserved actions leave engine and pointer alone. */
            return; /* No action may replay a synchronous transfer. */
        }
        dsp_dma_run(s);
        break;
    case DMA_START_BLOCK:
        s->start_block = v;
        break;
    case DMA_NEXT_BLOCK:
        s->next_block = v;
        break;
    default:
        assert(!"Invalid dma write register");
    }
}

