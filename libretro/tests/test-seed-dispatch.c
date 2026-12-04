/* SPDX-License-Identifier: GPL-2.0-or-later */
/* BASE FIXTURE */

/* OBSERVERS BEGIN */
static size_t dispatcher_copy_bytes;
static unsigned wrapped_records;
static bool queue_borrowed;
static const void *borrow_first, *borrow_second;
static size_t borrow_first_bytes, borrow_bytes;
static unsigned borrow_ready_before;
static size_t observed_begin(retro_spsc_t *queue, const void **first,
    size_t *first_bytes, const void **second, size_t bytes)
{
    CHECK(!dispatcher_scope || vk_spec_ready_n < VK_SPEC_READY,
          "free ready slot before queue lend");
    reads++;
    size_t result = retro_spsc_read_begin_pair(queue, first, first_bytes, second, bytes);
    if (dispatcher_scope && result) {
        CHECK(!queue_borrowed, "one scoped queue lend");
        queue_borrowed = true;
        borrow_first = *first; borrow_second = *second;
        borrow_first_bytes = *first_bytes;
        borrow_bytes = result;
        borrow_ready_before = vk_spec_ready_n;
        wrapped_records += result == sizeof(VkSpecDone) && *first_bytes < bytes;
    }
    return result;
}
static void observed_end(retro_spsc_t *queue, size_t bytes)
{
    if (dispatcher_scope) {
        CHECK(queue_borrowed, "matched consumer lend release");
        if (!bytes) {
            CHECK(borrow_bytes < sizeof(VkSpecDone) && vk_spec_ready_n == borrow_ready_before,
                  "short lend abandoned without publication");
        } else {
            CHECK(bytes == sizeof(VkSpecDone) && borrow_bytes == bytes, "only complete queue lends released");
            CHECK(vk_spec_ready_n == borrow_ready_before + 1, "final slot published before queue release");
            const VkSpecDone *done = &vk_spec_ready[vk_spec_ready_order[borrow_ready_before]];
            CHECK(!memcmp(done, borrow_first, borrow_first_bytes), "final first span exact before release");
            if (bytes > borrow_first_bytes)
                CHECK(!memcmp((const char *)done + borrow_first_bytes, borrow_second,
                              bytes - borrow_first_bytes), "final wrapped span exact before release");
        }
        queue_borrowed = false;
        borrow_first = borrow_second = NULL;
    }
    retro_spsc_read_end(queue, bytes);
}
static void *observed_copy(void *target, const void *source, size_t bytes)
{
    if (dispatcher_scope) {
        const VkSpecDone *final = &vk_spec_ready[vk_spec_ready_order[vk_spec_ready_n]];
        uintptr_t address = (uintptr_t)target, base = (uintptr_t)final;
        CHECK(address >= base && address - base <= sizeof(*final) &&
              bytes <= sizeof(*final) - (address - base), "copy directly into final ready slot");
        dispatcher_copy_bytes += bytes;
    }
    return memcpy(target, source, bytes);
}
#define retro_spsc_read_begin_pair observed_begin
#define retro_spsc_read_end observed_end
#define memcpy observed_copy
/* OBSERVERS END */

static PGRAPHVkState renderer;
static NV2AState device;
static void enter_pending(void)
{
    unsigned before_reads = reads, before_ready = vk_spec_ready_n;
    unsigned before_undrained = vk_spec_undrained, before_unref = unrefs;
    unsigned before_probes = phase_probes;
    size_t before_copy = dispatcher_copy_bytes;
    dispatcher_scope = true;
    pending_prefix(&device);
    dispatcher_scope = false;
    CHECK(vk_spec_ready_n - before_ready <= VK_SPEC_PENDING_WORDS, "per-invocation module cap");
    CHECK(before_undrained - vk_spec_undrained <= VK_SPEC_PENDING_STATES, "per-invocation state cap");
    CHECK(reads - before_reads <= VK_SPEC_PENDING_WORDS + 1, "bounded completion reads");
    CHECK(phase_probes - before_probes <= VK_SPEC_PENDING_STATES * ARRAY_SIZE(vk_spec_track), "bounded existing phase lookup");
    CHECK(unrefs == before_unref, "no ready owner retired under dispatcher");
    CHECK(!pre_services, "no native prewarm in dispatcher");
    CHECK(!queue_borrowed && !borrow_first && !borrow_second, "no queue lend escapes dispatcher");
    CHECK(dispatcher_copy_bytes - before_copy ==
          (vk_spec_ready_n - before_ready) * sizeof(VkSpecDone), "one final record copy");
}
static void dispatch_reset(void)
{
    reset();
    memset(vk_spec_track, 0, sizeof(vk_spec_track));
    memset(&renderer, 0, sizeof(renderer));
    renderer.shader_objects.enabled = true;
    device.pgraph.vk_renderer_state = &renderer;
    vk_pre_owner = &device.pgraph;
    phase_probes = 0;
}
static void release_all(void)
{
    unsigned count = vk_spec_ready_n;
    vk_spec_ready_clear();
    CHECK(!vk_spec_ready_n && unrefs == count, "final ready owners released");
}
int main(void)
{
    seed_completion_fixture();
    CHECK(retro_spsc_init(&vk_spec_out, 3 * VK_SPEC_RING * sizeof(VkSpecDone)), "dispatcher queue init");
    for (unsigned shape = 1; shape <= 3; shape++) {
        dispatch_reset();
        unsigned serial = 0;
        const unsigned states = 20;
        vk_spec_undrained = states;
        for (unsigned state = 1; state <= states; state++) {
            vk_spec_track[state - 1].hash = state;
            vk_spec_track[state - 1].phase = 1;
            unsigned stages = shape == 3 ? 1 + (state - 1) % 3 : shape;
            for (unsigned stage = 0; stage < stages; stage++)
                publish(++serial, stage + 1 == stages ? state : 0);
        }
        unsigned passes = 0;
        while (vk_spec_undrained) {
            unsigned before = vk_spec_ready_n;
            enter_pending();
            CHECK(vk_spec_ready_n > before, "FIFO progress for one-to-three-stage states");
            CHECK(++passes <= states, "bounded dispatcher progress");
            for (unsigned i = 0; i < vk_spec_ready_n; i++) {
                const VkSpecDone *done = &vk_spec_ready[vk_spec_ready_order[i]];
                CHECK(done->key.psh.state.combiner_control == i + 1 && done->spirv == &sources[i], "FIFO exact source owner");
            }
        }
        CHECK(vk_spec_ready_n == serial, "all stage records adopted");
        unsigned before = reads;
        for (unsigned i = 0; i < 128; i++) enter_pending();
        CHECK(reads == before, "zero idle queue reads");
        release_all();
    }

    /* Even an unterminated completion sequence cannot exceed the record cap. */
    dispatch_reset();
    vk_spec_undrained = 1;
    vk_spec_track[0].hash = 1; vk_spec_track[0].phase = 1;
    for (unsigned i = 1; i <= 13; i++) publish(i, 0);
    enter_pending();
    CHECK(vk_spec_ready_n == 12 && vk_spec_undrained == 1, "unterminated sequence is bounded");
    publish(14, 1);
    enter_pending();
    CHECK(vk_spec_ready_n == 14 && !vk_spec_undrained, "deferred tail makes progress");
    release_all();

    dispatch_reset();
    CHECK(!retro_spsc_read_avail(&vk_spec_out), "empty queue before wrap placement");
    size_t saved_mirror = vk_spec_out.mirror, saved_mask = vk_spec_out.mask;
    vk_spec_out.mirror = 0;
    vk_spec_out.mask = vk_spec_out.capacity - 1;
    size_t position = vk_spec_out.capacity - sizeof(VkSpecDone) / 2;
    retro_atomic_size_init(&vk_spec_out.head, position);
    retro_atomic_size_init(&vk_spec_out.tail, position);
    vk_spec_out.cached_head = vk_spec_out.cached_tail = position;
    vk_spec_undrained = 1;
    vk_spec_track[0].hash = 1; vk_spec_track[0].phase = 1;
    unsigned wrapped_before = wrapped_records;
    publish(1, 1);
    enter_pending();
    CHECK(wrapped_records == wrapped_before + 1 && vk_spec_ready_n == 1,
          "end-of-ring wrapped final owner");
    release_all();
    vk_spec_out.mirror = saved_mirror;
    vk_spec_out.mask = saved_mask;

    dispatch_reset();
    VkSpecDone partial = {0};
    partial.key = make_key(1); partial.key_hash = 17;
    partial.spirv = &sources[0]; partial.state_hash = 1;
    retro_atomic_int_init(&sources[0].refs, 1);
    vk_spec_undrained = 1;
    vk_spec_track[0].hash = 1; vk_spec_track[0].phase = 1;
    memset(&vk_spec_ready[vk_spec_ready_order[0]], 0xa5, sizeof(VkSpecDone));
    size_t empty_tail = retro_atomic_load_relaxed_size(&vk_spec_out.tail);
    enter_pending();
    CHECK(!vk_spec_ready_n && retro_atomic_load_relaxed_size(&vk_spec_out.tail) == empty_tail,
          "empty record remains unpublished and unconsumed");
    CHECK(retro_spsc_write_pair(&vk_spec_out, &partial, sizeof(partial) - 1, NULL, 0) == sizeof(partial) - 1,
          "partial publication fixture");
    size_t tail_before = retro_atomic_load_relaxed_size(&vk_spec_out.tail);
    size_t copy_before = dispatcher_copy_bytes;
    enter_pending();
    CHECK(!vk_spec_ready_n && vk_spec_undrained == 1 &&
          retro_atomic_load_relaxed_size(&vk_spec_out.tail) == tail_before &&
          dispatcher_copy_bytes == copy_before, "partial record remains unpublished and unconsumed");
    for (size_t i = 0; i < sizeof(VkSpecDone); i++)
        CHECK(((const unsigned char *)&vk_spec_ready[vk_spec_ready_order[0]])[i] == 0xa5,
              "partial record never touches final slot");
    CHECK(retro_spsc_write_pair(&vk_spec_out, (const char *)&partial + sizeof(partial) - 1, 1, NULL, 0) == 1,
          "complete partial record fixture");
    enter_pending();
    CHECK(vk_spec_ready_n == 1 && !vk_spec_undrained, "completed partial record transferred once");
    release_all();

    dispatch_reset();
    unsigned char *filler = calloc(vk_spec_out.capacity, 1);
    CHECK(filler, "framing fixture allocation");
    size_t occupied = vk_spec_out.capacity - sizeof(VkSpecDone) + 1;
    CHECK(retro_spsc_write_pair(&vk_spec_out, filler, occupied, NULL, 0) == occupied,
          "framing fixture queue pressure");
    size_t head_before = retro_atomic_load_relaxed_size(&vk_spec_out.head);
    retro_atomic_int_init(&sources[0].refs, 1);
    publication_fallback(&sources[0]);
    CHECK(retro_atomic_load_relaxed_size(&vk_spec_out.head) == head_before &&
          retro_atomic_load_relaxed_int(&sources[0].refs) == 0 && unrefs == 1,
          "fallback publication is all or zero");
    CHECK(retro_spsc_read(&vk_spec_out, filler, occupied) == occupied, "framing fixture cleanup");
    free(filler);

    /* A complete ready table must not retire an owner under PFIFO's lock. */
    dispatch_reset();
    for (unsigned i = 1; i <= VK_SPEC_READY; i++) {
        VkSpecDone done = {0};
        done.key = make_key(i);
        done.key_hash = 17;
        done.spirv = &sources[i - 1];
        retro_atomic_int_init(&done.spirv->refs, 1);
        vk_spec_ready_push(&done);
    }
    vk_spec_undrained = 1;
    vk_spec_track[0].hash = 1; vk_spec_track[0].phase = 1;
    publish(VK_SPEC_READY + 1, 0);
    publish(VK_SPEC_READY + 2, 1);
    unsigned before = reads;
    enter_pending();
    CHECK(reads == before && vk_spec_ready_n == VK_SPEC_READY && !unrefs, "full ready table defers optional work");
    ShaderModuleCacheKey first = make_key(1);
    ShaderSource *old = vk_spec_take_ready(&first, 17);
    CHECK(old == &sources[0], "ready slot lend ends at exact take");
    pgraph_vk_shader_source_unref(old);
    unsigned released = unrefs;
    enter_pending();
    CHECK(vk_spec_ready_n == VK_SPEC_READY && vk_spec_undrained == 1 && unrefs == released, "one free slot budgets one record");
    /* The existing full drain retains its separate eviction policy. */
    vk_spec_drain_words();
    CHECK(!vk_spec_undrained && unrefs == released + 1, "full drain retains eviction policy");
    vk_spec_ready_clear();
    CHECK(unrefs == VK_SPEC_READY + 2, "saturated finalization releases every owner");

    dispatch_reset();
    vk_spec_undrained = 1;
    vk_spec_track[0].hash = 1; vk_spec_track[0].phase = 1;
    publish(1, 0);
    publish(2, 0);
    enter_pending();
    CHECK(vk_spec_ready_n == 2 && vk_spec_undrained == 1, "partial state remains pending");
    publish(3, 1);
    enter_pending();
    CHECK(vk_spec_ready_n == 3 && !vk_spec_undrained, "late state tail completes");
    release_all();

    dispatch_reset();
    vk_spec_undrained = 4;
    for (unsigned i = 0; i < 4; i++) {
        unsigned slot = ARRAY_SIZE(vk_spec_track) - 4 + i;
        vk_spec_track[slot].hash = 10000 + i;
        vk_spec_track[slot].phase = 1;
        publish(i + 1, 10000 + i);
    }
    enter_pending();
    CHECK(phase_probes == 4090, "existing worst-position phase scans quantified");
    release_all();

    dispatch_reset();
    vk_spec_undrained = 1;
    publish(1, 1);
    renderer.shader_objects.enabled = false;
    before = reads;
    enter_pending();
    CHECK(reads == before && !vk_spec_ready_n, "classic route stays untouched");
    renderer.shader_objects.enabled = true;
    vk_spec_started = false;
    enter_pending();
    CHECK(reads == before && !vk_spec_ready_n, "disabled worker stays untouched");
    vk_spec_started = true;
    vk_spec_track[0].hash = 1; vk_spec_track[0].phase = 1;
    enter_pending();
    release_all();
    device.pgraph.vk_renderer_state = NULL;
    before = reads;
    enter_pending();
    CHECK(reads == before, "no owner survives renderer finalization");
    device.pgraph.vk_renderer_state = &renderer;
    enter_pending();
    CHECK(reads == before, "new empty renderer has no stale completion");
    retro_spsc_free(&vk_spec_out);
    puts("PASS dispatcher: per-call12 records/four states; one final record copy including wrap; no partial publish/read; no locked retirement; one-to-three-stage FIFO; saturated/disabled/finalized owners; existing phase cost bounded");
}
