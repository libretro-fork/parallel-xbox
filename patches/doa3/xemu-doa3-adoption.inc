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
enum {
    DOA3_ADOPTION_READ_PAGES = 512,
    DOA3_ADOPTION_READ_SLOTS = 1024,
    DOA3_ADOPTION_PAGE_WORDS = 64 /* TARGET_PAGE_SIZE bits */
};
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
    /* Not NULL: a bit for each byte read, by the page's record */
    uint64_t (*seen)[DOA3_ADOPTION_PAGE_WORDS];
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
/* Where a guest page is, if it is ordinary RAM */
static bool doa3_adoption_page(uint32_t guest, MemoryRegion **region,
                               hwaddr *offset, uint8_t **host)
{
    hwaddr physical, length = TARGET_PAGE_SIZE;
    if (virt_to_phys(guest, &physical))
        return false;
    MemoryRegion *mr = address_space_translate(
        &address_space_memory, physical, offset, &length, false,
        MEMTXATTRS_UNSPECIFIED);
    if (!memory_region_is_ram(mr) || memory_region_is_rom(mr) || length < TARGET_PAGE_SIZE)
        return false;
    *region = mr;
    *host = (uint8_t *)memory_region_get_ram_ptr(mr) + *offset;
    return true;
}
static void doa3_adoption_mark(uint64_t *seen, unsigned at, unsigned n)
{
    while (n) {
        unsigned bit = at % 64, m = MIN(n, 64 - bit);
        seen[at / 64] |= (~UINT64_C(0) >> (64 - m)) << bit;
        at += m;
        n -= m;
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
            MemoryRegion *mr;
            hwaddr offset;
            uint8_t *host;
            if (!doa3_adoption_page(guest, &mr, &offset, &host))
                return doa3_adoption_read_refuse(r);
            if (doa3_adoption_host_seen(r, host))
                return doa3_adoption_read_refuse(r);
            r->pages[r->count].guest = guest;
            r->pages[r->count].region = mr;
            r->pages[r->count].offset = offset;
            if (r->seen)
                memset(r->seen[r->count], 0, sizeof(r->seen[0]));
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
        doa3_adoption_copy((uint8_t *)data + done, r->pages[i].host + in, n);
        if (r->seen)
            doa3_adoption_mark(r->seen[i], in, n);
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
        if (!memory_region_is_ram(mr) || memory_region_is_rom(mr) || length < n)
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
        if (!memory_region_is_ram(mr) || memory_region_is_rom(mr) || length < n)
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
/* A clean probe: what it was asked, what it answered, and every byte it
 * read. A probe is a function of those bytes, so a later one compares them
 * instead of working out some forty owners' plans from them again. In play a
 * few of the 55,000 move all the time (the round timer's subtick, below, an
 * animation's counters). So each set of moved bytes a whole
 * probe then found clean is remembered too, as what it differs in. The host
 * addresses are only compared, never read through: the pages may have moved. */
enum {
    DOA3_ANSWER_RANGES = 4096,
    DOA3_ANSWER_BYTES = 192 * 1024,
    DOA3_ANSWER_MOVED = 8,
    DOA3_ANSWER_KNOWN = 256 /* a power of two */
};
/* The round timer's subtick, 0 up to the frame rate, moves in every frame.
 * doa3_fps_apply_verified_mode() and doa3_adoption_domain() ask whether it is
 * below the rate; a clean probe is one where that rate is the effective one,
 * and the subtick makes no other difference to it. So below the effective
 * rate it is the same as it was, whatever else moves. */
#define DOA3_ANSWER_SUBTICK UINT32_C(0x85ceae)
/* The ready call's and the KO's countdown moves in every frame it runs.
 * doa3_ready_plan() and doa3_ko_plan() ask on which side of these values it
 * is. They use the value itself only where they write, which is no clean
 * probe. So it counts as moved when its side did, as one byte: the side. */
#define DOA3_ANSWER_COUNTDOWN UINT32_C(0x4917cc)
static unsigned doa3_answer_side(const uint8_t *at)
{
    uint32_t v = doa3_fps_u32(at);
    return (int32_t)v <= 0 ? 0 : 1 + (v > 144) + (v > 270) + (v > 360);
}
/* Bytes that moved, in the order of doa3_answer.bytes: their place there
 * plus one, shifted by 8, and the value (the countdown's: its side). 0
 * after the last. */
typedef struct {
    uint32_t byte[DOA3_ANSWER_MOVED];
} Doa3AnswerMoved;
static struct {
    bool valid, used, sources;
    unsigned fps, effective_fps, pages;
    unsigned subtick, countdown; /* their places in bytes plus one, or 0 */
    /* Answers that did not last a frame: so many probes go by before the
     * next one is kept */
    unsigned pause, rest;
    struct {
        uint32_t guest;
        const uint8_t *host;
        unsigned ranges; /* the end of the page's in range[] */
    } page[DOA3_ADOPTION_READ_PAGES];
    struct {
        uint16_t at, size;
    } range[DOA3_ANSWER_RANGES];
    uint8_t bytes[DOA3_ANSWER_BYTES];
    uint64_t seen[DOA3_ADOPTION_READ_PAGES][DOA3_ADOPTION_PAGE_WORDS];
    Doa3AnswerMoved known[DOA3_ANSWER_KNOWN];
} doa3_answer;
/* The marks of the probe under way */
static uint64_t doa3_answer_seen[DOA3_ADOPTION_READ_PAGES][DOA3_ADOPTION_PAGE_WORDS];

/* The pages are looked up again and are where they were, so none is another's
 * alias either. False: they are not, or more moved than is kept track of. */
static bool doa3_answer_compare(Doa3AnswerMoved *moved)
{
    unsigned count = 0;
    memset(moved, 0, sizeof(*moved));
    const uint8_t *was = doa3_answer.bytes;
    unsigned k = 0;
    for (unsigned i = 0; i < doa3_answer.pages; i++) {
        MemoryRegion *mr;
        hwaddr offset;
        uint8_t *host;
        /* The bytes lie scattered over some 350 pages, out of the caches */
        if (i + 1 < doa3_answer.pages)
            for (unsigned a = doa3_answer.page[i].ranges;
                 a < doa3_answer.page[i + 1].ranges; a++)
                __builtin_prefetch(doa3_answer.page[i + 1].host +
                                   doa3_answer.range[a].at);
        if (!doa3_adoption_page(doa3_answer.page[i].guest, &mr, &offset, &host) ||
            host != doa3_answer.page[i].host)
            return false;
        for (; k < doa3_answer.page[i].ranges; k++) {
            unsigned n = doa3_answer.range[k].size;
            const uint8_t *now = host + doa3_answer.range[k].at;
            for (unsigned j = 0; memcmp(now + j, was + j, n - j); j++) {
                while (now[j] == was[j])
                    j++;
                unsigned place = was + j - doa3_answer.bytes + 1, value = now[j];
                unsigned in = place - doa3_answer.countdown;
                if (place == doa3_answer.subtick &&
                    now[j] < doa3_answer.effective_fps &&
                    was[j] < doa3_answer.effective_fps)
                    continue;
                if (doa3_answer.countdown && in < 4) {
                    value = doa3_answer_side(now + j - in);
                    place -= in;
                    bool same = value == doa3_answer_side(was + j - in);
                    j += 3 - in;
                    if (same)
                        continue;
                }
                if (count == DOA3_ANSWER_MOVED)
                    return false;
                moved->byte[count++] = (uint32_t)place << 8 | value;
            }
            was += n;
        }
    }
    return true;
}
static Doa3AnswerMoved *doa3_answer_slot(const Doa3AnswerMoved *moved)
{
    uint32_t h = 0;
    for (unsigned i = 0; i < DOA3_ANSWER_MOVED; i++)
        h = (h ^ moved->byte[i]) * UINT32_C(2654435761);
    return &doa3_answer.known[(h >> 16) % DOA3_ANSWER_KNOWN];
}
static bool doa3_answer_known(const Doa3AnswerMoved *moved)
{
    return !moved->byte[0] ||
           !memcmp(doa3_answer_slot(moved), moved, sizeof(*moved));
}
/* A clean probe of what differs from the kept one in @moved adds to it if
 * the comparison covers every byte this one read. */
static bool doa3_answer_learn(const Doa3AdoptionReadContext *r, unsigned fps,
                              unsigned effective_fps, bool sources,
                              const Doa3AnswerMoved *moved)
{
    if (doa3_answer.fps != fps || doa3_answer.effective_fps != effective_fps ||
        doa3_answer.sources != sources)
        return false;
    for (unsigned i = 0; i < r->count; i++) {
        unsigned page = i;
        uint64_t beyond = 0;
        if (page >= doa3_answer.pages ||
            doa3_answer.page[page].guest != r->pages[i].guest)
            for (page = 0; page < doa3_answer.pages; page++)
                if (doa3_answer.page[page].guest == r->pages[i].guest)
                    break;
        if (page == doa3_answer.pages)
            return false;
        for (unsigned w = 0; w < DOA3_ADOPTION_PAGE_WORDS; w++)
            beyond |= r->seen[i][w] & ~doa3_answer.seen[page][w];
        if (beyond)
            return false;
    }
    *doa3_answer_slot(moved) = *moved;
    return true;
}
static void doa3_answer_keep(const Doa3AdoptionReadContext *r, unsigned fps,
                             unsigned effective_fps, bool sources)
{
    unsigned k = 0, bytes = 0;
    doa3_answer.valid = false;
    doa3_answer.subtick = doa3_answer.countdown = 0;
    for (unsigned i = 0; i < r->count; i++) {
        const uint64_t *seen = r->seen[i];
        unsigned at = 0;
        while (at < TARGET_PAGE_SIZE) {
            uint64_t w = seen[at / 64] >> (at % 64);
            unsigned first;
            if (!w) {
                at = (at / 64 + 1) * 64;
                continue;
            }
            at += ctz64(w);
            first = at;
            while (at < TARGET_PAGE_SIZE) {
                w = ~seen[at / 64] >> (at % 64);
                if (w) {
                    at += ctz64(w);
                    break;
                }
                at = (at / 64 + 1) * 64;
            }
            if (k == DOA3_ANSWER_RANGES ||
                at - first > DOA3_ANSWER_BYTES - bytes)
                return;
            if (DOA3_ANSWER_SUBTICK - r->pages[i].guest >= first &&
                DOA3_ANSWER_SUBTICK - r->pages[i].guest < at)
                doa3_answer.subtick =
                    bytes + DOA3_ANSWER_SUBTICK - r->pages[i].guest - first + 1;
            /* (all four bytes of it, or it is like any other) */
            if (DOA3_ANSWER_COUNTDOWN - r->pages[i].guest >= first &&
                DOA3_ANSWER_COUNTDOWN - r->pages[i].guest < at &&
                DOA3_ANSWER_COUNTDOWN + 4 - r->pages[i].guest <= at)
                doa3_answer.countdown =
                    bytes + DOA3_ANSWER_COUNTDOWN - r->pages[i].guest - first + 1;
            doa3_answer.range[k].at = first;
            doa3_answer.range[k++].size = at - first;
            memcpy(doa3_answer.bytes + bytes, r->pages[i].host + first,
                   at - first);
            bytes += at - first;
        }
        doa3_answer.page[i].guest = r->pages[i].guest;
        doa3_answer.page[i].host = r->pages[i].host;
        doa3_answer.page[i].ranges = k;
    }
    memcpy(doa3_answer.seen, r->seen, r->count * sizeof(r->seen[0]));
    memset(doa3_answer.known, 0, sizeof(doa3_answer.known));
    doa3_answer.pages = r->count;
    doa3_answer.fps = fps;
    doa3_answer.effective_fps = effective_fps;
    doa3_answer.sources = sources;
    doa3_answer.used = false;
    doa3_answer.valid = true;
}
XemuDoa3AdoptionStatus xemu_doa3_probe_adoption(unsigned fps,
                                                unsigned *effective_fps)
{
    Doa3AdoptionPlan p;
    Doa3AdoptionReadContext reads = { 0 };
    Doa3AnswerMoved moved;
    bool near_kept = false;
    /* An answer without the sources is one for a game known to have them */
    if (effective_fps && doa3_answer.valid && doa3_answer.fps == fps &&
        (doa3_answer.sources || doa3_fps_validated)) {
        near_kept = doa3_answer_compare(&moved);
        if (near_kept && doa3_answer_known(&moved)) {
            doa3_answer.used = true;
            *effective_fps = doa3_answer.effective_fps;
            return XEMU_DOA3_ADOPTION_CLEAN;
        }
    }
    if (doa3_answer.rest)
        doa3_answer.rest--;
    else
        reads.seen = doa3_answer_seen;
    if (!effective_fps ||
        !doa3_adoption_prepare(doa3_adoption_guest_read, &reads, fps, &p))
        return XEMU_DOA3_ADOPTION_REFUSED;
    bool dirty = doa3_adoption_dirty(&p);
    if ((dirty || !doa3_fps_validated) &&
        (!doa3_adoption_sources(doa3_adoption_guest_read, &reads) ||
         (dirty && !doa3_adoption_proposed_sources(&p))))
        return XEMU_DOA3_ADOPTION_REFUSED;
    *effective_fps = p.effective_fps;
    if (reads.seen && !dirty &&
        !(near_kept && doa3_answer_learn(&reads, fps, p.effective_fps,
                                         !doa3_fps_validated, &moved))) {
        doa3_answer.pause = !doa3_answer.valid || doa3_answer.used ?
                                0 : MIN(2 * doa3_answer.pause + 1, 15);
        doa3_answer.rest = doa3_answer.pause;
        doa3_answer_keep(&reads, fps, p.effective_fps, !doa3_fps_validated);
    }
    return dirty ? XEMU_DOA3_ADOPTION_DIRTY : XEMU_DOA3_ADOPTION_CLEAN;
}
bool xemu_doa3_classify_domain(unsigned *domain)
{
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
