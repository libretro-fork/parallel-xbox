/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <retro_spsc.h>
#include <vulkan/vulkan.h>
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#define CHECK(x, marker) do { if (!(x)) { fprintf(stderr, "FAIL seed-completion: %s\n", marker); _Exit(1); } } while (0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define TRUE true
#define VK_SPEC_RING 256
#define VK_SPEC_READY (3 * VK_SPEC_RING)
#define VK_SPEC_READY_HEADROOM 32
#define VK_SPEC_ADOPTED 2
/* TYPES */
static retro_spsc_t vk_spec_out;
static bool vk_spec_started;
static unsigned reads, queued, freed, pre_services, unrefs;
static PGRAPHState *vk_pre_owner;
static void vk_pre_service(PGRAPHState *pg) { (void)pg; pre_services++; }
static struct { uint64_t hash; int phase; } vk_spec_track[VK_SPEC_RING];
static unsigned vk_spec_undrained;
static ShaderSource sources[VK_SPEC_RING];
static void pgraph_vk_shader_source_unref(ShaderSource *source)
{
    CHECK(retro_atomic_fetch_sub_int(&source->refs, 1) == 1, "last source reference");
    unrefs++;
}
/* GLOBALS */
typedef struct { unsigned len; ShaderState *data; } GArray;
static GArray *vk_seed_pending;
static unsigned vk_seed_next;
#define g_array_index(a, type, i) ((a)->data[i])
static void g_array_free(GArray *array, bool release)
{
    CHECK(release, "release producer array");
    memset(array->data, 0xee, array->len * sizeof(*array->data));
    free(array->data);
    free(array);
    freed++;
}
/* This fixture models input submission; completion transport, ready owners,
 * exact matching and seed service are the actual production functions. */
static void vk_spec_queue(uint64_t hash, const ShaderState *state)
{
    (void)hash;
    CHECK(state->psh.combiner_control == queued + 1, "producer lend before release");
    vk_spec_track[queued].hash = queued + 1;
    vk_spec_track[queued].phase = 1;
    queued++;
    vk_spec_undrained++;
}
static uint64_t xxh3_64(const void *key, size_t bytes, uint64_t seed)
{
    (void)key; (void)bytes; (void)seed;
    return 17; /* Deliberate digest collisions require exact-key comparison. */
}
static size_t counted_read(retro_spsc_t *queue, void *target, size_t bytes)
{
    reads++;
    return retro_spsc_read(queue, target, bytes);
}
#define retro_spsc_read counted_read
/* PRODUCTION */
#undef retro_spsc_read
static ShaderModuleCacheKey make_key(unsigned serial)
{
    ShaderModuleCacheKey key = {0};
    key.kind = VK_SHADER_STAGE_FRAGMENT_BIT;
    key.native_kind = 1;
    key.psh.state.combiner_control = serial;
    return key;
}
static void publish(unsigned serial, unsigned state_hash)
{
    VkSpecDone done = {0};
    done.key = make_key(serial);
    done.key_hash = 17;
    done.state_hash = state_hash;
    done.spirv = &sources[serial - 1];
    retro_atomic_int_init(&done.spirv->refs, 1);
    CHECK(retro_spsc_write(&vk_spec_out, &done, sizeof(done)) == sizeof(done), "completion publication capacity");
    memset(&done, 0xee, sizeof(done));
}
static void reset(void)
{
    memset(vk_spec_ready, 0, sizeof(vk_spec_ready));
    vk_spec_ready_n = vk_seed_next = queued = freed = reads = unrefs = pre_services = 0;
    vk_spec_ready_order = vk_spec_ready_order_storage;
    for (unsigned i = 0; i < VK_SPEC_READY; i++) vk_spec_ready_order[i] = i;
    vk_spec_started = true;
    vk_spec_undrained = 0;
    vk_seed_pending = NULL;
    vk_pre_owner = NULL;
}
int main(void)
{
    CHECK(retro_spsc_init(&vk_spec_out, 3 * VK_SPEC_RING * sizeof(VkSpecDone)), "completion queue init");
    for (unsigned count = 1; count <= 128; count *= 2) {
        reset();
        vk_seed_pending = calloc(1, sizeof(*vk_seed_pending));
        CHECK(vk_seed_pending, "fixture array allocation");
        vk_seed_pending->len = count;
        vk_seed_pending->data = calloc(count, sizeof(ShaderState));
        CHECK(vk_seed_pending && vk_seed_pending->data, "fixture allocation");
        for (unsigned i = 0; i < count; i++) vk_seed_pending->data[i].psh.combiner_control = i + 1;
        vk_seed_step();
        CHECK(!vk_seed_pending && freed == 1 && queued == count, "final input batch released");
        CHECK(vk_spec_undrained == count && !vk_spec_ready_n, "worker still pending");
        vk_pre_owner = (PGRAPHState *)(uintptr_t)1;
        unsigned before = reads;
        for (unsigned i = 0; i < 32; i++) vk_seed_step();
#ifndef NO_IDLE_ASSERT
        CHECK(reads - before == 32, "one bounded empty read per idle service");
#endif
        /* Completion arrives only after the final input owner was released. */
        for (unsigned i = 1; i <= count; i++) publish(i, i);
        vk_seed_step();
        CHECK(vk_spec_ready_n == count && !vk_spec_undrained, "delayed final publication adopted");
        CHECK(queued == count && freed == 1, "no requeue or producer resurrection");
        for (unsigned i = 1; i <= count; i++) {
            ShaderModuleCacheKey key = make_key(i);
            CHECK(vk_spec_track[i - 1].phase == VK_SPEC_ADOPTED, "state completion phase");
            ShaderSource *source = vk_spec_take_ready(&key, 17);
            CHECK(source == &sources[i - 1], "exact colliding key ownership transfer");
            CHECK(retro_atomic_load_relaxed_int(&source->refs) == 1, "last consumer reference retained");
            pgraph_vk_shader_source_unref(source);
        }
        CHECK(!vk_spec_ready_n && unrefs == count, "all final owners released once");
        before = reads;
        for (unsigned i = 0; i < 1024; i++) vk_seed_step();
#ifndef NO_IDLE_ASSERT
        CHECK(reads == before, "zero queue reads after final completion");
#endif
        CHECK(!pre_services, "no native preraster adoption for shader objects");
        vk_spec_undrained = 1; /* A canceled worker has no publication to adopt. */
        vk_spec_started = false;
        before = reads;
        vk_seed_step();
        CHECK(reads == before, "disabled worker touches no queue");
        CHECK(!pre_services, "cancellation does not invoke native prewarm");
        vk_spec_undrained = 0;
        vk_spec_started = true;
        vk_seed_step();
        CHECK(reads == before && !pre_services, "idle canceled state stays bounded");
    }
    reset();
    vk_spec_undrained = 1;
    vk_spec_track[0].hash = 1;
    vk_spec_track[0].phase = 1;
    vk_pre_owner = (PGRAPHState *)(uintptr_t)1;
    publish(1, 0);
    publish(2, 0);
    vk_seed_step();
    CHECK(vk_spec_ready_n == 2 && vk_spec_undrained == 1, "partial final state remains pending");
    publish(3, 1);
    vk_seed_step();
    CHECK(vk_spec_ready_n == 3 && !vk_spec_undrained, "last stage completes final state");
    for (unsigned i = 1; i <= 3; i++) {
        ShaderModuleCacheKey key = make_key(i);
        ShaderSource *source = vk_spec_take_ready(&key, 17);
        CHECK(source == &sources[i - 1], "split final state exact owners");
        pgraph_vk_shader_source_unref(source);
    }
    CHECK(!pre_services && unrefs == 3, "split state never invokes native service");
    retro_spsc_free(&vk_spec_out);
    puts("PASS seed completion: 8 delayed final batches plus split final state, 258 exact borrowed source owners, bounded idle, disabled worker");
}
