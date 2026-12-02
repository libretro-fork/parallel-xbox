/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <sched.h>
#include <vulkan/vulkan.h>
#include <retro_atomic.h>
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define PSH_UBO_BINDING 1
#define PSH_TEX_BINDING 2
#define PGRAPH_SEED_VK_NATIVE_FRAGMENT_DRAW 4
#define g_free free
#undef assert
#define assert(x)                                           \
    do {                                                    \
        if (!(x)) {                                         \
            fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); \
            _Exit(1);                                       \
        }                                                   \
    } while (0)
typedef struct ShaderSource {
    unsigned refs;
} ShaderSource;
typedef struct ShaderModuleInfo {
    unsigned refs, ready_fragment_index;
    VkShaderEXT shader_object;
    uint64_t identity;
} ShaderModuleInfo;
typedef struct Lru Lru;
typedef struct LruNode {
    uint64_t hash;
    struct LruNode *next;
} LruNode;
struct Lru {
    void (*init_node)(Lru *, LruNode *, const void *);
    LruNode *bins[8];
    unsigned num_free;
};
#define QTAILQ_FOREACH(n, h, f) for ((n) = *(h); (n); (n) = (n)->next)
static unsigned lru_hash_to_bin(Lru *l, uint64_t h)
{
    (void)l;
    return h % 8;
}
typedef struct ShaderBinding {
    ShaderState state;
    bool shader_object_route, ready_fragment_route, ready_vertex_route;
    struct {
        ShaderModuleInfo *module_info;
    } psh, vsh, geom;
    struct {
        uint64_t hash;
    } node;
} ShaderBinding;
typedef struct PGRAPHVkState {
    Lru shader_module_cache;
    VkDevice device;
    VkDescriptorSetLayout descriptor_set_layout;
    bool use_push_constants_for_uniform_attrs;
    struct {
        bool enabled, draw, ordinary_lookup, failed;
        uint16_t waiting_fragment;
        uint64_t generation;
        VkPhysicalDeviceFeatures features;
    } shader_objects;
    ShaderBinding *shader_binding;
    struct {
        bool route;
    } ready_vertex, ready_fragment;
    struct {
        bool valid;
    } vi_last;
    bool shader_bindings_changed, sibling_retry, ahead_valid,
        has_gs_ubo_binding;
    unsigned uniforms_changed;
} PGRAPHVkState;
struct PGRAPHState {
    PGRAPHVkState *vk_renderer_state;
    bool program_data_dirty, dirty;
    ShaderState live;
};
/* TYPES */
/* GLOBALS */
static struct {
    struct {
        bool shader_seeding;
    } perf;
} g_config;
static retro_atomic_int_t create_entered, create_release;
static bool block_create, vk_spec_started;
static unsigned waits;
static void *vk_seed_pending;
static unsigned vk_spec_undrained;
static struct {
    unsigned phase;
} vk_spec_track[1];
#define ARRAY_SIZE(x) (sizeof(x) / sizeof(*(x)))
#define TRUE 1
static void g_array_free(void *p, bool free_data)
{
    (void)p;
    (void)free_data;
    assert(false);
}
static void vk_spec_ready_clear(void)
{
}
static void vk_spec_modules_clear(void)
{
}
static void vk_spec_drain(void)
{
}
static bool pgraph_vk_spirv_1_6, pgraph_vk_preserve_float32, fail_create,
    partial_failure, cache_pressure;
static _Thread_local bool in_worker;
static unsigned optional_evictions;
static unsigned creates, destroys, metadata, hashes, compile_count, wakes,
    words_live;
static int vk_spec_ec, vk_spec_idle_ec;
static retro_atomic_int_t vk_spec_cancel, vk_spec_inflight;
static ShaderModuleCacheEntry cache[64];
static unsigned cache_count;
static ShaderModuleInfo owners[64];
static ShaderSource words[64];
static unsigned seed_count;
static void *seed_data;
static size_t seed_size;
static bool vk_spec_start(void)
{
    vk_spec_started = true;
    return true;
}
static int retro_eventcount_prepare_wait(int *e)
{
    assert(e == &vk_spec_idle_ec);
    return 1;
}
static void retro_eventcount_cancel_wait(int *e)
{
    assert(e == &vk_spec_idle_ec);
}
static void retro_eventcount_commit_wait(int *e, int key)
{
    assert(e == &vk_spec_idle_ec && key == 1);
    waits++;
    retro_atomic_store_release_int(&create_release, 1);
    sched_yield();
}
static void retro_eventcount_notify(int *event)
{
    assert((event == &vk_spec_ec && !in_worker) ||
           (event == &vk_spec_idle_ec && in_worker));
    wakes++;
}
static uint64_t xxh3_64(const void *p, size_t n, unsigned seed)
{
    (void)seed;
    hashes++;
    const uint8_t *b = p;
    uint64_t h = 1;
    for (size_t i = 0; i < n; i++)
        h = h * 33 + b[i];
    return h;
}
static void *pgraph_seed_read(unsigned section, size_t bytes, unsigned *n)
{
    assert(section == 4 && bytes == seed_size);
    *n = seed_count;
    if (!seed_count)
        return NULL;
    void *p = malloc(bytes * seed_count);
    assert(p);
    memcpy(p, seed_data, bytes * seed_count);
    return p;
}
static void pgraph_vk_shader_source_unref(ShaderSource *s)
{
    assert(s && s->refs);
    s->refs--;
    words_live--;
}
static void pgraph_vk_ref_shader_module(ShaderModuleInfo *m)
{
    assert(!in_worker && m);
    m->refs++;
}
static void pgraph_vk_unref_shader_module(PGRAPHVkState *r, ShaderModuleInfo *m)
{
    (void)r;
    assert(!in_worker && m && m->refs);
    m->refs--;
}
static ShaderSource *vk_spec_compile_module(const ShaderModuleCacheKey *k,
                                            uint64_t hash)
{
    assert(in_worker && k->kind == VK_SHADER_STAGE_FRAGMENT_BIT &&
           hash == xxh3_64(k, sizeof(*k), 0));
    ShaderSource *s = &words[compile_count++ % 64];
    assert(!s->refs);
    s->refs = 1;
    words_live++;
    return s;
}
static VkResult
pgraph_vk_create_shader_object_handle(const VkShaderObjectCreateContext *c,
                                      VkShaderStageFlagBits stage,
                                      const ShaderSource *s, VkShaderEXT *out)
{
    assert(in_worker && c->device == (VkDevice)(uintptr_t)11 &&
           c->layout == (VkDescriptorSetLayout)(uintptr_t)22 &&
           c->generation == 33 && stage == VK_SHADER_STAGE_FRAGMENT_BIT && s &&
           s->refs);
    assert(retro_atomic_load_acquire_int(&vk_spec_inflight) > 0);
    if (block_create) {
        retro_atomic_store_release_int(&create_entered, 1);
        while (!retro_atomic_load_acquire_int(&create_release))
            sched_yield();
    }
    creates++;
    *out = fail_create && !partial_failure ?
               VK_NULL_HANDLE :
               (VkShaderEXT)(uintptr_t)(100 + creates);
    return fail_create ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyShaderEXT(VkDevice d, VkShaderEXT o,
                                              const VkAllocationCallbacks *a)
{
    assert(!in_worker && d == (VkDevice)(uintptr_t)11 && o && !a);
    destroys++;
}
static ShaderModuleInfo *
pgraph_vk_adopt_shader_object_from_spirv(PGRAPHVkState *r,
                                         VkShaderStageFlagBits stage,
                                         ShaderSource *s, VkShaderEXT object)
{
    assert(!in_worker && r && stage == VK_SHADER_STAGE_FRAGMENT_BIT && s &&
           object);
    ShaderModuleInfo *m = &owners[metadata++];
    assert(metadata < 64);
    m->refs = 0;
    m->shader_object = object;
    m->identity = metadata;
    pgraph_vk_shader_source_unref(s);
    return m;
}
static ShaderModuleInfo *pgraph_vk_create_shader_object_from_spirv(
    PGRAPHVkState *r, VkShaderStageFlagBits st, ShaderSource *s, bool optional)
{
    (void)r;
    (void)st;
    (void)s;
    (void)optional;
    assert(!"duplicate render-thread native create");
    return NULL;
}
static ShaderModuleInfo *
pgraph_vk_create_shader_module_from_spirv(PGRAPHVkState *r, ShaderSource *s)
{
    (void)r;
    (void)s;
    assert(false);
    return NULL;
}
static void shader_module_cache_entry_init(Lru *l, LruNode *n, const void *k)
{
    (void)l;
    (void)n;
    (void)k;
    assert(false);
}
static bool __attribute__((unused)) lru_try_evict_one(Lru *l)
{
    (void)l;
    assert(cache_pressure);
    optional_evictions++;
    return false;
}
static void shader_module_cache_entry_init_pre(Lru *, LruNode *, const void *);
static ShaderModuleInfo *
get_and_ref_shader_module_for_key(PGRAPHVkState *r,
                                  const ShaderModuleCacheKey *k)
{
    assert(!in_worker && vk_pre_ready_lend && cache_count < 64);
    ShaderModuleCacheEntry *e = &cache[cache_count++];
    e->node.hash = xxh3_64(k, sizeof(*k), 0);
    r->shader_module_cache.init_node(&r->shader_module_cache, &e->node, k);
    assert(e->module_info);
    unsigned bin = lru_hash_to_bin(&r->shader_module_cache, e->node.hash);
    e->node.next = r->shader_module_cache.bins[bin];
    r->shader_module_cache.bins[bin] = &e->node;
    pgraph_vk_ref_shader_module(e->module_info);
    return e->module_info;
}
static bool pgraph_vk_pre_library_ready(PGRAPHState *p, const VkPrewarmState *s,
                                        ShaderModuleInfo *v,
                                        ShaderModuleInfo *g)
{
    (void)p;
    (void)s;
    (void)v;
    (void)g;
    assert(false);
    return false;
}
static ShaderSource *vk_pre_take_ready(const ShaderModuleCacheKey *, uint64_t);
static VkShaderEXT vk_pre_take_object(const ShaderModuleCacheKey *, uint64_t);
#define NV2A_VK_DGROUP_BEGIN(...) ((void)0)
#define NV2A_VK_DGROUP_END() ((void)0)
#define QEMU_ALIGNED(x) __attribute__((aligned(x)))
#define unlikely(x) (x)
#define NV2A_PROF_SHADER_BIND_NOTDIRTY 0
#define VK_SPEC_PIPE_LANDED 2
static unsigned captures, draw_hashes, sibling_tries, pending_tries,
    classic_modules, classic_pipelines, draw_native_creates, draw_waits;
static bool ready_route;
static ShaderBinding landing;
static ShaderModuleInfo draw_module = { .shader_object =
                                            (VkShaderEXT)(uintptr_t)333 };
static bool vk_ready_vertex_route(PGRAPHState *p)
{
    (void)p;
    return false;
}
static bool vk_ready_fragment_route(PGRAPHState *p, const PshState *s)
{
    (void)p;
    (void)s;
    return ready_route;
}
bool pgraph_glsl_check_shader_state_dirty(PGRAPHState *p, const ShaderState *s)
{
    (void)s;
    return p->dirty || p->program_data_dirty;
}
ShaderState pgraph_glsl_get_shader_state(PGRAPHState *p)
{
    captures++;
    p->dirty = p->program_data_dirty = false;
    return p->live;
}
bool pgraph_glsl_need_geom(const GeomState *s)
{
    (void)s;
    return false;
}
static ShaderBinding *get_shader_binding_for_state(PGRAPHVkState *r,
                                                   const ShaderState *s,
                                                   uint64_t hash)
{
    draw_hashes++;
    landing.state = *s;
    landing.node.hash = hash;
    landing.shader_object_route =
        r->shader_objects.enabled && !r->shader_objects.ordinary_lookup;
    landing.ready_fragment_route = r->ready_fragment.route;
    landing.ready_vertex_route = r->ready_vertex.route;
    landing.psh.module_info = landing.vsh.module_info = &draw_module;
    if (landing.shader_object_route)
        draw_native_creates++;
    else {
        classic_modules++;
        classic_pipelines++;
    }
    return &landing;
}
static void pgraph_vk_shader_objects_disable(PGRAPHState *p)
{
    p->vk_renderer_state->shader_objects.enabled = false;
}
static bool vk_try_pending_binding(PGRAPHState *p)
{
    (void)p;
    pending_tries++;
    return true;
}
static bool vk_seen_contains(uint64_t h)
{
    (void)h;
    return false;
}
static void vk_seen_add(uint64_t h)
{
    (void)h;
}
static int vk_spec_phase(uint64_t h)
{
    (void)h;
    return 0;
}
static void vk_spec_release_adopted(uint64_t h)
{
    (void)h;
}
static ShaderBinding *vk_try_sibling_binding(PGRAPHVkState *r,
                                             const ShaderState *s, uint64_t h,
                                             int phase)
{
    (void)r;
    (void)s;
    (void)h;
    (void)phase;
    sibling_tries++;
    return &landing;
}
static void nv2a_profile_inc_counter(unsigned n)
{
    (void)n;
}
static void update_shader_uniforms(PGRAPHState *p)
{
    (void)p;
}
/* FRAGMENT */
/* PRODUCTION */
static void reset(PGRAPHVkState *r)
{
    assert(!words_live && !vk_pre_live &&
           !retro_atomic_load_acquire_int(&vk_spec_inflight));
    memset(r, 0, sizeof(*r));
    memset(cache, 0, sizeof(cache));
    memset(owners, 0, sizeof(owners));
    cache_count = metadata = 0;
    r->device = (VkDevice)(uintptr_t)11;
    r->descriptor_set_layout = (VkDescriptorSetLayout)(uintptr_t)22;
    r->shader_objects.generation = 33;
    r->shader_objects.enabled = r->shader_objects.draw = true;
    r->shader_module_cache.init_node = shader_module_cache_entry_init;
    r->shader_module_cache.num_free = 8;
    vk_fragment_count = 0;
    vk_fragment_last_draw = 0;
    g_config.perf.shader_seeding = true;
    fail_create = partial_failure = cache_pressure = false;
    retro_atomic_store_relaxed_int(&vk_spec_cancel, 0);
}
static void learn(unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        PshState s = { 0 };
        s.combiner_control = i;
        vk_fragment_record(&s, &vk_fragment_demand[i]);
        vk_fragment_phase[i] = VK_FRAGMENT_WANT;
    }
    vk_fragment_count = n;
}
static void worker(void)
{
    in_worker = true;
    while (vk_pre_process_input()) {
    }
    in_worker = false;
    assert(!retro_atomic_load_acquire_int(&vk_spec_inflight));
}
static void *one_worker(void *unused)
{
    (void)unused;
    worker();
    return NULL;
}
static void clear_cache(PGRAPHVkState *r)
{
    for (unsigned i = 0; i < cache_count; i++) {
        assert(cache[i].module_info->refs == 1);
        pgraph_vk_unref_shader_module(r, cache[i].module_info);
        vkDestroyShaderEXT(r->device, cache[i].module_info->shader_object,
                           NULL);
    }
    memset(r->shader_module_cache.bins, 0, sizeof(r->shader_module_cache.bins));
    cache_count = 0;
}
int main(void)
{
    PGRAPHVkState r;
    PGRAPHState pg = { .vk_renderer_state = &r };
    reset(&r);
    VkFragmentDemand records[7];
    for (unsigned i = 0; i < 7; i++) {
        PshState s = { 0 };
        s.combiner_control = i;
        vk_fragment_record(&s, &records[i]);
    }
    records[1].version++;
    records[2].provenance = 0;
    records[3].spirv_1_6 = 1;
    records[4].preserve_float32 = 1;
    records[5].options.ubo_binding++;
    records[6] = records[0];
    seed_data = records;
    seed_count = 7;
    seed_size = sizeof(records[0]);
    vk_fragment_seed();
    assert(vk_fragment_count == 1 && vk_fragment_phase[0] == VK_FRAGMENT_WANT);
    unsigned h = hashes;
    PshState empty = { 0 };
    g_config.perf.shader_seeding = false;
    assert(!vk_fragment_ordinary_needed(&r, &empty) && hashes == h);
    g_config.perf.shader_seeding = true;
    vk_fragment_count = 0;
    assert(!vk_fragment_ordinary_needed(&r, &empty) && hashes == h);
    ShaderModuleInfo m = { .shader_object = (VkShaderEXT)(uintptr_t)9,
                           .identity = 99 };
    ShaderBinding b = { .shader_object_route = true, .psh.module_info = &m };
    r.shader_binding = &b;
    for (unsigned mode = 0; mode < 5; mode++) {
        r.shader_objects.draw = mode != 0;
        b.shader_object_route = mode != 1;
        b.ready_fragment_route = mode == 2;
        m.ready_fragment_index = mode == 3;
        m.shader_object =
            mode == 4 ? VK_NULL_HANDLE : (VkShaderEXT)(uintptr_t)9;
        pgraph_vk_fragment_native_draw(&pg);
        assert(!vk_fragment_count);
    }
    r.shader_objects.draw = b.shader_object_route = true;
    b.ready_fragment_route = false;
    m.ready_fragment_index = 0;
    m.shader_object = (VkShaderEXT)(uintptr_t)9;
    pgraph_vk_fragment_native_draw(&pg);
    assert(vk_fragment_count == 1);
    h = hashes;
    for (unsigned i = 0; i < 10000; i++)
        pgraph_vk_fragment_native_draw(&pg);
    assert(vk_fragment_count == 1 && hashes == h);
    reset(&r);
    learn(12);
    unsigned c = creates;
    vk_fragment_service(&pg);
    assert(vk_pre_live == 8 && creates == c);
    for (unsigned i = 0; i < 8; i++)
        assert(vk_fragment_phase[i] == VK_FRAGMENT_QUEUED);
    assert(vk_fragment_phase[8] == VK_FRAGMENT_WANT);
    vk_fragment_service(&pg);
    assert(vk_pre_live == 8 && creates == c);
    worker();
    assert(creates == c + 8 && !metadata);
    vk_fragment_service(&pg);
    assert(metadata == 8 && vk_pre_live == 4);
    worker();
    vk_fragment_service(&pg);
    assert(metadata == 12 && !vk_pre_live && !words_live);
    assert(r.shader_module_cache.init_node == shader_module_cache_entry_init);
    for (unsigned i = 0; i < 12; i++)
        assert(vk_fragment_phase[i] == VK_FRAGMENT_READY);
    clear_cache(&r);
    for (unsigned mode = 0; mode < 6; mode++) {
        reset(&r);
        learn(1);
        vk_fragment_service(&pg);
        fail_create = mode < 2;
        partial_failure = mode == 1;
        worker();
        if (mode == 2)
            r.shader_objects.generation++;
        if (mode == 3)
            r.descriptor_set_layout = (VkDescriptorSetLayout)(uintptr_t)23;
        if (mode == 4)
            r.device = (VkDevice)(uintptr_t)12;
        if (mode == 5)
            r.shader_objects.enabled = false;
        c = destroys;
        vk_pre_service(&pg);
        assert(!metadata && !vk_pre_live && !words_live &&
               vk_fragment_phase[0] == VK_FRAGMENT_FAILED);
        assert(destroys == c + (mode != 0));
    }
    reset(&r);
    learn(1);
    vk_fragment_service(&pg);
    worker();
    cache_pressure = true;
    r.shader_module_cache.num_free = 3;
    for (unsigned repeat = 0; repeat < 10000; repeat++)
        vk_pre_service(&pg);
    assert(vk_pre_live == 1 && words_live == 1 && !metadata &&
           !optional_evictions);
    r.shader_module_cache.num_free = 4;
    vk_pre_service(&pg);
    assert(!vk_pre_live && !words_live && metadata == 1 && !optional_evictions);
    clear_cache(&r);
    reset(&r);
    learn(1);
    vk_fragment_service(&pg);
    worker();
    r.device = (VkDevice)(uintptr_t)12;
    c = destroys;
    vk_pre_clear(&r);
    assert(destroys == c + 1 && !words_live);
    reset(&r);
    learn(8);
    vk_fragment_service(&pg);
    c = creates;
    retro_atomic_store_release_int(&vk_spec_cancel, 1);
    worker();
    assert(creates == c && !words_live);
    vk_pre_clear(&r);
    assert(!vk_pre_live);
    reset(&r);
    learn(1);
    vk_fragment_service(&pg);
    worker();
    ShaderModuleCacheEntry *e = &cache[0];
    vk_fragment_key(&vk_fragment_demand[0], &e->key);
    e->node.hash = xxh3_64(&e->key, sizeof(e->key), 0);
    owners[0] =
        (ShaderModuleInfo){ .refs = 1,
                            .shader_object = (VkShaderEXT)(uintptr_t)999 };
    e->module_info = &owners[0];
    r.shader_module_cache.bins[e->node.hash % 8] = &e->node;
    cache_count = 1;
    c = destroys;
    vk_pre_service(&pg);
    assert(!metadata && destroys == c + 1 && owners[0].refs == 1 &&
           !vk_pre_live && !words_live);
    clear_cache(&r);
    reset(&r);
    learn(1);
    vk_fragment_service(&pg);
    worker();
    e = &cache[0];
    vk_fragment_key(&vk_fragment_demand[0], &e->key);
    e->node.hash = xxh3_64(&e->key, sizeof(e->key), 0);
    e->module_info = NULL;
    r.shader_module_cache.bins[e->node.hash % 8] = &e->node;
    c = destroys;
    vk_pre_service(&pg);
    assert(!metadata && !vk_pre_live && !words_live && destroys == c + 1 &&
           !r.shader_objects.failed &&
           vk_fragment_phase[0] == VK_FRAGMENT_FAILED);
    memset(r.shader_module_cache.bins, 0, sizeof(r.shader_module_cache.bins));
    reset(&r);
    learn(1);
    vk_fragment_service(&pg);
    block_create = true;
    retro_atomic_store_relaxed_int(&create_entered, 0);
    retro_atomic_store_relaxed_int(&create_release, 0);
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, one_worker, NULL));
    while (!retro_atomic_load_acquire_int(&create_entered))
        sched_yield();
    assert(retro_atomic_load_acquire_int(&vk_spec_inflight) == 1);
    c = destroys;
    vk_spec_quiesce(&r);
    assert(!pthread_join(thread, NULL));
    assert(waits && destroys == c + 1 && !words_live && !vk_pre_live &&
           !vk_fragment_count && !vk_fragment_last_draw);
    block_create = false;
    vk_spec_started = false;
    vk_fragment_count = 1;
    vk_fragment_last_draw = 123;
    vk_spec_quiesce(&r);
    assert(!vk_fragment_count && !vk_fragment_last_draw);
    reset(&r);
    learn(1);
    pg.live = (ShaderState){ 0 };
    pg.dirty = true;
    pg.program_data_dirty = false;
    r.sibling_retry = true;
    r.shader_binding = NULL;
    pgraph_vk_bind_shaders(&pg);
    assert(!r.shader_binding->shader_object_route &&
           r.shader_objects.ordinary_lookup &&
           !memcmp(&r.shader_binding->state, &pg.live, sizeof(pg.live)));
    assert(classic_modules == 1 && classic_pipelines == 1 &&
           !draw_native_creates && !draw_waits && !sibling_tries &&
           !pending_tries);
    unsigned cap = captures, dh = draw_hashes;
    h = hashes;
    for (unsigned i = 0; i < 10000; i++) {
        pgraph_vk_bind_shaders(&pg);
        assert(!r.shader_bindings_changed);
    }
    assert(captures == cap && draw_hashes == dh && hashes == h &&
           classic_modules == 1 && classic_pipelines == 1 &&
           !draw_native_creates && !draw_waits && !sibling_tries &&
           !pending_tries);
    vk_fragment_phase[0] = VK_FRAGMENT_FAILED;
    for (unsigned i = 0; i < 10000; i++)
        pgraph_vk_bind_shaders(&pg);
    assert(captures == cap && draw_hashes == dh && hashes == h &&
           classic_modules == 1 && classic_pipelines == 1 &&
           !draw_native_creates && !draw_waits && !sibling_tries &&
           !pending_tries);
    /* Clean exact native owner: no demand scan/hash/state clone on repeats. */
    reset(&r);
    learn(1);
    ShaderBinding clean = { .shader_object_route = true,
                            .psh.module_info = &draw_module,
                            .vsh.module_info = &draw_module };
    r.shader_binding = &clean;
    pg.dirty = pg.program_data_dirty = false;
    cap = captures;
    dh = draw_hashes;
    h = hashes;
    for (unsigned i = 0; i < 10000; i++)
        pgraph_vk_bind_shaders(&pg);
    assert(captures == cap && draw_hashes == dh && hashes == h);
    printf("Draw boundary counters: classic module=%u, classic pipeline=%u, "
           "native create=%u, waits=%u; 10k pending +10k failed +10k "
           "clean-native repeats add zero capture/hash/create; classic "
           "creation boundaries are mocked, not GPU timing evidence\n",
           classic_modules, classic_pipelines, draw_native_creates, draw_waits);
    puts("Native learned fragment: provenance/target filtering, resolved draw "
         "admission, disabled/empty hash-free checks, 8-slot pressure, "
         "worker-only creation/render-only metadata, failure/partial handles, "
         "device epochs/layouts, cancellation and exact duplicate adoption "
         "PASS");
    return 0;
}
