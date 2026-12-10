/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Existing callback no-wait ownership domain, NOT global GPU-idle. No driver
 * calls/fences/waits, submission or dirty-bit mutations. The actual CPU+BQL
 * owns a fixed instruction boundary; every physical proof read is checked
 * BEFORE notification callbacks. Hold loan through last ordinary RAM store.
 * Vulkan eligibility is preserved from the validated prototype; this header
 * imports no command/slot/fence observer and does not broaden renderer policy. */
#include "qemu/main-loop.h"
#include "hw/xbox/nv2a/nv2a_int.h"
#ifdef CONFIG_VULKAN
#include "hw/xbox/nv2a/pgraph/vk/renderer.h"
#endif
#include "libretro/dsp-ownership.h"
typedef struct {NV2AState*owner;} Doa3ReadyDomainLoan;
typedef struct {Doa3ReadyMemory memory;Doa3ReadyDomainLoan domain;} Doa3ReadyDomainMemory;
static bool ready_domain_ahead_clear(PGRAPHState *pg, uint32_t first,
                                      uint32_t bytes)
{
    uint64_t end = (uint64_t)first + bytes;
    uint32_t page, last;
    if (!bytes || end > ((uint64_t)PGRAPH_CPU_PAGES << PGRAPH_CPU_PAGE_BITS)) {
        return false;
    }
    page = first >> PGRAPH_CPU_PAGE_BITS;
    last = (uint32_t)((end - 1) >> PGRAPH_CPU_PAGE_BITS);
    retro_atomic_thread_fence_acquire();
    for (; page <= last; page++) {
        uint32_t bits = (uint32_t)retro_atomic_load_relaxed_int(
            &pg->cpu.ahead[page / PGRAPH_CPU_WORD_BITS]);
        if (bits & (UINT32_C(1) << (page % PGRAPH_CPU_WORD_BITS))) {
            return false;
        }
    }
    return true;
}

static void ready_domain_release(Doa3ReadyDomainLoan*l)
{if(l&&l->owner){NV2AState*d=l->owner;l->owner=NULL;qemu_mutex_unlock(&d->pfifo.lock);}}
static bool ready_domain_acquire(Doa3ReadyMemory *m,
                                           Doa3ReadyDomainLoan *loan)
{
#ifndef CONFIG_VULKAN
    (void)m; (void)loan;
    return false; /* Native path; no Vulkan types or backend required. */
#else
    NV2AState *d = g_nv2a;
    if (!bql_locked() || current_cpu != m->cpu || !qemu_cpu_is_self(m->cpu) ||
        !d || !loan || loan->owner || !m->ram || d->vram != m->ram ||
        qemu_mutex_trylock(&d->pfifo.lock)) {
        return false;
    }
    PGRAPHState *pg = &d->pgraph;
    const PGRAPHRenderer *renderer;
    if (((d)->pfifo.unlocked_work != 0) ||
        retro_atomic_load_acquire_int(&d->exiting) ||
        !retro_atomic_load_acquire_int(&d->pfifo.thread_running) ||
        retro_atomic_load_acquire_int(&d->pfifo.park_requests) ||
        retro_atomic_load_acquire_int(&pg->renderer_switch_phase) !=
            PGRAPH_RENDERER_SWITCH_PHASE_IDLE ||
        !(renderer = pgraph_renderer(pg)) ||
        renderer->type != CONFIG_DISPLAY_RENDERER_VULKAN ||
        !pg->vk_renderer_state || !pg->vk_renderer_state->device) {
        qemu_mutex_unlock(&d->pfifo.lock);
        return false;
    }
    loan->owner = d;
    return true;
#endif
}

static bool ready_domain_backend_read(void *opaque, uint32_t pa,
                                             void *out, unsigned n)
{
    Doa3ReadyDomainMemory *c = opaque;
    Doa3ReadyMemory *m = &c->memory;
    if (!c->domain.owner || !bql_locked() || current_cpu != m->cpu ||
        !qemu_cpu_is_self(m->cpu) ||
        lr_dsp_ownership_match(m->ram, pa, n) ||
        !ready_domain_ahead_clear(&c->domain.owner->pgraph, pa, n)) {
        return false;
    }
    return physical_read(pa, out, n);
}

static bool ready_domain_gpu_clear(Doa3ReadyMemory *m,
    const Doa3ReadyMapPlan *plan, const Doa3ReadyDomainLoan *loan)
{
    if (!loan->owner || plan->count != 1 ||
        !ready_domain_ahead_clear(&loan->owner->pgraph,
            plan->segments[0].physical, plan->segments[0].bytes) ||
        !ready_domain_ahead_clear(&loan->owner->pgraph,
            plan->size_store.physical, 4)) {
        return false;
    }
    for (unsigned i = 0; i < m->tracker.count; i++) {
        if (!ready_domain_ahead_clear(&loan->owner->pgraph,
                m->tracker.protected_pages[i].physical, 4096)) {
            return false;
        }
    }
    return true;
}

static bool ready_domain_memory_init(Doa3ReadyDomainMemory *c,
                                            CPUState *cpu, uint64_t epoch)
{
    memset(c, 0, sizeof(*c));
    if (!ready_memory_init(&c->memory, cpu, epoch)) {
        return false;
    }
    if (!ready_domain_acquire(&c->memory, &c->domain)) {
        ready_memory_close(&c->memory);
        return false;
    }
    c->memory.tracker.read = ready_domain_backend_read;
    return true;
}

static void ready_domain_memory_close(Doa3ReadyDomainMemory *c)
{
    ready_domain_release(&c->domain);
    ready_memory_close(&c->memory);
}

static bool ready_domain_plan_clear(Doa3ReadyDomainMemory*c,const Doa3ReadyMapPlan*p)
{
 Doa3ReadyMemory*m=&c->memory;
 if(!bql_locked()||current_cpu!=m->cpu||!qemu_cpu_is_self(m->cpu)||
    !ready_domain_gpu_clear(m,p,&c->domain)||
    lr_dsp_ownership_match(m->ram,p->segments[0].physical,p->segments[0].bytes)||
    lr_dsp_ownership_match(m->ram,p->size_store.physical,4))return false;
 for(unsigned i=0;i<m->tracker.count;i++)if(lr_dsp_ownership_match(m->ram,m->tracker.protected_pages[i].physical,4096))return false;
 return true;
}
