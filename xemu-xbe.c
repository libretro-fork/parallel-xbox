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
#include "qemu/main-loop.h"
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
#include "patches/doa3/xemu-doa3-fps.h"
#include "patches/doa3/xemu-doa3-hair.h"
#include "patches/doa3/xemu-doa3-reticle.h"
#include "patches/doa3/xemu-doa3-crowd.h"
#include "patches/doa3/xemu-doa3-wind.h"
#include "patches/doa3/xemu-doa3-wind-scene.h"
#include "patches/doa3/xemu-doa3-wind-wisps.h"
#include "patches/doa3/xemu-doa3-snow-ambient.h"
#include "patches/doa3/xemu-doa3-snow.h"
#include "patches/doa3/xemu-doa3-blizzard.h"
#include "patches/doa3/xemu-doa3-checkpoint.h"

enum { DOA3_FPS_RANGES = 15 + 3 * DOA3_COMMAND_SITES + DOA3_COMMAND_GATES + DOA3_COMMAND_WORDS + 2 + 2 * DOA3_COMMAND_STATE_WRITES + 2 * DOA3_CAMERA_WRITES };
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

/* Ninja Gaiden Black (USA) at 90 or 120 frames a second
 * (patches/ngb/xemu-ngb-fps.h). The caller owns the BQL and the guest's
 * processor is stopped between two slices. */
#include "patches/ngb/xemu-ngb-fps.h"

static int ngb_guest_read(void *opaque, unsigned long address, void *data,
                          unsigned size)
{
    return doa3_guest_read(opaque, (uint32_t)address, data, size);
}

static int ngb_guest_write(void *opaque, unsigned long address,
                           const void *data, unsigned size)
{
    (void)opaque;
    /* (a store like the debugger's: translated blocks of the place go) */
    return first_cpu &&
           cpu_memory_rw_debug(first_cpu, address, (void *)data, size, true) == 0;
}

bool xemu_ngb_fps_supported(void)
{
    return ngb_fps_state(ngb_guest_read, NULL) != NGB_FPS_UNKNOWN;
}

unsigned xemu_ngb_fps_adopt(unsigned desired)
{
    int current = ngb_fps_current(ngb_guest_read, NULL);
    unsigned char rate[4];

    if (!ngb_fps_rate_valid(desired)) {
        desired = 0;
    }
    if (current == (int)desired) {
        return desired;
    }
    if (first_cpu &&
        ngb_fps_state(ngb_guest_read, NULL) != NGB_FPS_UNKNOWN &&
        !ngb_fps_pc_inside((unsigned long)first_cpu->cc->get_pc(first_cpu)) &&
        ngb_fps_set(ngb_guest_read, ngb_guest_write, NULL, desired)) {
        return desired;
    }
    /* Not now: the rate the game's code is at meanwhile. */
    if (ngb_fps_state(ngb_guest_read, NULL) == NGB_FPS_PATCHED &&
        ngb_guest_read(NULL, NGB_FPS_RATE, rate, 4) &&
        ngb_fps_rate_valid(rate[0])) {
        return rate[0];
    }
    return 0;
}

static bool doa3_fps_validated;
static bool doa3_checkpoint_identity_validated;
static unsigned doa3_ambient_key = UINT_MAX;
static unsigned doa3_hair_key = UINT_MAX;
static unsigned doa3_follow_key = UINT_MAX;
static unsigned doa3_reticle_key = UINT_MAX;
static unsigned doa3_crowd_key = UINT_MAX;
static unsigned doa3_wind_key = UINT_MAX;
static unsigned doa3_wind_scene_key = UINT_MAX;
static unsigned doa3_snow_ambient_key = UINT_MAX;
static unsigned doa3_wind_wisps_key = UINT_MAX;

void xemu_doa3_fps_invalidate(void)
{
    doa3_checkpoint_identity_validated = false;
    doa3_ambient_key = UINT_MAX;
    doa3_hair_key = UINT_MAX;
    doa3_fps_validated = false;
    doa3_follow_key = UINT_MAX;
    doa3_reticle_key = UINT_MAX;
    doa3_crowd_key = UINT_MAX;
    doa3_wind_key = UINT_MAX;
    doa3_wind_scene_key = UINT_MAX;
    doa3_snow_ambient_key = UINT_MAX;
    doa3_wind_wisps_key = UINT_MAX;
}

bool xemu_doa3_fps_supported(void)
{
    doa3_fps_validated = doa3_fps_supported(doa3_guest_read, NULL);
    if (!doa3_fps_validated) doa3_checkpoint_identity_validated = false;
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
    unsigned pages, points;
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
    memory->points = clock->points;
    if (!clock->active || clock->rate == rate) return true;
    if ((clock->base & 3) ||
        (clock->points != DOA3_WAVE_POINTS && clock->points != 1305)) return false;
    unsigned bytes = clock->points * DOA3_WAVE_STRIDE;
    unsigned done = 0;
    while (done < bytes) {
        if (memory->pages == DOA3_WAVE_PAGES) return false;
        uint32_t address = clock->base + done;
        hwaddr physical, offset;
        unsigned n = MIN(bytes - done,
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
    for (unsigned i = 0; i < memory->points; i++) {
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
    for (unsigned i = 0; i < memory->points; i++) {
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
    Doa3CommandStatePlan commands, native_commands;
    Doa3CameraPlan camera, restoration_camera;
    const Doa3CameraPlan *native_camera = &camera;
    Doa3WaveClock wave;
    Doa3WaveMemory wave_memory = {0};
    if ((accepted_fps != 0 && accepted_fps != 60 && accepted_fps != 90 && accepted_fps != 120) ||
        round_delay != 0) return false;
    if ((!doa3_fps_validated && !xemu_doa3_fps_supported()) || !doa3_fps_quick_guard())
        return false;
    bool wave_ok = doa3_wave_values(doa3_read_ram, NULL, &wave);
    bool ready = doa3_fps_ready_verified(doa3_guest_read, NULL);
    unsigned selected = wave_ok ? accepted_fps : 0;
    unsigned anticipated_rate = ready && (selected == 90 || selected == 120) ? selected : 60;
    if (!doa3_command_state_plan(doa3_guest_read, NULL, anticipated_rate, &commands) ||
        !doa3_command_state_plan(doa3_guest_read, NULL, 60, &native_commands)) return false;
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
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++) {
        if (!doa3_range_add(&memory, doa3_command_sib[i], 1, true) ||
            !doa3_range_add(&memory, doa3_command_magic[i], 4, true) ||
            !doa3_range_add(&memory, doa3_command_sib[i] + 1, 1, true)) return false;
    }
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++)
        if (!doa3_range_add(&memory, doa3_command_gates[i].address, 1, true)) return false;
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
        if (!doa3_range_add(&memory, doa3_command_words[i].address,
                            doa3_command_words[i].size, true)) return false;
    if (!doa3_range_add(&memory, DOA3_COMMAND_SCALE_ADDRESS, 4, true) ||
        !doa3_range_add(&memory, DOA3_COMMAND_AGE_LIMIT_ADDRESS, 2, true)) return false;
    for (unsigned plan = 0; plan < 2; plan++) {
        const Doa3CommandStatePlan *owner = plan ? &native_commands : &commands;
        for (unsigned i = 0; i < owner->count; i++)
            if (!doa3_range_add(&memory, owner->writes[i].address, 2, false)) return false;
    }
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

        }
    }
    if (!wave_ok) {
        selected = 0;
        expected = doa3_fps_apply_verified(doa3_guest_read, doa3_fps_discard_write, NULL, 0);
    }
    bool accepted = doa3_fps_apply_verified(doa3_guest_read, doa3_guest_write, &memory, selected);
    g_assert(accepted == expected);
    if (!accepted) {
        /* A genuine PAL/special tuple can arrive while our code is retained
         * in RAM. Relinquish only a complete recognized parser marker. */
        unsigned command_rate = doa3_command_rate(doa3_guest_read, NULL);
        if (command_rate) doa3_command_apply(doa3_guest_read, doa3_guest_write, &memory, command_rate, 60);
    }
    doa3_command_state_apply(doa3_guest_write, &memory,
        accepted && selected && wave_ok ? &commands : &native_commands);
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

bool xemu_doa3_get_native_scene(bool *active)
{
    *active = false;
    return doa3_fps_validated &&
           doa3_native_scene_verified(doa3_guest_read, NULL, active);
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

/* Ordinary RAM only, split at each guest page before invoking the narrow
 * reader. No DMA/MMIO dispatch or retained borrowed guest span is allowed. */
static bool doa3_checkpoint_read(void *opaque, uint32_t address, void *data, unsigned size)
{
    if ((uint64_t)address + size > (UINT64_C(1) << 32)) return false;
    unsigned done = 0;
    while (done < size) {
        unsigned n = MIN(size - done, 4096u - ((address + done) & 4095u));
        if (!doa3_read_ram(opaque, address + done, (uint8_t *)data + done, n)) return false;
        done += n;
    }
    return true;
}
static bool doa3_checkpoint_sources(void)
{
    return doa3_fps_supported(doa3_checkpoint_read, NULL) &&
           doa3_hair_supported(doa3_checkpoint_read, NULL) &&
           doa3_reticle_supported(doa3_checkpoint_read, NULL) &&
           doa3_crowd_supported(doa3_checkpoint_read, NULL) &&
           doa3_wind_supported(doa3_checkpoint_read, NULL) &&
           doa3_wind_scene_supported(doa3_checkpoint_read, NULL) &&
           doa3_snow_supported(doa3_checkpoint_read, NULL) &&
           doa3_snowfall_supported(doa3_checkpoint_read, NULL) &&
           doa3_blizzard_supported(doa3_checkpoint_read, NULL) &&
           doa3_snowterrain_supported(doa3_checkpoint_read, NULL) &&
           doa3_wind_wisps_supported(doa3_checkpoint_read, NULL) &&
           doa3_checkpoint_immutable(doa3_checkpoint_read, NULL);
}
bool xemu_doa3_checkpoint_valid(void)
{
    if (!bql_locked()) return false;
    CPUState *cs = qemu_get_cpu(0);
    if (!cs) return false;
    cpu_synchronize_state(cs);
    CPUX86State *env = cpu_env(cs);
    Doa3CheckpointCpu state = {
        .pc = env->eip, .esp = env->regs[R_ESP],
        .cs_base = env->segs[R_CS].base, .cs_limit = env->segs[R_CS].limit,
        .fs_base = env->segs[R_FS].base, .fs_limit = env->segs[R_FS].limit,
        .cr0 = env->cr[0], .cr3 = env->cr[3], .cr4 = env->cr[4],
        .cpl = env->hflags & HF_CPL_MASK,
    };
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_checkpoint_context(doa3_checkpoint_read, NULL, &state)) return false;
    if (!doa3_checkpoint_identity_validated) {
        if (!doa3_checkpoint_sources()) return false;
        doa3_checkpoint_identity_validated = true;
    }
    /* Recheck the live ownership seam after the bounded code validation. */
    return doa3_checkpoint_context(doa3_checkpoint_read, NULL, &state);
}

bool xemu_doa3_plan_round_wait(unsigned fps, unsigned *delay)
{
    *delay = 0;
    return doa3_fps_validated && doa3_round_wait(doa3_read_ram, NULL, fps, delay);
}

bool xemu_doa3_get_timed_camera(bool *active)
{
    uint32_t camera;
    *active = false;
    return doa3_fps_validated &&
           doa3_timed_camera(doa3_guest_read, NULL, active, &camera);
}

bool xemu_doa3_set_follow_rate(unsigned fps)
{
    if (fps && fps != 60 && fps != 90 && fps != 120)
        return false;
    unsigned key = fps == 90 || fps == 120;
    if (!doa3_fps_validated)
        return !key;
    if (doa3_follow_key == key)
        return true;
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_follow_supported(doa3_read_ram, NULL))
        return false;
    Doa3FpsMemory memory = {0};
    enum { helpers = ARRAY_SIZE(doa3_follow_helpers),
           sites = helpers + ARRAY_SIZE(doa3_follow_callers) };
    static_assert((unsigned)sites <= DOA3_FPS_RANGES, "bounded follow code-store owner");
    const uint8_t *replacement[sites];
    uint8_t caller_bytes[ARRAY_SIZE(doa3_follow_callers)][4];
    for (unsigned i = 0; i < sites; i++) {
        bool helper = i < helpers;
        if (helper && !key)
            continue;
        unsigned caller = helper ? 0 : i - helpers;
        uint32_t address = helper ? doa3_follow_helpers[i].address : doa3_follow_callers[caller].address;
        unsigned size = helper ? 15 : 4;
        const uint8_t *target;
        if (helper) {
            target = doa3_follow_helpers[i].bytes;
        } else {
            uint32_t value = key ? doa3_follow_callers[caller].patched : doa3_follow_callers[caller].original;
            for (unsigned b = 0; b < 4; b++)
                caller_bytes[caller][b] = value >> (8 * b);
            target = caller_bytes[caller];
        }
        uint8_t current[15];
        if (!doa3_read_ram(NULL, address, current, size))
            return false;
        if (!memcmp(current, target, size))
            continue;
        hwaddr physical, offset, length = size;
        if (virt_to_phys(address, &physical))
            return false;
        MemoryRegion *region = address_space_translate(&address_space_memory, physical,
            &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < size)
            return false;
        uint8_t *ram = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        unsigned n = memory.count;
        for (unsigned j = 0; j < n; j++)
            if ((uintptr_t)ram < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)ram + size)
                return false;
        memory.address[n] = address;
        memory.physical[n] = physical;
        memory.region[n] = region;
        memory.offset[n] = offset;
        memory.ram[n] = ram;
        memory.size[n] = size;
        memory.code[n] = true;
        replacement[n] = target;
        memory.count++;
    }
    for (unsigned i = 0; i < memory.count; i++)
        doa3_guest_write(&memory, memory.address[i], replacement[i], memory.size[i]);
    doa3_follow_key = key;
    return true;
}

bool xemu_doa3_set_select_rate(unsigned fps)
{
    if (!doa3_fps_validated)
        return fps == 0 || fps == 60;
    LR_DSP_EXTERNAL_GUARD;
    Doa3SelectPlan plan;
    if (!doa3_select_plan(doa3_read_ram, NULL, fps, &plan))
        return false;
    if (!plan.count)
        return true;
    if (!doa3_select_supported(doa3_read_ram, NULL))
        return false;
    static_assert((unsigned)DOA3_BLEND_WRITES <= DOA3_FPS_RANGES, "bounded blend code-store owner");
    Doa3FpsMemory memory = {0};
    for (unsigned i = 0; i < plan.count; i++) {
        hwaddr physical, offset, length = plan.size[i];
        if (virt_to_phys(plan.address[i], &physical))
            return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < plan.size[i])
            return false;
        uint8_t *ram = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        for (unsigned j = 0; j < i; j++) {
            if ((uintptr_t)ram < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)ram + plan.size[i])
                return false;
        }
        memory.address[i] = plan.address[i];
        memory.physical[i] = physical;
        memory.region[i] = region;
        memory.offset[i] = offset;
        memory.ram[i] = ram;
        memory.size[i] = plan.size[i];
        memory.code[i] = true;
        memory.count++;
    }
    for (unsigned i = 0; i < plan.count; i++)
        doa3_guest_write(&memory, plan.address[i], plan.bytes[i], plan.size[i]);
    return true;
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
        const uint8_t *from =
            (const uint8_t *)memory_region_get_ram_ptr(region) + offset;
        uint8_t *to = (uint8_t *)data + done;
        /* Nearly every read is 4 to 16 bytes, 5,000 a frame: two moves
         * that overlap, where the inline memcpy() was a REP MOVS. */
        if (n >= 8 && n <= 16) {
            uint64_t low, high;
            memcpy(&low, from, 8);
            memcpy(&high, from + n - 8, 8);
            memcpy(to, &low, 8);
            memcpy(to + n - 8, &high, 8);
        } else if (n >= 4 && n < 8) {
            uint32_t low, high;
            memcpy(&low, from, 4);
            memcpy(&high, from + n - 4, 4);
            memcpy(to, &low, 4);
            memcpy(to + n - 4, &high, 4);
        } else {
            memcpy(to, from, n);
        }
        done += n;
    }
    return true;
}

bool xemu_doa3_normalize_snow(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated) return false;
    Doa3WaveClock clock;
    if (!doa3_snow_values(doa3_read_ram, NULL, &clock)) return false;
    unsigned target = fps == 90 || fps == 120 ? fps : 60;
    if (!clock.active || clock.rate == target) return true;
    /* A rejected ambient code owner must not strand a recognized modal
     * grid in high-rate velocity units. Native restoration needs the same
     * bounded grid/header/coefficient provenance and mapped-page checks,
     * while admitting a changed ambient source that caused the refusal. */
    if (target != 60 && !doa3_snow_supported(doa3_read_ram, NULL)) return false;
    hwaddr physical, length = 12, offset;
    if (virt_to_phys(0x871104, &physical) ||
        12 > TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)) return false;
    MemoryRegion *region = address_space_translate(&address_space_memory,
        physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
    if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
        memory_region_is_ram_device(region) || length < 12) return false;
    uint8_t *parameters = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
    Doa3WaveMemory memory = {0};
    if (!doa3_wave_reserve(&memory, &clock, target)) return false;
    for (unsigned i = 0; i < memory.pages; i++)
        if ((uintptr_t)parameters < (uintptr_t)memory.page[i].host + memory.page[i].length &&
            (uintptr_t)memory.page[i].host < (uintptr_t)parameters + 12) return false;
    /* The contour is retained. Only displacement-per-turn velocities and
     * the same solver's owned spring/damping triple change domains. */
    doa3_wave_convert(&memory, clock.rate, target);
    uint8_t bytes[12];
    for (unsigned i = 0; i < 3; i++)
        for (unsigned b = 0; b < 4; b++)
            bytes[4 * i + b] = doa3_wave_coefficients[(target - 60) / 30][i] >> (8 * b);
    lr_dsp_ownership_callback(NULL, region, offset, 12, true);
    memcpy(parameters, bytes, 12);
    memory_region_set_dirty(region, offset, 12);
    return true;
}

bool xemu_doa3_normalize_reticles(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated) return false;
    uint8_t area, stage;
    if (!doa3_read_ram(NULL, 0x48e611, &area, 1) || area > 1 ||
        !doa3_read_ram(NULL, 0x484d74 + area, &stage, 1)) return false;
    unsigned target = stage == 0x37 && (fps == 90 || fps == 120) ? fps : 60;
    if (target == doa3_reticle_key) return true;
    Doa3ReticlePlan plan;
    if (!doa3_reticle_supported(doa3_read_ram, NULL) ||
        !doa3_reticle_plan(doa3_read_ram, NULL, target, &plan)) return false;
    Doa3FpsMemory memory = {0};
    for (unsigned i = 0; i < plan.count; i++) {
        const Doa3ReticleWrite *write = &plan.writes[i];
        if (!doa3_range_add(&memory, write->address, write->size, write->code)) return false;
    }
    for (unsigned i = 0; i < memory.count; i++) {
        hwaddr physical, length = memory.size[i], offset;
        if (virt_to_phys(memory.address[i], &physical) ||
            memory.size[i] > TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)) return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < memory.size[i]) return false;
        memory.physical[i] = physical;
        memory.region[i] = region;
        memory.offset[i] = offset;
        memory.ram[i] = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        for (unsigned j = 0; j < i; j++)
            if ((uintptr_t)memory.ram[i] < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)memory.ram[i] + memory.size[i]) return false;
    }
    for (unsigned i = 0; i < plan.count; i++) {
        uint8_t bytes[4];
        const Doa3ReticleWrite *write = &plan.writes[i];
        for (unsigned b = 0; b < write->size; b++) bytes[b] = write->value >> (8 * b);
        doa3_guest_write(&memory, write->address, bytes, write->size);
    }
    doa3_reticle_key = target;
    return true;
}

bool xemu_doa3_normalize_crowd(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated) return false;
    uint8_t area, stage, step[4];
    if (!doa3_read_ram(NULL, 0x48e611, &area, 1) || area > 1 ||
        !doa3_read_ram(NULL, 0x484d74 + area, &stage, 1) ||
        !doa3_read_ram(NULL, 0x2fd558, step, 4)) return false;
    unsigned target = stage == 0x41 && doa3_fps_u32(step) != 0x3e99999a && (fps == 90 || fps == 120) ? fps : 60;
    if (target == doa3_crowd_key) return true;
    Doa3CrowdPlan plan;
    if (!doa3_crowd_supported(doa3_read_ram, NULL) ||
        !doa3_crowd_plan(doa3_read_ram, NULL, target, &plan)) return false;
    Doa3FpsMemory memory = {0};
    for (unsigned i = 0; i < plan.count; i++) {
        uint32_t address = plan.writes[i].address;
        unsigned size = plan.writes[i].size;
        if (!doa3_range_add(&memory, address, size, true)) return false;
    }
    for (unsigned i = 0; i < memory.count; i++) {
        hwaddr physical, length = memory.size[i], offset;
        if (virt_to_phys(memory.address[i], &physical) ||
            memory.size[i] > TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)) return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < memory.size[i]) return false;
        memory.physical[i] = physical;
        memory.region[i] = region;
        memory.offset[i] = offset;
        memory.ram[i] = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        for (unsigned j = 0; j < i; j++)
            if ((uintptr_t)memory.ram[i] < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)memory.ram[i] + memory.size[i]) return false;
    }
    for (unsigned i = 0; i < plan.count; i++) {
        uint8_t bytes[4];
        uint32_t address = plan.writes[i].address;
        unsigned size = plan.writes[i].size;
        for (unsigned b = 0; b < size; b++) bytes[b] = plan.writes[i].value >> (8 * b);
        doa3_guest_write(&memory, address, bytes, size);
    }
    doa3_crowd_key = target;
    return true;
}

bool xemu_doa3_normalize_wind(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated) return false;
    uint8_t area, stage, step[4];
    if (!doa3_read_ram(NULL, 0x48e611, &area, 1) || area > 1 ||
        !doa3_read_ram(NULL, 0x484d74 + area, &stage, 1) ||
        !doa3_read_ram(NULL, 0x2fd558, step, 4)) return false;
    unsigned target = doa3_wind_device(doa3_read_ram, NULL) &&
                      doa3_fps_u32(step) != 0x3e99999a && (fps == 90 || fps == 120) ? fps : 60;
    if (target == doa3_wind_key) return true;
    Doa3WindPlan plan;
    if (!doa3_wind_supported(doa3_read_ram, NULL) ||
        !doa3_wind_plan(doa3_read_ram, NULL, target, &plan)) return false;
    Doa3FpsMemory memory = {0};
    for (unsigned i = 0; i < plan.count; i++) {
        uint32_t address = plan.writes[i].address;
        unsigned size = plan.writes[i].size;
        if (!doa3_range_add(&memory, address, size, plan.writes[i].code)) return false;
    }
    for (unsigned i = 0; i < memory.count; i++) {
        hwaddr physical, length = memory.size[i], offset;
        if (virt_to_phys(memory.address[i], &physical) ||
            memory.size[i] > TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)) return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < memory.size[i]) return false;
        memory.physical[i] = physical;
        memory.region[i] = region;
        memory.offset[i] = offset;
        memory.ram[i] = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        for (unsigned j = 0; j < i; j++)
            if ((uintptr_t)memory.ram[i] < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)memory.ram[i] + memory.size[i]) return false;
    }
    for (unsigned i = 0; i < plan.count; i++) {
        doa3_guest_write(&memory, plan.writes[i].address,
                         plan.writes[i].bytes, plan.writes[i].size);
    }
    doa3_wind_key = target;
    return true;
}

bool xemu_doa3_normalize_wind_scene(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated) return false;
    bool enable;
    if (!doa3_wind_scene_target(doa3_read_ram, NULL, fps, &enable)) return false;
    unsigned target = enable;
    if (target == doa3_wind_scene_key) return true;
    Doa3WindScenePlan plan;
    if (!doa3_wind_scene_supported(doa3_read_ram, NULL) ||
        !doa3_wind_scene_plan(doa3_read_ram, NULL, fps, &plan)) return false;
    Doa3FpsMemory memory = {0};
    for (unsigned i = 0; i < plan.count; i++) {
        uint32_t address = plan.writes[i].address;
        unsigned size = plan.writes[i].size;
        if (!doa3_range_add(&memory, address, size, true)) return false;
    }
    for (unsigned i = 0; i < memory.count; i++) {
        hwaddr physical, length = memory.size[i], offset;
        if (virt_to_phys(memory.address[i], &physical) ||
            memory.size[i] > TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)) return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < memory.size[i]) return false;
        memory.physical[i] = physical;
        memory.region[i] = region;
        memory.offset[i] = offset;
        memory.ram[i] = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        for (unsigned j = 0; j < i; j++)
            if ((uintptr_t)memory.ram[i] < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)memory.ram[i] + memory.size[i]) return false;
    }
    for (unsigned i = 0; i < plan.count; i++) {
        doa3_guest_write(&memory, plan.writes[i].address,
                         plan.writes[i].bytes, plan.writes[i].size);
    }
    doa3_wind_scene_key = target;
    return true;
}

bool xemu_doa3_normalize_snow_ambient(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated) return false;
    unsigned target;
    if (!doa3_snow_ambient_target(doa3_read_ram, NULL, fps, &target)) return false;
    if (target == doa3_snow_ambient_key) return true;
    Doa3SnowAmbientPlan plan;
    if (!doa3_snow_supported(doa3_read_ram, NULL) ||
        !doa3_snow_ambient_plan(doa3_read_ram, NULL, fps, &plan)) return false;
    Doa3FpsMemory memory = {0};
    for (unsigned i = 0; i < plan.count; i++) {
        uint32_t address = plan.writes[i].address;
        unsigned size = plan.writes[i].size;
        if (!doa3_range_add(&memory, address, size, true)) return false;
    }
    for (unsigned i = 0; i < memory.count; i++) {
        hwaddr physical, length = memory.size[i], offset;
        if (virt_to_phys(memory.address[i], &physical) ||
            memory.size[i] > TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)) return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < memory.size[i]) return false;
        memory.physical[i] = physical;
        memory.region[i] = region;
        memory.offset[i] = offset;
        memory.ram[i] = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        for (unsigned j = 0; j < i; j++)
            if ((uintptr_t)memory.ram[i] < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)memory.ram[i] + memory.size[i]) return false;
    }
    for (unsigned i = 0; i < plan.count; i++) {
        doa3_guest_write(&memory, plan.writes[i].address,
                         plan.writes[i].bytes, plan.writes[i].size);
    }
    doa3_snow_ambient_key = target;
    return true;
}

bool xemu_doa3_normalize_wind_wisps(unsigned fps)
{
    LR_DSP_EXTERNAL_GUARD;
    if (!doa3_fps_validated) return false;
    unsigned target;
    if (!doa3_wind_wisps_target(doa3_read_ram, NULL, fps, &target)) return false;
    if (target == doa3_wind_wisps_key) return true;
    Doa3WindWispsPlan plan;
    if (!doa3_wind_wisps_supported(doa3_read_ram, NULL) ||
        !doa3_wind_wisps_plan(doa3_read_ram, NULL, fps, &plan)) return false;
    Doa3FpsMemory memory = {0};
    for (unsigned i = 0; i < plan.count; i++) {
        uint32_t address = plan.writes[i].address;
        unsigned size = plan.writes[i].size;
        if (!doa3_range_add(&memory, address, size, true)) return false;
    }
    for (unsigned i = 0; i < memory.count; i++) {
        hwaddr physical, length = memory.size[i], offset;
        if (virt_to_phys(memory.address[i], &physical) ||
            memory.size[i] > TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)) return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < memory.size[i]) return false;
        memory.physical[i] = physical;
        memory.region[i] = region;
        memory.offset[i] = offset;
        memory.ram[i] = (uint8_t *)memory_region_get_ram_ptr(region) + offset;
        for (unsigned j = 0; j < i; j++)
            if ((uintptr_t)memory.ram[i] < (uintptr_t)memory.ram[j] + memory.size[j] &&
                (uintptr_t)memory.ram[j] < (uintptr_t)memory.ram[i] + memory.size[i]) return false;
    }
    for (unsigned i = 0; i < plan.count; i++) {
        doa3_guest_write(&memory, plan.writes[i].address,
                         plan.writes[i].bytes, plan.writes[i].size);
    }
    doa3_wind_wisps_key = target;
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

/* Called with the guest stopped. Helpers may be on a preempted guest stack;
 * once installed they remain valid until the guest image is replaced. OFF
 * restores every caller. Reconstruct the cache from RAM after a state load. */
void xemu_doa3_set_ambient_rate(unsigned fps)
{
    if (!doa3_fps_validated || ((!fps || fps == 60) && !doa3_ambient_key))
        return;
    LR_DSP_EXTERNAL_GUARD;
    uint8_t area, stage = 0;
    unsigned mode = fps == 90 ? 1 : fps == 120 ? 2 : 0;
    if (mode && (!doa3_read_ram(NULL, 0x48e611, &area, 1) || area > 1 ||
                 !doa3_read_ram(NULL, 0x484d74 + area, &stage, 1)))
        stage = 0;
    unsigned fish = stage == 0x48 ? mode : 0;
    unsigned leaf = stage == 0x3a ? mode : 0;
    unsigned key = fish | (leaf << 2);
    if (key == doa3_ambient_key || !doa3_ambient_supported(doa3_read_ram, NULL))
        return;

    enum { helper_count = ARRAY_SIZE(doa3_ambient_helpers),
           site_count = helper_count + ARRAY_SIZE(doa3_ambient_callers) };
    Doa3FpsMemory memory = {0};
    const uint8_t *replacement[site_count];
    for (unsigned i = 0; i < site_count; i++) {
        bool helper = i < helper_count;
        const Doa3AmbientSite *site = helper ? &doa3_ambient_helpers[i] :
                                               &doa3_ambient_callers[i - helper_count];
        unsigned selected = site->fish ? fish : leaf;
        if (helper && (!selected || (!site->fish && selected != 1)))
            continue;
        const uint8_t *target = site->bytes[helper ? 0 : selected];
        uint8_t current[15];
        if (!doa3_read_ram(NULL, site->address, current, site->size))
            return;
        if (!memcmp(current, target, site->size))
            continue;

        hwaddr pa, offset, length = site->size;
        if (virt_to_phys(site->address, &pa))
            return;
        MemoryRegion *mr = address_space_translate(&address_space_memory, pa,
            &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(mr) || memory_region_is_rom(mr) ||
            memory_region_is_ram_device(mr) || length < site->size)
            return;
        unsigned n = memory.count;
        for (unsigned j = 0; j < n; j++) {
            if (mr == memory.region[j] && offset < memory.offset[j] + memory.size[j] &&
                memory.offset[j] < offset + site->size)
                return;
        }
        memory.address[n] = site->address;
        memory.physical[n] = pa;
        memory.region[n] = mr;
        memory.offset[n] = offset;
        memory.size[n] = site->size;
        memory.code[n] = true;
        replacement[n] = target;
        memory.count++;
    }
    for (unsigned i = 0; i < memory.count; i++)
        doa3_guest_write(&memory, memory.address[i], replacement[i], memory.size[i]);
    doa3_ambient_key = key;
}

bool xemu_doa3_set_hair_rate(unsigned fps)
{
    if (!doa3_fps_validated) return false;
    LR_DSP_EXTERNAL_GUARD;
    uint8_t bytes[4];
    unsigned enabled = fps == 90 || fps == 120;
    if (enabled && (!doa3_read_ram(NULL, 0x1c3390, bytes, 4) ||
                    doa3_fps_u32(bytes) != 0x1c0800))
        enabled = 0;
    if (enabled == doa3_hair_key) return !fps || fps == 60 || enabled;
    if (!doa3_hair_supported(doa3_read_ram, NULL)) return false;
    enum { helpers = ARRAY_SIZE(doa3_hair_helpers), sites = helpers + 1 };
    Doa3FpsMemory memory = {0};
    const uint8_t *replacement[sites];
    for (unsigned i = 0; i < sites; i++) {
        bool helper = i < helpers;
        if (helper && !enabled) continue;
        uint32_t address = helper ? doa3_hair_helpers[i].address : 0x42595;
        unsigned size = helper ? doa3_hair_helpers[i].size : 6;
        const uint8_t *target = helper ? doa3_hair_helpers[i].bytes :
                                        doa3_hair_caller[enabled];
        uint8_t current[15];
        if (!doa3_read_ram(NULL, address, current, size)) return false;
        if (!memcmp(current, target, size)) continue;
        hwaddr physical, offset, length = size;
        if (virt_to_phys(address, &physical)) return false;
        MemoryRegion *region = address_space_translate(&address_space_memory,
            physical, &offset, &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(region) || memory_region_is_rom(region) ||
            memory_region_is_ram_device(region) || length < size)
            return false;
        unsigned index = memory.count;
        for (unsigned j = 0; j < index; j++)
            if (region == memory.region[j] && offset < memory.offset[j] + memory.size[j] &&
                memory.offset[j] < offset + size)
                return false;
        memory.address[index] = address;
        memory.physical[index] = physical;
        memory.region[index] = region;
        memory.offset[index] = offset;
        memory.size[index] = size;
        memory.code[index] = true;
        replacement[index] = target;
        memory.count++;
    }
    for (unsigned i = 0; i < memory.count; i++)
        doa3_guest_write(&memory, memory.address[i], replacement[i], memory.size[i]);
    doa3_hair_key = enabled;
    return !fps || fps == 60 || enabled;
}

#include "patches/doa3/xemu-doa3-adoption.inc"
