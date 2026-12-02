/*
 * xemu XBE accessing
 *
 * Helper functions to get details about the currently running executable.
 *
 * Copyright (C) 2020-2021 Matt Borgerson
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "xemu-xbe.h"
#include "qemu/osdep.h"
#include <math.h>
#include "hw/hw.h"
#include "hw/i386/pc.h"
#include "hw/pci/pci.h"
#include "system/hw_accel.h"
#include "cpu.h"
#include "exec/target_page.h"
#include "libretro/dsp-ownership.h"

static int virt_to_phys(vaddr vaddr, hwaddr *phys_addr)
{
    MemTxAttrs attrs;
    CPUState *cs;
    hwaddr gpa;

    cs = qemu_get_cpu(0);
    if (!cs) {
        return 1; // No cpu
    }

    cpu_synchronize_state(cs);

    gpa = cpu_get_phys_page_attrs_debug(cs, vaddr & TARGET_PAGE_MASK, &attrs);
    if (gpa == -1) {
        return 1; // Unmapped
    } else {
        *phys_addr = gpa + (vaddr & ~TARGET_PAGE_MASK);
    }

    return 0;
}

static ssize_t virt_dma_memory_read(vaddr vaddr, void *buf, size_t len)
{
    size_t num_bytes_read = 0;

    while (num_bytes_read < len) {
        // Get physical page for this offset
        hwaddr phys_addr = 0;
        if (virt_to_phys(vaddr + num_bytes_read, &phys_addr) != 0) {
            return -1;
        }

        // Read contents from the page
        size_t bytes_remaining_in_page = TARGET_PAGE_SIZE - (phys_addr & ~TARGET_PAGE_MASK);
        size_t num_bytes_to_read = MIN(len - num_bytes_read, bytes_remaining_in_page);

        // FIXME: Check return value
        dma_memory_read(&address_space_memory,
                        phys_addr,
                        buf + num_bytes_read,
                        num_bytes_to_read,
                        MEMTXATTRS_UNSPECIFIED);

        num_bytes_read += num_bytes_to_read;
    }

    return num_bytes_read;
}

struct xbe *xemu_get_xbe_info(void)
{
    vaddr hdr_addr_virt = 0x10000;

    static struct xbe xbe = {0};

    if (xbe.headers) {
        free(xbe.headers);
        xbe.headers = NULL;
    }

    // Get physical page of headers
    hwaddr hdr_addr_phys = 0;
    if (virt_to_phys(hdr_addr_virt, &hdr_addr_phys) != 0) {
        return NULL;
    }

    // Check `XBEH` signature
    uint32_t sig = ldl_le_phys(&address_space_memory, hdr_addr_phys);
    if (sig != 0x48454258) {
        return NULL;
    }

    // Determine full length of headers
    xbe.headers_len = ldl_le_phys(&address_space_memory,
        hdr_addr_phys + offsetof(struct xbe_header, m_sizeof_headers));
    if (xbe.headers_len > 8*TARGET_PAGE_SIZE) {
        // Headers are unusually large
        return NULL;
    }

    xbe.headers = malloc(xbe.headers_len);
    assert(xbe.headers != NULL);

    // Read all XBE headers
    ssize_t bytes_read = virt_dma_memory_read(hdr_addr_virt,
                                              xbe.headers,
                                              xbe.headers_len);
    if (bytes_read != xbe.headers_len) {
        // Failed to read headers
        return NULL;
    }

    // Extract XBE header fields
    xbe.header = (struct xbe_header *)xbe.headers;

    // Get certificate
    vaddr cert_addr_virt = ldl_le_p(&xbe.header->m_certificate_addr);
    if ((cert_addr_virt == 0) || ((cert_addr_virt + sizeof(struct xbe_certificate)) > (hdr_addr_virt + xbe.headers_len))) {
        // Invalid certificate header (a valid certificate is expected for official titles)
        return NULL;
    }
    xbe.cert = (struct xbe_certificate *)(xbe.headers + cert_addr_virt - hdr_addr_virt);

    return &xbe;
}

/*
 * The running XBE's title id alone, with the checks xemu_get_xbe_info
 * makes, from four reads of the guest's memory: nothing allocated, no
 * headers copied (the core asks once a second).
 */
bool xemu_get_xbe_title_id(uint32_t *title_id)
{
    const vaddr hdr_addr_virt = 0x10000;
    hwaddr hdr_addr_phys = 0;
    uint32_t headers_len, titleid;
    vaddr cert_addr_virt;

    if (virt_to_phys(hdr_addr_virt, &hdr_addr_phys) != 0 ||
        ldl_le_phys(&address_space_memory, hdr_addr_phys) != 0x48454258) {
        return false;
    }
    headers_len = ldl_le_phys(&address_space_memory,
        hdr_addr_phys + offsetof(struct xbe_header, m_sizeof_headers));
    if (headers_len > 8 * TARGET_PAGE_SIZE) {
        return false;
    }
    cert_addr_virt = ldl_le_phys(&address_space_memory,
        hdr_addr_phys + offsetof(struct xbe_header, m_certificate_addr));
    if (cert_addr_virt == 0 ||
        cert_addr_virt + sizeof(struct xbe_certificate) >
            hdr_addr_virt + headers_len) {
        return false;
    }
    if (virt_dma_memory_read(cert_addr_virt +
                             offsetof(struct xbe_certificate, m_titleid),
                             &titleid, sizeof(titleid)) != sizeof(titleid)) {
        return false;
    }
    *title_id = le32_to_cpu(titleid);
    return true;
}

/* Timing experiment for the exact USA1.0 executable. The caller owns BQL and
 * keeps the libretro guest CPU stopped for this entire operation. Owned operands
 * use normal code stores; no mapping or host backup survives the call. */
#include "xemu-doa3-fps.h"

enum { DOA3_FPS_RANGES = 15 + 2 * DOA3_CAMERA_WRITES };
typedef struct Doa3FpsMemory {
    unsigned count;
    uint32_t address[DOA3_FPS_RANGES];
    unsigned size[DOA3_FPS_RANGES];
    bool code[DOA3_FPS_RANGES];
    uint8_t *ram[DOA3_FPS_RANGES];
    MemoryRegion *region[DOA3_FPS_RANGES];
    hwaddr offset[DOA3_FPS_RANGES], physical[DOA3_FPS_RANGES];
} Doa3FpsMemory;

static bool doa3_guest_read(void *opaque, uint32_t address, void *data, unsigned size)
{
    (void)opaque;
    unsigned done = 0;
    while (done < size) {
        hwaddr physical;
        if (virt_to_phys(address + done, &physical))
            return false;
        unsigned n = MIN(size - done, TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK));
        if (dma_memory_read(&address_space_memory, physical, (uint8_t *)data + done, n,
                            MEMTXATTRS_UNSPECIFIED) != MEMTX_OK)
            return false;
        done += n;
    }
    return true;
}

static bool doa3_fps_validated;

void xemu_doa3_fps_invalidate(void)
{
    doa3_fps_validated = false;
}

bool xemu_doa3_fps_supported(void)
{
    doa3_fps_validated = doa3_fps_supported(doa3_guest_read, NULL);
    return doa3_fps_validated;
}

static bool doa3_fps_quick_guard(void)
{
    /* Identity and the three executing seams. Full comparison at title polls
     * and after reset/load/unload invalidation; 32 bytes on ordinary frames. */
    static const struct {
        uint32_t address, value;
    } guard[] = {
        {0x10000, 0x48454258}, {0x10114, 0x3bd9b3c1}, {0x10180, 0x54430001},
        {0x70aa6, 0xd55805c7}, {0x84484, 0xd55805d9}, {0x8448a, 0xa4201dd8},
        {0xa070b, 0xffdf6be8}, {0xb90e0, 0x85ceaea0},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(guard); i++) {
        uint32_t value;
        if (!doa3_guest_read(NULL, guard[i].address, &value, sizeof(value)) ||
            le32_to_cpu(value) != guard[i].value) {
            doa3_fps_validated = false;
            return false;
        }
    }
    return true;
}

static void doa3_guest_write(void *opaque, uint32_t address, const void *data,
                             unsigned size) {
  Doa3FpsMemory *memory = opaque;
  for (unsigned i = 0; i < memory->count; i++) {
    if (address != memory->address[i])
      continue;
    g_assert(size <= memory->size[i]);
    if (memory->code[i]) {
      /* Normal RAM code store invalidates translated blocks, with the
       * guest stopped and every mapping reserved before any write. */
      MemTxResult result =
          address_space_write(&address_space_memory, memory->physical[i],
                              MEMTXATTRS_UNSPECIFIED, data, size);
      g_assert(result == MEMTX_OK);
    } else {
      lr_dsp_ownership_callback(NULL, memory->region[i], memory->offset[i], size, true);
      memcpy(memory->ram[i], data, size);
      memory_region_set_dirty(memory->region[i], memory->offset[i], size);
    }
    return;
  }
  g_assert_not_reached();
}

/* A temporary page lend for an actual41x41 wave field. Only a timestep
 * transition maps/scans the grid. It lives inside this stopped-CPU call;
 * neither a guest pointer nor a mapped page survives it. */
#define DOA3_WAVE_PAGES 21
static_assert(DOA3_WAVE_BYTES + TARGET_PAGE_SIZE - 1 <= DOA3_WAVE_PAGES * TARGET_PAGE_SIZE,
              "bounded wave page lend");
typedef struct Doa3WavePage {
    uint8_t *host;
    MemoryRegion *region;
    hwaddr offset;
    uint32_t address;
    unsigned length;
} Doa3WavePage;
typedef struct Doa3WaveMemory {
    Doa3WavePage page[DOA3_WAVE_PAGES];
    unsigned pages;
    uint32_t base;
} Doa3WaveMemory;
static uint8_t *doa3_wave_pointer(Doa3WaveMemory *memory, unsigned index)
{
    uint32_t address = memory->base + index * DOA3_WAVE_STRIDE + 4;
    unsigned page = (address / TARGET_PAGE_SIZE) - (memory->base / TARGET_PAGE_SIZE);
    g_assert(page < memory->pages);
    Doa3WavePage *lend = &memory->page[page];
    g_assert(address >= lend->address && address + 4 <= lend->address + lend->length);
    return lend->host + address - lend->address;
}
static bool doa3_wave_reserve(Doa3WaveMemory *memory, const Doa3WaveClock *clock,
                               unsigned rate)
{
    memory->pages = 0;
    memory->base = clock->base;
    if (!clock->active || clock->rate == rate) return true;
    if (clock->base & 3) return false;
    unsigned done = 0;
    while (done < DOA3_WAVE_BYTES) {
        if (memory->pages == DOA3_WAVE_PAGES) return false;
        uint32_t address = clock->base + done;
        hwaddr physical, offset;
        unsigned n = MIN(DOA3_WAVE_BYTES - done,
                         TARGET_PAGE_SIZE - (address & (TARGET_PAGE_SIZE - 1)));
        if (virt_to_phys(address, &physical)) return false;
        hwaddr length = n;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < n) return false;
        Doa3WavePage *page = &memory->page[memory->pages++];
        page->host = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        page->region = region;
        page->offset = offset;
        page->address = address;
        page->length = n;
        for (unsigned prior = 0; prior + 1 < memory->pages; prior++)
            if ((uintptr_t)page->host < (uintptr_t)memory->page[prior].host + memory->page[prior].length &&
                (uintptr_t)memory->page[prior].host < (uintptr_t)page->host + n) return false;
        done += n;
    }
    for (unsigned i = 0; i < memory->pages; i++)
        lr_dsp_ownership_callback(NULL, memory->page[i].region, memory->page[i].offset,
                                  memory->page[i].length, true);
    /* Validate the conversion before any guest write. No payload snapshot:
     * the unchanged, CPU-stopped source remains its owner until conversion. */
    for (unsigned i = 0; i < DOA3_WAVE_POINTS; i++) {
        float value;
        memcpy(&value, doa3_wave_pointer(memory, i), sizeof(value));
        if (!isfinite(value) || !isfinite(doa3_wave_velocity(value, clock->rate, rate)))
            return false;
    }
    return true;
}
static void doa3_wave_convert(Doa3WaveMemory *memory, unsigned from, unsigned to)
{
    if (!memory->pages) return;
    for (unsigned i = 0; i < DOA3_WAVE_POINTS; i++) {
        float value;
        uint8_t *target = doa3_wave_pointer(memory, i);
        memcpy(&value, target, sizeof(value));
        value = doa3_wave_velocity(value, from, to);
        memcpy(target, &value, sizeof(value));
    }
    for (unsigned i = 0; i < memory->pages; i++)
        memory_region_set_dirty(memory->page[i].region, memory->page[i].offset,
                                memory->page[i].length);
}

static bool doa3_read_ram(void *opaque, uint32_t address, void *data, unsigned size);

static bool doa3_range_add(Doa3FpsMemory *memory, uint32_t address,
                             unsigned size, bool code)
{
    for (unsigned i = 0; i < memory->count; i++)
        if (memory->address[i] == address)
            return memory->size[i] == size && memory->code[i] == code;
    if (memory->count == DOA3_FPS_RANGES) return false;
    unsigned index = memory->count++;
    memory->address[index] = address;
    memory->size[index] = size;
    memory->code[index] = code;
    return true;
}

bool xemu_doa3_apply_fps(unsigned accepted_fps, unsigned round_delay)
{
    LR_DSP_EXTERNAL_GUARD;
    static const uint32_t address[] = {
        0x2fd55c, 0x480d5e, 0x2fd558, 0x30a420, 0x48e613, 0x85ceae, 0x3393bf,
        0x3393cb, 0x3a1220, 0x3a140c, 0x8fa7e2, 0x8fa826, 0x8fa86a};
    static const unsigned size[] = {1, 1, 4, 4, 1, 1, 1, 1, 72, 12, 2, 2, 2};
    Doa3FpsMemory memory = {0};
    Doa3CameraPlan camera, restoration_camera;
    const Doa3CameraPlan *native_camera = &camera;
    Doa3WaveClock wave;
    Doa3WaveMemory wave_memory = {0};
    if ((accepted_fps != 0 && accepted_fps != 60 && accepted_fps != 90 && accepted_fps != 120) ||
        round_delay > 2) return false;
    if ((!doa3_fps_validated && !xemu_doa3_fps_supported()) || !doa3_fps_quick_guard())
        return false;
    bool wave_ok = doa3_wave_values(doa3_read_ram, NULL, &wave);
    bool ready = doa3_fps_ready_verified(doa3_guest_read, NULL);
    unsigned selected = wave_ok ? accepted_fps : 0;
    unsigned anticipated_rate = ready && (selected == 90 || selected == 120) ? selected : 60;
    bool wave_change = wave_ok &&
        ((wave.active && wave.rate != anticipated_rate) ||
         wave.interval != (wave.active ? anticipated_rate / 6 : 10));
    if (!doa3_camera_plan(doa3_guest_read, NULL, ready ? selected : 0, &camera)) return false;
    if (wave_change && ready && selected) {
        if (!doa3_camera_plan(doa3_guest_read, NULL, 0, &restoration_camera)) return false;
        native_camera = &restoration_camera;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(address); i++)
        if (!doa3_range_add(&memory, address[i], size[i], false)) return false;
    /* Reserve both immutable camera plans. A later optional wave refusal
     * must restore camera ownership too, without creating a partial plan. */
    for (unsigned plan = 0; plan < (native_camera == &camera ? 1u : 2u); plan++) {
        const Doa3CameraPlan *owner = plan ? native_camera : &camera;
        for (unsigned i = 0; i < owner->count; i++) {
            const Doa3CameraWrite *write = &owner->writes[i];
            if (!doa3_range_add(&memory, write->address, write->size, write->code)) return false;
        }
    }
    unsigned wave_ranges = memory.count;
    if (wave_change && wave.active && wave.rate != anticipated_rate &&
        !doa3_range_add(&memory, 0x87cd0c, 12, false)) return false;
    if (wave_change && wave.interval != (wave.active ? anticipated_rate / 6 : 10) &&
        !doa3_range_add(&memory, 0x1048af, 4, true)) return false;
    for (unsigned i = 0; i < memory.count; i++) {
        hwaddr physical, length = memory.size[i], offset;
        bool mapped = !virt_to_phys(memory.address[i], &physical);
        MemoryRegion *region = mapped ? address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED) : NULL;
        bool valid = mapped && memory_region_is_ram(region) && !memory_region_is_rom(region) &&
                     !memory_region_is_ram_device(region) && length >= memory.size[i];
        if (valid) {
            memory.physical[i] = physical;
            memory.region[i] = region;
            memory.offset[i] = offset;
            memory.ram[i] = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
            for (unsigned j = 0; j < i; j++)
                if (memory.size[j] && (uintptr_t)memory.ram[i] < (uintptr_t)memory.ram[j] + memory.size[j] &&
                    (uintptr_t)memory.ram[j] < (uintptr_t)memory.ram[i] + memory.size[i]) valid = false;
        }
        if (!valid) {
            if (i < wave_ranges) return false;
            wave_ok = false;
            memory.size[i] = 0;
        }
    }
    MemoryRegion *wait_region = NULL;
    hwaddr wait_offset = 0;
    if (round_delay) {
        hwaddr physical, length = 4;
        if (virt_to_phys(0x5e5a2c, &physical)) return false;
        wait_region = address_space_translate(&address_space_memory, physical, &wait_offset,
                                               &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(wait_region) || memory_region_is_rom(wait_region) ||
            memory_region_is_ram_device(wait_region) || length < 4) return false;
    }
    Doa3FishClock fish;
    if (!doa3_fish_values(doa3_guest_read, NULL, &fish)) return false;
    selected = wave_ok ? accepted_fps : 0;
    bool expected = doa3_fps_apply_verified(doa3_guest_read, doa3_fps_discard_write, NULL, selected);
    unsigned wave_rate = expected && (selected == 90 || selected == 120) ? selected : 60;
    if (wave_ok && !doa3_wave_reserve(&wave_memory, &wave, wave_rate)) wave_ok = false;
    if (wave_ok) {
        for (unsigned p = 0; p < wave_memory.pages; p++) {
            for (unsigned i = 0; i < memory.count; i++)
                if (memory.size[i] && (uintptr_t)wave_memory.page[p].host <
                        (uintptr_t)memory.ram[i] + memory.size[i] &&
                    (uintptr_t)memory.ram[i] < (uintptr_t)wave_memory.page[p].host + wave_memory.page[p].length)
                    wave_ok = false;
            if (wait_region) {
                uintptr_t wait = (uintptr_t)memory_region_get_ram_ptr(wait_region) + wait_offset;
                if ((uintptr_t)wave_memory.page[p].host < wait + 4 &&
                    wait < (uintptr_t)wave_memory.page[p].host + wave_memory.page[p].length) wave_ok = false;
            }
        }
    }
    if (!wave_ok) {
        selected = 0;
        expected = doa3_fps_apply_verified(doa3_guest_read, doa3_fps_discard_write, NULL, 0);
    }
    bool accepted = doa3_fps_apply_verified(doa3_guest_read, doa3_guest_write, &memory, selected);
    g_assert(accepted == expected);
    doa3_fish_apply(doa3_guest_write, &memory, accepted ? selected : 0, &fish);
    const Doa3CameraPlan *owner = accepted && selected ? &camera : native_camera;
    for (unsigned i = 0; i < owner->count; i++) {
        uint8_t bytes[4];
        for (unsigned b = 0; b < 4; b++) bytes[b] = owner->writes[i].value >> (8 * b);
        doa3_guest_write(&memory, owner->writes[i].address, bytes, owner->writes[i].size);
    }
    if (wave_ok) {
        doa3_wave_convert(&wave_memory, wave.rate, wave_rate);
        doa3_wave_apply_controls(doa3_guest_write, &memory, wave_rate, &wave);
    }
    if (wait_region && (accepted || round_delay == 1 || !wave_ok)) {
        uint8_t *ram = memory_region_get_ram_ptr(wait_region);
        lr_dsp_ownership_callback(NULL, wait_region, wait_offset, 4, true);
        stl_le_p(ram + wait_offset, wave_ok ? round_delay : 1);
        memory_region_set_dirty(wait_region, wait_offset, 4);
    }
    return accepted && wave_ok;
}

bool xemu_doa3_fps_ready(void)
{
    /* Polling already established identity. Use the same classifier/reads,
     * with writes discarded; no mode or guest state is changed. */
    return doa3_fps_validated && doa3_fps_quick_guard() &&
           doa3_fps_ready_verified(doa3_guest_read, NULL);
}

bool xemu_doa3_get_fmv_active(bool *active)
{
    /* Share the USA identity/lifecycle guard with the timing helper. Call
     * with the same stopped guest ownership, adjacent to guarded apply, so
     * this per-frame observation needs only one four-byte guest read. */
    *active = false;
    return doa3_fps_validated &&
           doa3_fmv_active_verified(doa3_guest_read, NULL, active);
}

bool xemu_doa3_get_round_transition(bool *active)
{
    /* Same stopped-CPU/BQL lend as the movie predicate and guarded apply.
     * Identity is cached only until reset/load/title replacement. */
    *active = false;
    return doa3_fps_validated &&
           doa3_round_transition_verified(doa3_guest_read, NULL, active);
}

/* Never dispatch MMIO when following a saved guest fiber pointer. */
static bool doa3_read_ram(void *opaque, uint32_t address, void *data, unsigned size)
{
    (void)opaque;
    hwaddr pa, len = size, offset;
    if (virt_to_phys(address, &pa) ||
        size > TARGET_PAGE_SIZE - (pa & ~TARGET_PAGE_MASK))
        return false;
    MemoryRegion *mr = address_space_translate(&address_space_memory, pa,
        &offset, &len, false, MEMTXATTRS_UNSPECIFIED);
    if (!memory_region_is_ram(mr) || memory_region_is_ram_device(mr) || len < size)
        return false;
    lr_dsp_ownership_callback(NULL, mr, offset, size, false);
    memcpy(data, (uint8_t *)memory_region_get_ram_ptr(mr) + offset, size);
    return true;
}

bool xemu_doa3_plan_round_wait(unsigned fps, unsigned *delay)
{
    *delay = 0;
    return doa3_fps_validated && doa3_round_wait(doa3_read_ram, NULL, fps, delay);
}

bool xemu_doa3_get_throw_camera(bool *active) {
  uint32_t camera;
  *active = false;
  return doa3_fps_validated &&
         doa3_throw_camera(doa3_guest_read, NULL, active, &camera);
}

/* Dynamic model pointers are untrusted until every covered guest page
 * resolves to ordinary RAM. Do not send a malformed descriptor to MMIO. */
static bool doa3_cloth_guest_read(void *opaque, uint32_t address, void *data,
                                  unsigned size)
{
    (void)opaque;
    if ((uint64_t)address + size > (UINT64_C(1) << 32)) {
        return false;
    }
    unsigned done = 0;
    while (done < size) {
        hwaddr physical;
        if (virt_to_phys(address + done, &physical)) {
            return false;
        }
        unsigned n =
            MIN(size - done, TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK));
        hwaddr length = n;
        hwaddr offset;
        MemoryRegion *region =
            address_space_translate(&address_space_memory, physical, &offset,
                                    &length, false, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || !length) {
            return false;
        }
        n = MIN(n, length);
        lr_dsp_ownership_callback(NULL, region, offset, n, false);
        memcpy((uint8_t *)data + done,
               (uint8_t *)memory_region_get_ram_ptr(region) + offset, n);
        done += n;
    }
    return true;
}

bool xemu_doa3_normalize_cloth(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated)
        return false;
    Doa3ClothPlan plan;
    if (!doa3_cloth_plan(doa3_cloth_guest_read, NULL, fps, &plan))
        return false;
    struct {
        uint8_t *ram;
        MemoryRegion *region;
        hwaddr offset;
        bool duplicate;
    } maps[DOA3_CLOTH_MAX_WRITES];
    for (unsigned i = 0; i < plan.count; i++) {
        hwaddr physical;
        hwaddr length = DOA3_CLOTH_PARAMETER_BYTES;
        hwaddr offset;
        if (virt_to_phys(plan.writes[i].address, &physical) ||
            DOA3_CLOTH_PARAMETER_BYTES >
                TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK))
            return false;
        MemoryRegion *region =
            address_space_translate(&address_space_memory, physical, &offset,
                                    &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) ||
            length < DOA3_CLOTH_PARAMETER_BYTES)
            return false;
        maps[i].region = region;
        maps[i].offset = offset;
        maps[i].ram = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        maps[i].duplicate = false;
        for (unsigned j = 0; j < i; j++) {
            if (maps[i].ram == maps[j].ram) {
                if (memcmp(plan.writes[i].bytes, plan.writes[j].bytes,
                           DOA3_CLOTH_PARAMETER_BYTES))
                    return false;
                maps[i].duplicate = true;
            } else if ((uintptr_t)maps[i].ram <
                           (uintptr_t)maps[j].ram +
                               DOA3_CLOTH_PARAMETER_BYTES &&
                       (uintptr_t)maps[j].ram <
                           (uintptr_t)maps[i].ram + DOA3_CLOTH_PARAMETER_BYTES)
                return false;
        }
    }
    for (unsigned i = 0; i < plan.count; i++)
        if (!maps[i].duplicate) {
            lr_dsp_ownership_callback(NULL, maps[i].region, maps[i].offset,
                                      DOA3_CLOTH_PARAMETER_BYTES, true);
            memcpy(maps[i].ram, plan.writes[i].bytes,
                   DOA3_CLOTH_PARAMETER_BYTES);
            memory_region_set_dirty(maps[i].region, maps[i].offset,
                                    DOA3_CLOTH_PARAMETER_BYTES);
        }
    return true;
}
