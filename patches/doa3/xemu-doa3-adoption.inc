/* Every byte map and wave lend is scoped to this CPU-stopped call. Byte
 * recipes are compacted into physical spans before mutation, so code stores
 * retain the ordinary RAM/TB invalidation path without one store per byte. */
#include "xemu-doa3-adoption.h"
/* Track bounded ordinary-RAM read pages as well as writable intents. An
 * unchanged owner still must not alias a converted grid through another VA.
 * These are page identities, never a payload snapshot or a retained lend. */
/* Optional fixture-only work counts; the release expansion does nothing. */
#ifndef DOA3_ADOPTION_LOOKUP_WORK
#define DOA3_ADOPTION_LOOKUP_WORK(last) ((void)0)
#endif
enum { DOA3_ADOPTION_READ_PAGES = 512, DOA3_ADOPTION_READ_SLOTS = 1024 };
typedef struct Doa3AdoptionReadContext {
    unsigned count, last;
    bool failed;
    struct {
        uint32_t guest;
        uint8_t *host;
        MemoryRegion *region;
        hwaddr offset;
    } pages[DOA3_ADOPTION_READ_PAGES];
    /* Where each record is, by its guest page and by its host page: a
     * record's index plus one, zero for none (open addressing, at most half
     * full). They find a record; the records above are still what is
     * compared. A probe sees some 350 pages 5,000 times: walking the
     * records for each was 50 comparisons a read. */
    uint16_t by_guest[DOA3_ADOPTION_READ_SLOTS];
    uint16_t by_host[DOA3_ADOPTION_READ_SLOTS];
} Doa3AdoptionReadContext;
static unsigned doa3_adoption_slot(uint64_t page)
{
    return (unsigned)((page * UINT64_C(0x9E3779B97F4A7C15)) >> 54) &
           (DOA3_ADOPTION_READ_SLOTS - 1);
}
/* An earlier record whose host page overlaps this one: it starts in this
 * 4K frame of the host's addresses or in one next to it. */
static bool doa3_adoption_host_seen(const Doa3AdoptionReadContext *r,
                                    const uint8_t *host)
{
    uint64_t frame = (uintptr_t)host / TARGET_PAGE_SIZE;
    int side;
    for (side = -1; side <= 1; side++) {
        unsigned at = doa3_adoption_slot(frame + (uint64_t)side);
        for (; r->by_host[at]; at = (at + 1) & (DOA3_ADOPTION_READ_SLOTS - 1)) {
            const uint8_t *other = r->pages[r->by_host[at] - 1].host;
            if ((uintptr_t)host < (uintptr_t)other + TARGET_PAGE_SIZE &&
                (uintptr_t)other < (uintptr_t)host + TARGET_PAGE_SIZE)
                return true;
        }
    }
    return false;
}
static bool doa3_adoption_read_refuse(Doa3AdoptionReadContext *r)
{
    r->failed = true;
    return false;
}
static void doa3_adoption_copy(uint8_t *to, const uint8_t *from, unsigned n)
{
    /* Nearly every read is 4 to 16 bytes: two moves that overlap, where an
     * inline memcpy() of any size is a REP MOVS. */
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
}
/* A page is translated and checked once in a pass: the CPU is stopped for all
 * of it and nothing it writes is a page table. The bytes are read, and their owner told, at every read. */
static bool doa3_adoption_guest_read(void *opaque, uint32_t address, void *data,
                                     unsigned size)
{
    Doa3AdoptionReadContext *r = opaque;
    if (r->failed)
        return doa3_adoption_read_refuse(r);
    if ((uint64_t)address + size > (UINT64_C(1) << 32))
        return doa3_adoption_read_refuse(r);
    for (unsigned done = 0; done < size;) {
        uint32_t guest = (address + done) & (uint32_t)TARGET_PAGE_MASK;
        unsigned n = MIN(size - done, TARGET_PAGE_SIZE - ((address + done) &
                                                          ~TARGET_PAGE_MASK));
        unsigned i = r->count;
        if (r->last < r->count) {
            DOA3_ADOPTION_LOOKUP_WORK(true);
            if (r->pages[r->last].guest == guest)
                i = r->last;
        }
        unsigned at = doa3_adoption_slot(guest / TARGET_PAGE_SIZE);
        if (i == r->count)
            for (; r->by_guest[at]; at = (at + 1) & (DOA3_ADOPTION_READ_SLOTS - 1)) {
                DOA3_ADOPTION_LOOKUP_WORK(false);
                if (r->pages[r->by_guest[at] - 1].guest == guest) {
                    i = r->by_guest[at] - 1;
                    break;
                }
            }
        if (i == r->count) {
            if (r->count == DOA3_ADOPTION_READ_PAGES)
                return doa3_adoption_read_refuse(r);
            hwaddr physical, offset, length = TARGET_PAGE_SIZE;
            if (virt_to_phys(guest, &physical))
                return doa3_adoption_read_refuse(r);
            MemoryRegion *mr = address_space_translate(
                &address_space_memory, physical, &offset, &length, false,
                MEMTXATTRS_UNSPECIFIED);
            if (!memory_region_is_ram(mr) || memory_region_is_rom(mr) ||
                memory_region_is_ram_device(mr) || length < TARGET_PAGE_SIZE)
                return doa3_adoption_read_refuse(r);
            uint8_t *host = (uint8_t *)memory_region_get_ram_ptr(mr) + offset;
            if (doa3_adoption_host_seen(r, host))
                return doa3_adoption_read_refuse(r);
            r->pages[r->count].guest = guest;
            r->pages[r->count].region = mr;
            r->pages[r->count].offset = offset;
            r->pages[r->count++].host = host;
            /* (at is the empty slot the search for this page ended on) */
            r->by_guest[at] = r->count;
            at = doa3_adoption_slot((uintptr_t)host / TARGET_PAGE_SIZE);
            while (r->by_host[at])
                at = (at + 1) & (DOA3_ADOPTION_READ_SLOTS - 1);
            r->by_host[at] = r->count;
        }
        unsigned in = (address + done) & ~TARGET_PAGE_MASK;
        r->last = i;
        lr_dsp_ownership_callback(NULL, r->pages[i].region,
                                  r->pages[i].offset + in, n, false);
        doa3_adoption_copy((uint8_t *)data + done, r->pages[i].host + in, n);
        done += n;
    }
    return true;
}
typedef struct Doa3AdoptionMap {
    uint8_t *ram;
    MemoryRegion *region;
    hwaddr physical, offset;
    unsigned first, size;
} Doa3AdoptionMap;
static void doa3_adoption_sort(Doa3AdoptionPlan *p)
{
    for (unsigned i = 1; i < p->count; i++) {
        Doa3AdoptionByte b = p->bytes[i];
        unsigned j = i;
        while (j && p->bytes[j - 1].address > b.address) {
            p->bytes[j] = p->bytes[j - 1];
            j--;
        }
        p->bytes[j] = b;
    }
}
static bool doa3_adoption_overlap(const uint8_t *a, unsigned an,
                                  const uint8_t *b, unsigned bn)
{
    return (uintptr_t)a < (uintptr_t)b + bn && (uintptr_t)b < (uintptr_t)a + an;
}
static bool doa3_adoption_maps(Doa3AdoptionPlan *p, Doa3AdoptionMap *maps,
                               unsigned *count)
{
    *count = 0;
    doa3_adoption_sort(p);
    for (unsigned first = 0; first < p->count;) {
        unsigned n = 1;
        while (first + n < p->count && n < 128 &&
               p->bytes[first + n].address == p->bytes[first].address + n &&
               p->bytes[first + n].code == p->bytes[first].code &&
               (p->bytes[first].address & TARGET_PAGE_MASK) ==
                   (p->bytes[first + n].address & TARGET_PAGE_MASK))
            n++;
        hwaddr physical, offset, length = n;
        if (virt_to_phys(p->bytes[first].address, &physical))
            return false;
        MemoryRegion *mr =
            address_space_translate(&address_space_memory, physical, &offset,
                                    &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(mr) || memory_region_is_rom(mr) ||
            memory_region_is_ram_device(mr) || length < n)
            return false;
        Doa3AdoptionMap *m = &maps[(*count)++];
        *m = (Doa3AdoptionMap){ (uint8_t *)memory_region_get_ram_ptr(mr) +
                                    offset,
                                mr,
                                physical,
                                offset,
                                first,
                                n };
        for (unsigned i = 0; i + 1 < *count; i++)
            if (doa3_adoption_overlap(m->ram, n, maps[i].ram, maps[i].size))
                return false;
        first += n;
    }
    return true;
}
/* Reserve without publishing write ownership. Every rejection precedes the
 * first data store, dirty mark, TB invalidation, or owner-key publication. */
static bool doa3_adoption_wave(Doa3WaveMemory *m, const Doa3WaveClock *clock,
                               unsigned rate)
{
    memset(m, 0, sizeof(*m));
    m->base = clock->base;
    m->points = clock->points;
    if (!clock->active || clock->rate == rate)
        return true;
    if ((clock->base & 3) || (clock->points != DOA3_WAVE_POINTS &&
                              clock->points != DOA3_SNOW_POINTS))
        return false;
    unsigned bytes = clock->points * DOA3_WAVE_STRIDE;
    for (unsigned done = 0; done < bytes;) {
        if (m->pages == DOA3_WAVE_PAGES)
            return false;
        uint32_t address = clock->base + done;
        unsigned n =
            MIN(bytes - done, TARGET_PAGE_SIZE - (address & ~TARGET_PAGE_MASK));
        hwaddr physical, offset, length = n;
        if (virt_to_phys(address, &physical))
            return false;
        MemoryRegion *mr =
            address_space_translate(&address_space_memory, physical, &offset,
                                    &length, true, MEMTXATTRS_UNSPECIFIED);
        if (!memory_region_is_ram(mr) || memory_region_is_rom(mr) ||
            memory_region_is_ram_device(mr) || length < n)
            return false;
        Doa3WavePage *page = &m->page[m->pages++];
        *page =
            (Doa3WavePage){ (uint8_t *)memory_region_get_ram_ptr(mr) + offset,
                            mr, offset, address, n };
        for (unsigned i = 0; i + 1 < m->pages; i++)
            if (doa3_adoption_overlap(page->host, n, m->page[i].host,
                                      m->page[i].length))
                return false;
        done += n;
    }
    for (unsigned i = 0; i < m->points; i++) {
        float value;
        memcpy(&value, doa3_wave_pointer(m, i), 4);
        if (!isfinite(value) ||
            !isfinite(doa3_wave_velocity(value, clock->rate, rate)))
            return false;
    }
    return true;
}
static bool doa3_adoption_dirty(const Doa3AdoptionPlan *p)
{
    return p->changed || (p->water.active && p->water.rate != p->rate) ||
           (p->snow.active && p->snow.rate != p->rate);
}
/* A new cross-owner CALL form must validate against the complete proposed
 * code/data image, before any map reservation or guest store. Clean cached
 * probes retain their existing inexpensive path. */
static bool doa3_adoption_proposed_sources(Doa3AdoptionPlan *p)
{
    p->full_overlay = true;
    bool valid = doa3_adoption_sources(doa3_adoption_read, p);
    p->full_overlay = false;
    return valid && !p->failed;
}
XemuDoa3AdoptionStatus xemu_doa3_probe_adoption(unsigned fps,
                                                unsigned *effective_fps)
{
    LR_DSP_EXTERNAL_GUARD;
    Doa3AdoptionPlan p;
    Doa3AdoptionReadContext reads = { 0 };
    if (!effective_fps ||
        !doa3_adoption_prepare(doa3_adoption_guest_read, &reads, fps, &p))
        return XEMU_DOA3_ADOPTION_REFUSED;
    bool dirty = doa3_adoption_dirty(&p);
    if ((dirty || !doa3_fps_validated) &&
        (!doa3_adoption_sources(doa3_adoption_guest_read, &reads) ||
         (dirty && !doa3_adoption_proposed_sources(&p))))
        return XEMU_DOA3_ADOPTION_REFUSED;
    *effective_fps = p.effective_fps;
    return dirty ? XEMU_DOA3_ADOPTION_DIRTY : XEMU_DOA3_ADOPTION_CLEAN;
}
bool xemu_doa3_classify_domain(unsigned *domain)
{
    LR_DSP_EXTERNAL_GUARD;
    unsigned value;
    Doa3AdoptionReadContext reads = { 0 };
    if (!domain || !doa3_adoption_sources(doa3_adoption_guest_read, &reads) ||
        !doa3_adoption_domain(doa3_adoption_guest_read, &reads, &value))
        return false;
    *domain = value;
    return true;
}
bool xemu_doa3_adopt_transaction(unsigned fps, unsigned *effective_fps)
{
    LR_DSP_EXTERNAL_GUARD;
    Doa3AdoptionPlan p;
    Doa3AdoptionReadContext reads = { 0 };
    Doa3AdoptionMap maps[DOA3_ADOPTION_BYTES];
    unsigned count;
    Doa3WaveMemory waves[2];
    if (!effective_fps ||
        !doa3_adoption_prepare(doa3_adoption_guest_read, &reads, fps, &p) ||
        !doa3_adoption_sources(doa3_adoption_guest_read, &reads) ||
        !doa3_adoption_proposed_sources(&p))
        return false;
    if (p.failed || !doa3_adoption_maps(&p, maps, &count) ||
        !doa3_adoption_wave(&waves[0], &p.water, p.rate) ||
        !doa3_adoption_wave(&waves[1], &p.snow, p.rate))
        return false;
    for (unsigned m = 0; m < count; m++) {
        uint32_t guest = p.bytes[maps[m].first].address;
        bool matched = false;
        for (unsigned i = 0; i < reads.count; i++)
            if (reads.pages[i].guest == (guest & (uint32_t)TARGET_PAGE_MASK)) {
                matched = maps[m].ram ==
                          reads.pages[i].host + (guest & ~TARGET_PAGE_MASK);
                break;
            }
        if (!matched)
            return false;
    }
    for (unsigned w = 0; w < 2; w++)
        for (unsigned j = 0; j < waves[w].pages; j++) {
            const Doa3WavePage *page = &waves[w].page[j];
            uint32_t guest_page = page->address & (uint32_t)TARGET_PAGE_MASK;
            for (unsigned i = 0; i < reads.count; i++)
                if (reads.pages[i].guest != guest_page &&
                    doa3_adoption_overlap(page->host, page->length,
                                          reads.pages[i].host,
                                          TARGET_PAGE_SIZE))
                    return false;
            for (unsigned i = 0; i < count; i++)
                if (doa3_adoption_overlap(page->host, page->length, maps[i].ram,
                                          maps[i].size))
                    return false;
            if (w)
                for (unsigned i = 0; i < waves[0].pages; i++)
                    if (doa3_adoption_overlap(page->host, page->length,
                                              waves[0].page[i].host,
                                              waves[0].page[i].length))
                        return false;
        }
    /* No fallible read, map, allocation, or planning below this line. */
    for (unsigned w = 0; w < 2; w++) {
        for (unsigned i = 0; i < waves[w].pages; i++)
            lr_dsp_ownership_callback(NULL, waves[w].page[i].region,
                                      waves[w].page[i].offset,
                                      waves[w].page[i].length, true);
        doa3_wave_convert(&waves[w], w ? p.snow.rate : p.water.rate, p.rate);
    }
    for (unsigned i = 0; i < count; i++) {
        const Doa3AdoptionMap *m = &maps[i];
        bool changed = false;
        for (unsigned b = 0; b < m->size; b++)
            changed |= p.bytes[m->first + b].changed;
        if (!changed)
            continue;
        uint8_t bytes[128];
        for (unsigned b = 0; b < m->size; b++)
            bytes[b] = p.bytes[m->first + b].value;
        if (p.bytes[m->first].code) {
            MemTxResult result =
                address_space_write(&address_space_memory, m->physical,
                                    MEMTXATTRS_UNSPECIFIED, bytes, m->size);
            g_assert(result == MEMTX_OK);
        } else {
            lr_dsp_ownership_callback(NULL, m->region, m->offset, m->size,
                                      true);
            memcpy(m->ram, bytes, m->size);
            memory_region_set_dirty(m->region, m->offset, m->size);
        }
    }
    /* Legacy setter keys cannot describe a partially observed transaction.
     * Invalidate them only after all owners committed; the aggregate itself
     * always reconstructs recipes from RAM and has no retained data pointers.
     */
    xemu_doa3_fps_invalidate();
    doa3_fps_validated = true;
    *effective_fps = p.effective_fps;
    return true;
}
