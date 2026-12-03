/* Exercise the actual data-only helper. Optional argv[1] is a private USA XBE;
 * no game bytes are embedded in, or required for, the ordinary unit fixture. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../patches/doa3/xemu-doa3-fps.h"

static uint8_t memory[0xd00000];
static unsigned writes;
static unsigned reads;
static uint32_t failed_read;
static bool read_memory(void *opaque, uint32_t address, void *data, unsigned size)
{
    (void)opaque;
    reads++;
    if (address == failed_read || size > sizeof(memory) ||
        address > sizeof(memory) - size) return false;
    memcpy(data, memory + address, size);
    return true;
}
static bool read_page_memory(void *opaque, uint32_t address, void *data, unsigned size)
{
    if ((address & 4095) + size > 4096) return false;
    return read_memory(opaque, address, data, size);
}
static void write_memory(void *opaque, uint32_t address,
                         const void *data, unsigned size)
{
    (void)opaque;
    assert(address <= sizeof(memory) - size);
    writes++;
    memcpy(memory + address, data, size);
}
#ifdef DOA3_FMV_WRAPPER_TEST
static bool doa3_fps_validated;
static bool doa3_guest_read(void *opaque, uint32_t address, void *data, unsigned size)
{
    return read_memory(opaque, address, data, size);
}
#include "doa3-fmv-wrapper.inc"
#endif
static void store_u32(uint32_t address, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) memory[address + i] = value >> (8 * i);
}
static void set_command_marker(unsigned rate)
{
    store_u32(DOA3_COMMAND_SCALE_ADDRESS, doa3_command_scale_value(rate));
    memory[DOA3_COMMAND_AGE_LIMIT_ADDRESS] = doa3_command_age_limit(rate);
    memory[DOA3_COMMAND_AGE_LIMIT_ADDRESS + 1] = doa3_command_age_limit(rate) >> 8;
    for (unsigned i = 0; i < DOA3_COMMAND_SITES; i++) {
        memory[doa3_command_sib[i]] = rate == 90 || rate == 120 ? 0xc0 : 0x80;
        store_u32(doa3_command_magic[i], rate == 120 ? 0x38e38e39 : 0x2aaaaaab);
        memory[doa3_command_sib[i] + 1] = doa3_command_round(i, rate);
    }
    for (unsigned i = 0; i < DOA3_COMMAND_GATES; i++)
        memory[doa3_command_gates[i].address] = doa3_command_gate_value(i, rate);
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++) {
        uint32_t value = rate == 90 || rate == 120 ?
                         doa3_command_word_value(i, rate, true) : doa3_command_words[i].native;
        for (unsigned b = 0; b < doa3_command_words[i].size; b++)
            memory[doa3_command_words[i].address + b] = value >> (8 * b);
    }
}
/* Decode the operands actually emitted into the original multiply-high
 * sequence. Test boundaries against independently scaled native intervals. */
static unsigned command_threshold(unsigned site, unsigned ticks)
{
    unsigned multiplier = memory[doa3_command_sib[site]] == 0xc0 ? 9 : 5;
    int bias = (int8_t)memory[doa3_command_sib[site] + 1];
    uint32_t magic = doa3_fps_u32(memory + doa3_command_magic[site]);
    int64_t product = (int64_t)magic * ((int64_t)multiplier * ticks + bias);
    int32_t high = (int32_t)(product >> 32);
    return high + ((uint32_t)high >> 31);
}
static void test_command_boundaries(void)
{
    unsigned checks = 0;
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        set_command_marker(rate);
        assert(doa3_command_rate(read_memory, NULL) == rate);
        for (unsigned site = 0; site < DOA3_COMMAND_SITES; site++) {
            for (unsigned limit = 0; limit <= 255; limit++) {
                unsigned threshold = command_threshold(site, limit);
                unsigned expected = site >= 5 ? (limit ? (limit - 1) * rate / 60 + 1 : 0) :
                                    doa3_command_minimum[site] ? limit * rate / 60 :
                                    (limit * rate + 59) / 60;
                assert(threshold == expected);
                for (unsigned ticks = 1; ticks <= limit + 2; ticks++) {
                    for (unsigned phase = 0; phase < 2; phase++) {
                        unsigned elapsed = site >= 5 ?
                            1 + ((phase + ticks - 1) * rate + 59) / 60 - (phase * rate + 59) / 60 :
                            ((phase + ticks) * rate + 59) / 60 - (phase * rate + 59) / 60;
                        bool native = doa3_command_minimum[site] ? ticks >= limit : ticks <= limit;
                        bool selected = doa3_command_minimum[site] ?
                                        elapsed >= threshold : elapsed <= threshold;
                        assert(selected == native);
                        checks++;
                    }
                }
            }
        }
    }
    printf("PASS %u phase-aware command threshold boundaries\n", checks);
}
/* Execute only our small clamp stub. The original x87 converter's result
 * is supplied as EAX so this asset-free check runs on every host CPU. */
static uint32_t execute_metadata_clamp(uint32_t value)
{
    uint32_t pc = 0xa6b41;
    bool below_or_equal = false;
    for (unsigned instruction = 0; instruction < 8; instruction++) {
        switch (memory[pc]) {
        case 0xe8:
            assert(pc + 5 + (int32_t)doa3_fps_u32(memory + pc + 1) == 0x18db30);
            pc += 5;
            break;
        case 0x3d:
            below_or_equal = value <= doa3_fps_u32(memory + pc + 1);
            pc += 5;
            break;
        case 0x76:
            pc += 2 + (below_or_equal ? (int8_t)memory[pc + 1] : 0);
            break;
        case 0xeb:
            pc += 2 + (int8_t)memory[pc + 1];
            break;
        case 0x83:
            assert(memory[pc + 1] == 0xc8 && memory[pc + 2] == 0xff);
            value = UINT32_MAX;
            pc += 3;
            break;
        case 0xc3:
            return value;
        default:
            assert(false);
        }
    }
    assert(false);
    return 0;
}
static void test_metadata_clamp(void)
{
    set_command_marker(120);
    for (uint32_t value = 0; value < 131072; value++) {
        uint32_t actual = execute_metadata_clamp(value);
        assert((actual & 0xffff) == (value > 0xffff ? 0xffff : value));
    }
    assert(execute_metadata_clamp(UINT32_MAX) == UINT32_MAX);
    assert(execute_metadata_clamp(UINT32_C(0x80000000)) == UINT32_MAX);
    assert(doa3_command_age_limit(120) > 600 * 2);
    assert(doa3_command_age_limit(90) > 600 * 3 / 2);
    puts("PASS 131074 actual clamp-code results and long action-age caps");
}
static void set_tuple(unsigned rate, uint32_t step)
{
    memory[0x2fd55c] = memory[0x480d5e] = rate;
    store_u32(0x2fd558, step);
    store_u32(0x30a420, step);
    memory[0x48e613] = rate != 60;
    memory[0x85ceae] = 0;
    memory[0x3393bf] = memory[0x3393cb] = doa3_dash_window(rate);
    set_command_marker(rate);
}
static bool apply(unsigned fps)
{
    return doa3_fps_apply_verified(read_memory, write_memory, NULL, fps);
}
static void load_private_xbe(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    long length = ftell(file);
    assert(length > 0x1000 && !fseek(file, 0, SEEK_SET));
    uint8_t *xbe = malloc(length);
    assert(xbe && fread(xbe, 1, length, file) == (size_t)length);
    fclose(file);
    assert(!memcmp(xbe, "XBEH", 4));
    memcpy(memory + 0x10000, xbe, 0x1000);
    uint32_t sections = doa3_fps_u32(xbe + 0x120) - 0x10000;
    uint32_t count = doa3_fps_u32(xbe + 0x11c);
    assert(count <= 64 && sections <= (size_t)length - count * 56);
    for (unsigned i = 0; i < count; i++) {
        const uint8_t *section = xbe + sections + 56 * i;
        uint32_t address = doa3_fps_u32(section + 4);
        uint32_t offset = doa3_fps_u32(section + 12);
        uint32_t size = doa3_fps_u32(section + 16);
        assert(size <= sizeof(memory) && address <= sizeof(memory) - size);
        assert(size <= (size_t)length && offset <= (size_t)length - size);
        memcpy(memory + address, xbe + offset, size);
    }
    free(xbe);
}
static void test_round_wait(void)
{
    unsigned delay;
    const uint32_t task=0x5e5a28,fiber=0x200000,sp=0x210000;
    memory[0x480b70]=1;
    for(unsigned i=0;i<sizeof(doa3_wait_helpers)/sizeof(doa3_wait_helpers[0]);i++){
        memory[doa3_wait_helpers[i].address-1]=0xc3;
        memset(memory+doa3_wait_helpers[i].address,0x90,15);
    }
    for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++){
        memory[doa3_winner_helpers[i].address-1]=0xc3;
        memset(memory+doa3_winner_helpers[i].address,0x90,doa3_winner_helpers[i].size);
    }
    for(unsigned i=0;i<3;i++){
        memory[doa3_wait_callers[i].address-1]=0xe8;
        store_u32(doa3_wait_callers[i].address,doa3_wait_callers[i].original);
    }
    store_u32(task,1);store_u32(task+4,1);store_u32(task+8,fiber);store_u32(task+12,0x79ce0);
    store_u32(fiber+12,sp);store_u32(sp+20,0x9e560);store_u32(sp+32,0x9e595);store_u32(sp+40,task);
    const uint32_t pc[]={0x7951e,0,0x71714,0x71cb7};
    for(unsigned phase=0;phase<4;phase++){
        if(phase==1)continue;
        store_u32(0x4a0474,phase);store_u32(sp+48,pc[phase]);
        uint32_t remaining=phase==2?0x4a04dc:sp+(phase==0?12:44);
        for(unsigned n=0;n<302;n++)for(unsigned arg=1;arg<=2;arg++){
            store_u32(remaining,n);store_u32(sp+52,arg);
            assert(doa3_round_wait(read_memory,NULL,120,&delay)==(n>=1&&n<=300));assert(!delay);
            assert(!doa3_round_wait(read_memory,NULL,0,&delay)&&!delay);
        }
        store_u32(remaining,1);store_u32(sp+52,2);store_u32(task+4,2);
        Doa3WaitPlan plan;assert(doa3_wait_plan(read_memory,NULL,120,&plan));
        unsigned wait_bytes=0;for(unsigned i=0;i<plan.count;i++)wait_bytes+=plan.writes[i].size;
        assert(wait_bytes<=DOA3_WAIT_MAX_BYTES);if(phase==0)assert(wait_bytes==DOA3_WAIT_BYTES);if(phase==3)assert(wait_bytes==DOA3_WAIT_MAX_BYTES);
        assert(plan.count==(phase==0?37u:phase==3?sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0])+3u:3u));for(unsigned i=0;i<plan.count;i++)write_memory(NULL,plan.writes[i].address,plan.writes[i].bytes,plan.writes[i].size);
        assert(doa3_wait_plan(read_memory,NULL,120,&plan)&&plan.count==0);
        assert(doa3_wait_plan(read_memory,NULL,0,&plan)&&plan.count==4);
        wait_bytes=0;for(unsigned i=0;i<plan.count;i++)wait_bytes+=plan.writes[i].size;
        assert(wait_bytes==DOA3_WAIT_NATIVE_BYTES && wait_bytes<=DOA3_WAIT_BYTES);
        assert(!plan.writes[3].code&&plan.writes[3].address==task+4&&plan.writes[3].bytes[0]==1);
        for(unsigned i=0;i<plan.count;i++)write_memory(NULL,plan.writes[i].address,plan.writes[i].bytes,plan.writes[i].size);
        assert(doa3_wait_plan(read_memory,NULL,0,&plan)&&plan.count==0);
        /* Immutable helpers survive OFF and a paused instruction/return. */
        assert(!memcmp(memory+doa3_wait_helpers[0].address,doa3_wait_helpers[0].bytes,15));
    }
    store_u32(sp+48,0);assert(!doa3_round_wait(read_memory,NULL,120,&delay)&&!delay);
    store_u32(task+8,UINT32_MAX);assert(!doa3_round_wait(read_memory,NULL,120,&delay)&&!delay);writes=0;

}
static bool read_command_fixture(void *opaque, uint32_t a, void *b, unsigned n)
{
    return read_memory(opaque, a & 0x7fffffff, b, n);
}
static void store_u16(uint32_t a, unsigned v)
{
    memory[a] = v; memory[a + 1] = v >> 8;
}
static void set_command_state_fixture(unsigned rate, bool legacy)
{
    set_tuple(rate, rate == 120 ? 0x3f000000 : rate == 90 ? 0x3f2aaaab : 0x3f800000);
    if (!legacy) return;
    for (unsigned i = 12; i < DOA3_COMMAND_WORDS; i++)
        for (unsigned b = 0; b < doa3_command_words[i].size; b++)
            memory[doa3_command_words[i].address + b] = doa3_command_words[i].native >> (8 * b);
    for (unsigned i = 25; i < DOA3_COMMAND_GATES; i++)
        memory[doa3_command_gates[i].address] = doa3_command_gate_value(i, 60);
    memory[doa3_command_sib[5] + 1] = memory[doa3_command_sib[6] + 1] = 0;
    store_u16(DOA3_COMMAND_AGE_LIMIT_ADDRESS, 999);
    store_u32(DOA3_COMMAND_SCALE_ADDRESS, 0x90909090);
}

static void test_command_state(void)
{
    const uint32_t cache[3] = {0x3c258c, 0x3c2398, 0x3c2384};
    const unsigned native[3] = {10, 2, 13};
    unsigned checks = 0;
    for (unsigned from = 60; from <= 120; from += 30)
    for (unsigned legacy = 0; legacy <= (from != 60); legacy++)
    for (unsigned to = 60; to <= 120; to += 30)
    for (unsigned phase = 0; phase < 3; phase++)
    for (unsigned elapsed = 0; elapsed < 4; elapsed++) {
        set_command_state_fixture(from, legacy);
        assert(doa3_command_rate(read_memory, NULL) == from);
        store_u16(0x3c2580, 1); store_u16(0x3c2582, 0x401e);
        store_u16(0x484c76, 1); store_u16(0x484cde, 0x401e);
        memset(memory + 0x3c23e8, 0, 0x104);
        memory[0x484c4b] = 0;
        memory[0x484c7b] = 3; memory[0x484ce3] = 9;
        store_u32(0x4889bc, 0x800f0000);
        store_u32(0xf0050, 0x800f1000); store_u32(0xf0054, 0x800f1018);
        for (unsigned j = 0; j < 3; j++) {
            store_u16(0xf100c + 2 * j, native[j]);
            store_u16(cache[j], doa3_command_duration(native[j], from, legacy));
        }
        unsigned total = doa3_command_duration(native[phase], from, legacy);
        if (elapsed > total) continue;
        store_u16(0x3c2558, total - elapsed);
        memory[0x484c81] = memory[0x3c257c] = phase;
        Doa3CommandStatePlan plan;
        assert(doa3_command_state_plan(read_command_fixture, NULL, to, &plan));
        if (from == to && !legacy) { assert(!plan.count); continue; }
        unsigned prefix = from != to ? 36 : 0;
        assert(plan.count == prefix + 4);
        unsigned fresh = (native[phase] * to + 30) / 60;
        unsigned passed = (elapsed * to + from / 2) / from;
        assert(plan.writes[prefix].address == 0x3c2558);
        assert(plan.writes[prefix].value == (fresh > passed ? fresh - passed : 0));
        doa3_command_state_apply(write_memory, NULL, &plan);
        for (unsigned j = 0; j < 3; j++)
            assert((unsigned)(memory[cache[j]] | memory[cache[j] + 1] << 8) == (native[j] * to + 30) / 60);
        checks++;
    }
    /* Scene-reset aliases retain parser-owned history units. A stale dash
     * key without a complete reset/timer tuple is insufficient evidence. */
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        unsigned domain; bool alias;
        set_command_state_fixture(rate, false);
        memory[0x2fd55c] = 60;
        assert(doa3_command_domain(read_memory, NULL, &domain, &alias));
        assert(domain == rate && alias);
        memory[0x2fd55c] = rate == 90 ? 120 : 90;
        assert(!doa3_command_domain(read_memory, NULL, &domain, &alias));
        set_command_state_fixture(60, false);
        memory[0x3393bf] = memory[0x3393cb] = rate == 90 ? 29 : 38;
        assert(!doa3_command_domain(read_memory, NULL, &domain, &alias));
        uint32_t step = rate == 90 ? 0x3f2aaaab : 0x3f000000;
        store_u32(0x30a420, step);
        assert(doa3_command_domain(read_memory, NULL, &domain, &alias));
        assert(domain == rate && alias);
        store_u32(0x2fd558, step); memory[0x48e613] = 1;
        assert(doa3_command_domain(read_memory, NULL, &domain, &alias));
        assert(domain == rate && alias);
        store_u32(0x2fd558, 0x3f800000); store_u32(0x30a420, 0x3f800000);
        memory[0x48e613] = 0; memory[0x480d5e] = rate;
        assert(doa3_command_domain(read_memory, NULL, &domain, &alias));
        assert(domain == rate && alias);
    }
    /* A single matching field cannot authorize a mixed three-field cache;
     * signed expired countdowns retain their elapsed time rather than clamp. */
    set_command_state_fixture(120, true);
    store_u16(0x3c2580, 1); store_u16(0x484c76, 1);
    memory[0x484c7b] = 3; memory[0x484ce3] = 9;
    store_u32(0x4889bc, 0x800f0000);
    store_u32(0xf0050, 0x800f1000); store_u32(0xf0054, 0x800f1018);
    for (unsigned j = 0; j < 3; j++) {
        store_u16(0xf100c + 2*j, native[j]);
        store_u16(cache[j], doa3_command_duration(native[j], 120, true));
    }
    memory[0x484c81] = memory[0x3c257c] = 2;
    store_u16(0x3c2558, (uint16_t)-3);
    Doa3CommandStatePlan expired;
    assert(doa3_command_state_plan(read_command_fixture, NULL, 60, &expired));
    assert(expired.writes[36].value == 8); /* 13 - (7-(-3))/2 */
    store_u16(cache[1], native[1]);
    assert(!doa3_command_state_plan(read_command_fixture, NULL, 60, &expired));
    set_command_state_fixture(120, true);
    /* Actual capture: legacy120 recovery7 with5 remaining becomes26/24. */
    memory[0x2fd55c] = 120; memory[0x48e613] = 1;
    store_u32(0xa7115, 0x2fd558);
    for (unsigned j = 0; j < 3; j++) store_u16(cache[j], (native[j] + 1) / 2);
    memory[0x484c81] = memory[0x3c257c] = 2; store_u16(0x3c2558, 5);
    Doa3CommandStatePlan plan;
    assert(doa3_command_state_plan(read_command_fixture, NULL, 120, &plan));
    assert(plan.count == 4 && plan.writes[0].value == 24);
    /* Unproven cache content fails before the caller can apply any write. */
    store_u16(cache[1], 23);
    assert(!doa3_command_state_plan(read_command_fixture, NULL, 120, &plan));
    store_u16(cache[1], 1); failed_read = 0xf1010;
    assert(!doa3_command_state_plan(read_command_fixture, NULL, 120, &plan));
    failed_read = 0;
    memory[0x3c257c] = 1;
    assert(doa3_command_state_plan(read_command_fixture, NULL, 120, &plan));
    assert(plan.count == 3); /* The guest reloads a changed phase itself. */
    memory[0x484c7b] = 1; store_u16(cache[1], 23);
    assert(doa3_command_state_plan(read_command_fixture, NULL, 120, &plan) && !plan.count);
    assert(doa3_command_state_plan(read_command_fixture, NULL, 90, &plan) && plan.count == 36);
    memory[0x484c7b] = 3;
    store_u16(0x3c2580, 0); store_u16(0x3c2582, 0);
    for (unsigned from = 60; from <= 120; from += 30)
    for (unsigned to = 60; to <= 120; to += 30) {
        if (from == to) continue;
        set_command_state_fixture(from, false);
        memset(memory + 0x3c23e8, 0, 0x104);
        memory[0x3c2468] = memory[0x3c24ea] = 7;
        for (unsigned p = 0; p < 2; p++) {
            uint32_t ring = 0x3c23e8 + p * 0x82;
            for (unsigned i = 0; i < 16; i++) {
                store_u16(ring + i * 8, i % 4);
                for (unsigned j = 2; j < 8; j++) memory[ring + i * 8 + j] = i * 8 + j;
            }
        }
        store_u16(0x3c2590, 0); store_u16(0x3c2592, 1);
        store_u16(0x3c2390, 2); store_u16(0x3c2392, 999);
        assert(doa3_command_state_plan(read_command_fixture, NULL, to, &plan));
        assert(plan.count == 36);
        doa3_command_state_apply(write_memory, NULL, &plan);
        for (unsigned p = 0; p < 2; p++) {
            uint32_t ring = 0x3c23e8 + p * 0x82;
            unsigned elapsed = 0, previous = 0;
            for (unsigned back = 0; back < 16; back++) {
                unsigned i = (23 - back) & 15, observed = 0;
                elapsed += i % 4;
                unsigned boundary = (elapsed * to + from / 2) / from;
                assert(doa3_command_read16(read_command_fixture, NULL, ring + i * 8, &observed));
                assert(observed == boundary - previous); previous = boundary;
                for (unsigned j = 2; j < 8; j++) assert(memory[ring + i * 8 + j] == i * 8 + j);
            }
            assert(memory[ring + 128] == 7);
        }
        assert(memory[0x3c2590] == 0 && memory[0x3c2592] == 1);
        unsigned current = 0;
        assert(doa3_command_read16(read_command_fixture, NULL, 0x3c2390, &current) && current >= 2);
    }
    /* Recognize complete historical layouts; reject mixed owned arithmetic. */
    const struct { unsigned words, gates; } old[] = {
        {12,25}, {27,28}, {57,28}, {61,28}, {155,28}, {170,36},
    };
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        for (unsigned profile = 0; profile < sizeof(old) / sizeof(old[0]); profile++) {
            set_command_marker(rate);
            for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
                for (unsigned b = 0; b < doa3_command_words[i].size; b++)
                    memory[doa3_command_words[i].address + b] = doa3_command_words[i].wide >> (8*b);
            memory[doa3_command_sib[5] + 1] = memory[doa3_command_sib[6] + 1] = 0;
            for (unsigned i = old[profile].words; i < DOA3_COMMAND_WORDS; i++)
                for (unsigned b = 0; b < doa3_command_words[i].size; b++)
                    memory[doa3_command_words[i].address + b] = doa3_command_words[i].native >> (8 * b);
            for (unsigned i = old[profile].gates; i < DOA3_COMMAND_GATES; i++)
                memory[doa3_command_gates[i].address] = doa3_command_gate_value(i, 60);
            if (old[profile].words == 12) {
                store_u16(DOA3_COMMAND_AGE_LIMIT_ADDRESS, 999);
                store_u32(DOA3_COMMAND_SCALE_ADDRESS, 0x90909090);
            }
            assert(doa3_command_rate(read_memory, NULL) == rate);
            memory[doa3_command_sib[0]] ^= 1;
            assert(!doa3_command_rate(read_memory, NULL));
            memory[doa3_command_sib[0]] ^= 1;
            doa3_command_apply(read_memory, write_memory, NULL, rate, rate);
            assert(doa3_command_rate(read_memory, NULL) == rate);
            assert(doa3_command_words_profile(read_memory, NULL, rate, DOA3_COMMAND_WORDS));
            assert(doa3_command_gates_profile(read_memory, NULL, rate, DOA3_COMMAND_GATES));
            assert(doa3_command_age_limit_match(read_memory, NULL, rate));
            assert(doa3_command_rounds_current(read_memory, NULL, rate));
        }
    }
    /* Upgrade the complete two-tick grace epoch; reject mixed helper modes. */
    set_command_marker(120);
    for (unsigned i = 0; i < DOA3_COMMAND_WORDS; i++)
        for (unsigned b = 0; b < doa3_command_words[i].size; b++)
            memory[doa3_command_words[i].address+b] =
                (i < 182 ? doa3_command_words[i].wide : doa3_command_words[i].native) >> (8*b);
    memory[0x20426] = memory[0x20722] = 4;
    memory[0x20418] = memory[0x20714] = 1;
    assert(doa3_command_rate(read_memory, NULL) == 120);
    doa3_command_apply(read_memory, write_memory, NULL, 120, 120);
    assert(doa3_command_words_profile(read_memory, NULL, 120, DOA3_COMMAND_WORDS));
    assert(memory[0x1eabf] == 3 && memory[0x20426] == 5);
    memory[0x59b68] = 0x66;
    assert(!doa3_command_rate(read_memory, NULL));
    set_command_marker(120);
    doa3_command_apply(read_memory, write_memory, NULL, 120, 60);
    assert(doa3_command_rate(read_memory, NULL) == 60);
    assert(memory[0x59b68] == 0x80 && memory[0x1eabf] == 0);
    printf("PASS %u typed live action-cache migrations,6 history envelopes and ownership controls\n", checks);
}

static void test_command_page_metadata(void)
{
    static const struct { uint32_t address; unsigned size; } spans[] = {
#define DOA3_COMMAND_PURE(address, size, hash) {address, size},
#include "../../patches/doa3/xemu-doa3-command-pure.inc"
#undef DOA3_COMMAND_PURE
        {0x11fd0, 48},
        {0x12000, 128},
        {0x12080, 128},
        {0x12100, 128},
        {0x12180, 37},
        {0x121b0, 128},
        {0x12230, 48},
    };
    for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
        assert(spans[i].size && spans[i].size <= 128);
        assert((spans[i].address & 4095) + spans[i].size <= 4096);
    }
    uint8_t bytes[6] = {0xaa, 0xbb, 0, 0, 0xcc, 0xdd};
    doa3_command_canonical_field(bytes + 2, 0x1000, 2, 0xffe, 0x11223344, 4);
    assert(bytes[0] == 0xaa && bytes[1] == 0xbb && bytes[2] == 0x22 &&
           bytes[3] == 0x11 && bytes[4] == 0xcc && bytes[5] == 0xdd);
    puts("PASS bounded pure-code page metadata and partial-field canonicalization");
}

int main(int argc, char **argv)
{
    assert(argc == 1 || argc == 2);
    test_round_wait();
    /* Independent published FNV-1a vectors; checks unsigned wrap and byte order. */
    assert(doa3_fps_fingerprint((const uint8_t *)"", 0) == UINT64_C(0xcbf29ce484222325));
    assert(doa3_fps_fingerprint((const uint8_t *)"hello", 5) == UINT64_C(0xa430d84680aabd0b));
    const uint8_t encoded[] = {0x78, 0x56, 0x34, 0x12};
    assert(doa3_fps_u32(encoded) == 0x12345678);
    assert(!doa3_fps_supported(read_memory, NULL));
    assert(!doa3_fps_apply(read_memory, write_memory, NULL, 120) && !writes);
    /* Read the game's actual session flag, independent of scene and audio.
     * Real-time intros can have arbitrary scene/actor state with no movie. */
    bool active = true;
    store_u32(0x5e597c, 0);
    memory[0x480b70] = 2;
    memory[0x4a0474] = 7;
    store_u32(0x4be420, 0x12345678);
    unsigned initial_writes = writes;
    unsigned before_reads = reads;
    assert(doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    assert(reads == before_reads + 1);
    store_u32(0x5e597c, 1);
    memory[0x480b70] = 0;
    memory[0x4a0474] = 0;
    assert(doa3_fmv_active_verified(read_memory, NULL, &active) && active);
    store_u32(0x5e597c, 0);
    assert(doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    const uint32_t invalid_flags[] = {2, 0x100, 0x10000, 0x1000000, UINT32_MAX};
    for (unsigned i = 0; i < sizeof(invalid_flags) / sizeof(invalid_flags[0]); i++) {
        store_u32(0x5e597c, invalid_flags[i]);
        active = true;
        assert(!doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    }
    store_u32(0x5e597c, 1);
    failed_read = 0x5e597c;
    active = true;
    assert(!doa3_fmv_active_verified(read_memory, NULL, &active) && !active);
    failed_read = 0;
    for (unsigned index = 0; index < 5; index++) {
        uint32_t camera = 0x3c29c0 + index * 0xcc0;
        store_u32(0x3c7ed8, index);
        for (unsigned phase = 0; phase <= 6; phase++) {
            store_u32(0x4a0474, phase);
            memory[0x480b70] = 1;
            memory[camera + 0xaf4] = 1;
            memory[camera + 0xaf7] = 4;
            store_u32(camera + 0x73c, 0x24f6e4);
            store_u32(camera + 0x7fc, 60);
            store_u32(camera + 0x800, 18);
            memory[camera + 0x806] = 0;
            memory[camera + 0x807] = 0;
            assert(doa3_native_scene_verified(read_memory, NULL, &active));
            assert(!active);
        }
        store_u32(0x4a0474, 0);
        memory[camera + 0x806] = 1;
        assert(doa3_native_scene_verified(read_memory, NULL, &active) && active);
        memory[camera + 0x806] = 0;
        memory[camera + 0xaf7] = 3;
        assert(doa3_native_scene_verified(read_memory, NULL, &active) && !active);
        memory[camera + 0xaf7] = 4;
        memory[camera + 0xb02] = 1;
        assert(doa3_native_scene_verified(read_memory, NULL, &active) && active);
        memory[camera + 0xb02] = 0;
        store_u32(camera + 0x73c, 0x259eb0);
        assert(doa3_native_scene_verified(read_memory, NULL, &active) && !active);
        store_u32(camera + 0x73c, 0x24fa7c);
        assert(doa3_native_scene_verified(read_memory, NULL, &active) && !active);
        memory[camera + 0x806] = 1;
        assert(doa3_native_scene_verified(read_memory, NULL, &active) && active);
        memory[camera + 0x806] = 0;
        memory[camera + 0xaf4] = 0;
    }
    memory[0x480b70] = 2;
    assert(writes == initial_writes);
    store_u32(0x5e597c, 0);
#ifdef DOA3_FMV_WRAPPER_TEST
    before_reads = reads;
    assert(!xemu_doa3_get_fmv_active(&active) && !active && reads == before_reads);
    doa3_fps_validated = true;
    assert(xemu_doa3_get_fmv_active(&active) && !active && reads == before_reads + 1);
    store_u32(0x5e597c, 1);
    before_reads = reads;
    assert(xemu_doa3_get_fmv_active(&active) && active && reads == before_reads + 1);
    doa3_fps_validated = false;
    before_reads = reads;
    assert(!xemu_doa3_get_fmv_active(&active) && !active && reads == before_reads);
    assert(writes == initial_writes);
    store_u32(0x5e597c, 0);
#endif
    printf("PASS decoded-movie session start/stop, real-time/audio separation and invalid/read refusals\n");
    for (unsigned state = 0; state < 5; state++) {
        memory[0x480b70] = state;
        assert(doa3_native_scene_verified(read_memory, NULL, &active));
        assert(active == (state == 2));
    }
    memory[0x480b70] = 5;
    assert(!doa3_native_scene_verified(read_memory, NULL, &active) && !active);
    memory[0x480b70] = 2;
    failed_read = 0x480b70;
    assert(!doa3_native_scene_verified(read_memory, NULL, &active) && !active);
    failed_read = 0;
#ifdef DOA3_FMV_WRAPPER_TEST
    doa3_fps_validated = false;
    assert(!xemu_doa3_get_native_scene(&active) && !active);
    doa3_fps_validated = true;
    assert(xemu_doa3_get_native_scene(&active) && active);
    doa3_fps_validated = false;
#endif
    /* Stale phase bytes outside battle state cannot select this route.
     * During state1 use the complete32-bit phase, not its low byte. */
    for (unsigned state = 0; state < 5; state++) {
        memory[0x480b70] = state;
        for (unsigned phase = 0; phase < 7; phase++) {
            store_u32(0x4a0474, phase);
            before_reads = reads;
            assert(doa3_round_transition_verified(read_memory, NULL, &active));
            assert(active == (state == 1 && phase != 1));
            assert(reads - before_reads == (state == 1 ? 2 : 1));
        }
        if (state != 1) {
            store_u32(0x4a0474, UINT32_MAX);
            assert(doa3_round_transition_verified(read_memory, NULL, &active) && !active);
        }
    }
    memory[0x480b70] = 1;
    const uint32_t invalid_phases[] = {7, 0x100, 0x101, 0x10000, UINT32_MAX};
    for (unsigned i = 0; i < sizeof(invalid_phases) / sizeof(invalid_phases[0]); i++) {
        store_u32(0x4a0474, invalid_phases[i]);
        assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    }
    store_u32(0x4a0474, 0);
    failed_read = 0x4a0474;
    assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    failed_read = 0x480b70;
    assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    failed_read = 0;
    memory[0x480b70] = 5;
    assert(!doa3_round_transition_verified(read_memory, NULL, &active) && !active);
    memory[0x480b70] = 1;
    assert(writes == initial_writes);
#ifdef DOA3_FMV_WRAPPER_TEST
    before_reads = reads;
    assert(!xemu_doa3_get_round_transition(&active) && !active && reads == before_reads);
    doa3_fps_validated = true;
    assert(xemu_doa3_get_round_transition(&active) && active && reads == before_reads + 2);
    doa3_fps_validated = false;
#endif
    /* A high-rate save is canonicalized before native transition service;
     * interactive phase1 resumes selected speed and never toggles per frame. */
    for (unsigned selected = 90; selected <= 120; selected += 30) {
        set_tuple(selected, selected == 90 ? 0x3f2aaaab : 0x3f000000);
        for (unsigned phase = 0; phase < 7; phase++) {
            store_u32(0x4a0474, phase);
            assert(doa3_round_transition_verified(read_memory, NULL, &active));
            assert(apply(active ? 0 : selected));
            assert(memory[0x2fd55c] == (active ? 60 : selected));
            unsigned before = writes;
            assert(apply(active ? 0 : selected) && writes == before);
        }
    }
    printf("PASS battle phase domain, stale/invalid/read guards and loaded transition normalization\n");
    Doa3FishClock fish;
    for (unsigned from = 60; from <= 120; from += 30) {
        for (unsigned to = 0; to <= 120; to += 30) {
            if (to == 30) continue;
            unsigned next = to ? to : 60;
            for (unsigned i = 0; i < 18; i++)
                store_u32(0x3a1220 + 4 * i, doa3_fish_duration(i, from));
            store_u32(0x3a140c, 0);
            store_u32(0x3a1410, 200 * from / 60);
            store_u32(0x3a1414, 500 * from / 60);
            memory[0x48e611] = 0;
            memory[0x484d74] = 0x48;
            for (unsigned i = 0; i < 3; i++) {
                unsigned a = 0x8fa7a8 + 68 * i;
                memset(memory + a, 0, 68);
                store_u32(a, 0x3a1280);
                memory[a + 65] = 1;
                memory[a + 58] = 53 * from / 60;
            }
            assert(doa3_fish_values(read_memory, NULL, &fish) && fish.rate == from);
            doa3_fish_apply(write_memory, NULL, to, &fish);
            assert(doa3_fish_values(read_memory, NULL, &fish) && fish.rate == next);
            for (unsigned i = 0; i < 3; i++)
                assert(fish.age[i] == (53 * from / 60) * next / from);
            unsigned before = writes;
            doa3_fish_apply(write_memory, NULL, to, &fish);
            assert(writes == before);
        }
    }
    /* Restore baseline for all following fixture/private identity controls. */
    assert(doa3_fish_values(read_memory, NULL, &fish));
    doa3_fish_apply(write_memory, NULL, 0, &fish);
    memory[0x484d74] = 0;
    store_u32(0x3a1220, 101);
    assert(!doa3_fish_values(read_memory, NULL, &fish));
    store_u32(0x3a1220, 100);
    assert(doa3_fish_values(read_memory, NULL, &fish));
    memory[0x484d74] = 0x48;
    for (unsigned fault = 0; fault < 6; fault++) {
        unsigned a = 0x8fa7a8;
        memset(memory + a, 0, 68);
        store_u32(a, 0x3a1280);
        memory[a + 65] = 1;
        if (fault == 0) store_u32(a, 0x12345678);
        if (fault == 1) memory[a + 56] = 6;
        if (fault == 2) memory[a + 58] = 101;
        if (fault == 3) memory[a + 65] = 2;
        if (fault == 4) failed_read = a;
        if (fault == 5) failed_read = 0x3a140c;
        assert(!doa3_fish_values(read_memory, NULL, &fish));
        failed_read = 0;
    }
    memory[0x484d74] = 0;
    printf("PASS aquarium path clocks, saved tables, phase continuity and idempotent OFF\n");
    Doa3WaveClock wave;
    store_u32(0x1048af, 10);
    memory[0x48e611] = 0;
    memory[0x484d74] = 0;
    assert(doa3_wave_values(read_memory, NULL, &wave) && !wave.active);
    const uint32_t arena_words[8] = {0x20, 0x8800, 0x18850, 0x2401c,
                                    0x28630, 0x3c160, 0x3de40, 0x40554};
    const uint32_t arena = 0x900000;
    for (unsigned i = 0; i < 8; i++) store_u32(arena + i * 4, arena_words[i]);
    store_u32(0x488a3c, arena);
    store_u32(arena + 0x40554, DOA3_WAVE_POINTS);
    store_u32(0x87cd08, 0x3e970a3d);
    memory[0x484d74] = 0x40;
    memory[0x8774d0] = 1;
    for (unsigned from = 0; from < 3; from++) {
        for (unsigned to = 0; to < 4; to++) {
            for (unsigned i = 0; i < 3; i++)
                store_u32(0x87cd0c + i * 4, doa3_wave_coefficients[from][i]);
            store_u32(0x1048af, 10 + from * 5);
            assert(doa3_wave_values(read_memory, NULL, &wave) && wave.active);
            assert(wave.rate == 60 + from * 30 && wave.base == arena + 0x28630);
            unsigned selected = to ? 30 + to * 30 : 0;
            doa3_wave_apply_controls(write_memory, NULL, selected, &wave);
            assert(doa3_wave_values(read_memory, NULL, &wave));
            unsigned rate = selected ? selected : 60;
            assert(wave.rate == rate && wave.interval == rate / 6);
            unsigned before = writes;
            doa3_wave_apply_controls(write_memory, NULL, selected, &wave);
            assert(writes == before);
            float value = doa3_wave_velocity(-1.5f, 60 + from * 30, rate);
            assert(isfinite(value));
            assert(fabs((double)value * rate - -1.5 * (60 + from * 30)) < 0.00001);
        }
    }
    for (unsigned fault = 0; fault < 6; fault++) {
        for (unsigned i = 0; i < 3; i++) store_u32(0x87cd0c + i * 4, doa3_wave_coefficients[0][i]);
        store_u32(0x1048af, 10);
        store_u32(arena + 0x40554, DOA3_WAVE_POINTS);
        if (fault == 0) store_u32(0x1048af, 11);
        if (fault == 1) store_u32(0x87cd10, 0x7fc00000);
        if (fault == 2) store_u32(arena + 0x40554, DOA3_WAVE_POINTS + 1);
        if (fault == 3) failed_read = arena;
        if (fault == 4) failed_read = 0x1048af;
        if (fault == 5) failed_read = 0x87cd08;
        assert(!doa3_wave_values(read_memory, NULL, &wave));
        failed_read = 0;
    }
    memory[0x484d74] = 0;
    store_u32(0x1048af, 10);
    wave.active = false;
    wave.interval = 20;
    store_u32(0x1048af, 20);
    doa3_wave_apply_controls(write_memory, NULL, 120, &wave);
    assert(doa3_fps_u32(memory + 0x1048af) == 10);
    printf("PASS bounded wave metadata, saved coefficients, OFF and velocity-domain controls\n");
    unsigned checks = 0;
    const unsigned modes[] = {0, 60, 90, 120};
    for (unsigned repeat = 0; repeat < 256; repeat++) {
        for (unsigned from = 0; from < 4; from++) {
            for (unsigned to = 0; to < 4; to++) {
                /* Recreate state with no host backup, as on a fresh process. */
                set_tuple(60, 0x3f800000);
                assert(apply(modes[from]) && apply(modes[to]));
                unsigned fps = modes[to] ? modes[to] : 60;
                uint32_t step = fps == 60 ? 0x3f800000 :
                                fps == 90 ? 0x3f2aaaab : 0x3f000000;
                assert(memory[0x2fd55c] == fps && memory[0x480d5e] == fps);
                assert(memory[0x48e613] == (fps != 60));
                assert(memory[0x3393bf] == doa3_dash_window(fps));
                assert(memory[0x3393cb] == doa3_dash_window(fps));
                assert(doa3_fps_u32(memory + 0x2fd558) == step);
                assert(doa3_fps_u32(memory + 0x30a420) == step);
                unsigned before = writes;
                uint8_t prior[6] = {memory[0x2fd55c], memory[0x480d5e],
                    memory[0x48e613], memory[0x85ceae], memory[0x2fd55b], memory[0x30a423]};
                assert(doa3_fps_ready_verified(read_memory, NULL) && writes == before);
                assert(prior[0] == memory[0x2fd55c] && prior[1] == memory[0x480d5e] &&
                    prior[2] == memory[0x48e613] && prior[3] == memory[0x85ceae] &&
                    prior[4] == memory[0x2fd55b] && prior[5] == memory[0x30a423]);
                assert(apply(modes[to]) && writes == before);
                checks++;
            }
        }
    }
    const uint32_t data[] = {0x2fd55c, 0x480d5e, 0x2fd558, 0x30a420, 0x48e613, 0x85ceae,
                             0x3393bf, 0x3393cb, 0x1b6bf, 0x1b6c2, 0x1b6fb, 0x1b6fe};
    for (unsigned i = 0; i < sizeof(data) / sizeof(data[0]); i++) {
        set_tuple(60, 0x3f800000);
        failed_read = data[i];
        unsigned before = writes;
        assert(!apply(120) && writes == before);
        failed_read = 0;
        checks++;
    }
    set_tuple(50, 0x3f99999a);
    unsigned before = writes;
    assert(!apply(120) && writes == before);
    set_tuple(60, 0x3f800000);
    store_u32(0x30a420, 0x3e800000);
    assert(!apply(120) && writes == before);
    set_tuple(60, 0x3f800000);
    memory[0x480d5e] = 50;
    assert(!apply(120) && writes == before);
    set_tuple(60, 0x3f800000);
    assert(!apply(75) && writes == before);
    for (unsigned rate = 90; rate <= 120; rate += 30) {
        set_tuple(rate, rate == 90 ? 0x3f2aaaab : 0x3f000000);
        store_u32(0x30a420, 0x3e800001);
        before = writes;
        assert(!apply(rate) && writes == before + 5 + 3 * DOA3_COMMAND_SITES + DOA3_COMMAND_GATES + DOA3_COMMAND_WORDS + 2);
        assert(memory[0x2fd55c] == 60 && memory[0x480d5e] == 60);
        assert(memory[0x48e613] == 0);
        assert(doa3_fps_u32(memory + 0x2fd558) == 0x3f800000);
        assert(doa3_fps_u32(memory + 0x30a420) == 0x3e800001);
        before = writes;
        assert(!apply(rate) && writes == before);
    }
    set_tuple(120, 0x3f000000);
    memory[0x48e613] = 0;
    before = writes;
    assert(apply(120) && writes == before + 1 && memory[0x48e613] == 1);
    memory[0x48e613] = 2;
    before = writes;
    assert(!apply(60) && writes == before);
    set_tuple(60, 0x3f800000);
    memory[0x48e613] = 1;
    assert(!apply(120) && writes == before);
    unsigned phases = 0;
    for (unsigned from = 60; from <= 120; from += 30) {
        for (unsigned phase = 0; phase < from; phase++) {
            for (unsigned to = 60; to <= 120; to += 30) {
                set_tuple(from, from == 60 ? 0x3f800000 :
                                from == 90 ? 0x3f2aaaab : 0x3f000000);
                memory[0x85ceae] = phase;
                memory[0x484c33] = 40;
                assert(apply(to));
                unsigned result = memory[0x85ceae];
                assert(result == phase * to / from && result < to);
                /* Fractional elapsed time may lose less than one destination
                 * tick; seconds must not advance or reset during conversion. */
                assert(phase * to >= result * from);
                assert(phase * to - result * from < from);
                assert(memory[0x484c33] == 40);
                phases++;
            }
        }
    }
    for (unsigned to = 0; to <= 120; to += 30) {
        if (to == 30) continue;
        set_tuple(60, 0x3f800000);
        memory[0x480d5e] = 120;
        memory[0x85ceae] = 119;
        before = writes;
        assert(doa3_fps_ready_verified(read_memory, NULL) && writes == before);
        assert(memory[0x85ceae] == 119 && memory[0x480d5e] == 120);
        assert(apply(to));
        assert(memory[0x480d5e] == (to ? to : 60));
        assert(memory[0x85ceae] == 119 * (to ? to : 60) / 120);
    }
    /* Do not generalize observed normal scene-reset recovery to arbitrary
     * mismatches, malformed phase, PAL or an intentional special speed. */
    const unsigned bad_denominators[] = {0, 50, 75, 255};
    for (unsigned i = 0; i < 4; i++) {
        set_tuple(60, 0x3f800000);
        memory[0x480d5e] = bad_denominators[i];
        before = writes;
        assert(!apply(120) && writes == before);
    }
    set_tuple(60, 0x3f800000);
    memory[0x480d5e] = 120;
    memory[0x85ceae] = 120;
    before = writes;
    assert(!apply(120) && writes == before);
    set_tuple(120, 0x3f000000);
    memory[0x480d5e] = 90;
    assert(!apply(60) && writes == before);
    set_tuple(60, 0x3f800000);
    memory[0x480d5e] = 120;
    store_u32(0x30a420, 0x3e800000);
    assert(!apply(120) && writes == before);
    unsigned recovered = 0;
    const unsigned selected_rates[] = {0, 60, 90, 120};
    for (unsigned source = 90; source <= 120; source += 30) {
        uint32_t stale = source == 90 ? 0x3f2aaaab : 0x3f000000;
        for (unsigned copied = 0; copied < 2; copied++) {
            for (unsigned selection = 0; selection < 4; selection++) {
                unsigned selected = selected_rates[selection];
                for (unsigned phase = 0; phase < 60; phase++) {
                    set_tuple(60, copied ? stale : 0x3f800000);
                    store_u32(0x30a420, stale);
                    memory[0x48e613] = copied;
                    memory[0x85ceae] = phase;
                    memory[0x3393bf] = memory[0x3393cb] = 16;
            set_command_marker(source);
                    assert(doa3_fps_ready_verified(read_memory, NULL));
                    unsigned actual = selected ? selected : 60;
                    assert(apply(selected));
                    assert(memory[0x2fd55c] == actual && memory[0x480d5e] == actual);
                    assert(memory[0x85ceae] == phase * actual / 60);
                    assert(doa3_fps_u32(memory + 0x2fd558) ==
                           (actual == 60 ? 0x3f800000 : actual == 90 ? 0x3f2aaaab : 0x3f000000));
                    assert(doa3_fps_u32(memory + 0x30a420) == doa3_fps_u32(memory + 0x2fd558));
                    assert(memory[0x3393bf] == doa3_dash_window(actual));
                    recovered++;
                }
            }
        }
        /* Pre-dash saves lack provenance. Other special-speed commands and
         * inconsistent ownership must never become normal-speed requests. */
        for (unsigned fault = 0; fault < 5; fault++) {
            set_tuple(60, stale);
            memory[0x48e613] = 1;
            memory[0x3393bf] = memory[0x3393cb] = 16;
            set_command_marker(source);
            if (fault == 0) set_command_marker(60);
            if (fault == 1) memory[doa3_command_sib[1]] = 0x81;
            if (fault == 2) store_u32(0x30a420, 0x3e800000);
            if (fault == 3) memory[0x85ceae] = source;
            if (fault == 4) memory[0x480d5e] = 50;
            writes = 0;
            assert(!apply(120) && writes == 0);
        }
    }
    unsigned retained_phases = 0;
    for (unsigned source = 90; source <= 120; source += 30) {
        uint32_t stale = source == 90 ? 0x3f2aaaab : 0x3f000000;
        for (unsigned copied = 0; copied < 2; copied++) {
            for (unsigned selection = 0; selection < 4; selection++) {
                unsigned selected = selected_rates[selection];
                unsigned actual = selected ? selected : 60;
                for (unsigned phase = 60; phase < source; phase++) {
                    set_tuple(60, copied ? stale : 0x3f800000);
                    store_u32(0x30a420, stale);
                    memory[0x48e613] = copied;
                    memory[0x85ceae] = phase;
                    memory[0x3393bf] = memory[0x3393cb] = 16;
            set_command_marker(source);
                    writes = 0;
                    assert(doa3_fps_ready_verified(read_memory, NULL) && writes == 0);
                    assert(apply(selected));
                    assert(memory[0x2fd55c] == actual && memory[0x480d5e] == actual);
                    assert(memory[0x85ceae] == phase * actual / source);
                    assert(memory[0x85ceae] < actual);
                    assert(doa3_fps_u32(memory + 0x2fd558) ==
                           (actual == 60 ? 0x3f800000 : actual == 90 ? 0x3f2aaaab : 0x3f000000));
                    assert(doa3_fps_u32(memory + 0x30a420) == doa3_fps_u32(memory + 0x2fd558));
                    assert(memory[0x3393bf] == doa3_dash_window(actual));
                    retained_phases++;
                }
            }
        }
        /* A phase alone cannot identify patch ownership or special speed. */
        for (unsigned fault = 0; fault < 6; fault++) {
            set_tuple(60, stale);
            memory[0x48e613] = 1;
            memory[0x3393bf] = memory[0x3393cb] = 16;
            set_command_marker(source);
            memory[0x85ceae] = source - 1;
            if (fault == 0) set_command_marker(60);
            if (fault == 1) memory[doa3_command_sib[1]] = 0x81;
            if (fault == 2) store_u32(0x30a420, 0x3e800000);
            if (fault == 3) memory[0x85ceae] = source;
            if (fault == 4) memory[0x480d5e] = 50;
            if (fault == 5) store_u32(0x2fd558, 0x3e800000);
            writes = 0;
            assert(!apply(0) && writes == 0);
        }
    }
    printf("PASS %u retained high-rate phases and12 ownership refusals\n", retained_phases);
    printf("PASS %u owned scene-reset transitions and10 provenance controls\n", recovered);
    unsigned normal_requests = 0;
    for (unsigned from = 90; from <= 120; from += 30) {
        for (unsigned phase = 0; phase < from; phase++) {
            for (unsigned target = 0; target < 4; target++) {
                set_tuple(from, from == 90 ? 0x3f2aaaab : 0x3f000000);
                memory[0x85ceae] = phase;
                store_u32(0x30a420, 0x3f800000);
                before = writes;
                assert(doa3_fps_ready_verified(read_memory, NULL) && writes == before);
                assert(doa3_fps_u32(memory + 0x30a420) == 0x3f800000);
                unsigned next_rate = modes[target] ? modes[target] : 60;
                uint32_t next_step = next_rate == 60 ? 0x3f800000 :
                                     next_rate == 90 ? 0x3f2aaaab : 0x3f000000;
                assert(apply(modes[target]));
                assert(memory[0x2fd55c] == next_rate && memory[0x480d5e] == next_rate);
                assert(memory[0x48e613] == (next_rate != 60));
                assert(doa3_fps_u32(memory + 0x2fd558) == next_step);
                assert(doa3_fps_u32(memory + 0x30a420) == next_step);
                assert(memory[0x85ceae] == phase * next_rate / from);
                /* Reasserting the selected high mode repairs just desired;
                 * no timer/rate/flag writes or second phase rescale. */
                if (next_rate == from) assert(writes == before + 1);
                before = writes;
                assert(apply(modes[target]) && writes == before);
                normal_requests++;
            }
        }
    }
    const uint32_t special[] = {0, 0x3e800000, 0x3f000001, 0x3f99999a, 0x7fc00000};
    for (unsigned i = 0; i < sizeof(special) / sizeof(special[0]); i++) {
        set_tuple(90, 0x3f2aaaab);
        memory[0x85ceae] = 89;
        store_u32(0x30a420, special[i]);
        before = writes;
        assert(!doa3_fps_ready_verified(read_memory, NULL) && writes == before);
        assert(!apply(90));
        assert(doa3_fps_u32(memory + 0x30a420) == special[i]);
        assert(memory[0x2fd55c] == 60 && memory[0x480d5e] == 60);
        assert(memory[0x85ceae] == 59 && memory[0x48e613] == 0);
    }
    test_command_page_metadata();
    test_command_state();
    test_command_boundaries();
    test_metadata_clamp();
    /* Migrate earlier recipe-only saves to the shared command clock. */
    assert(doa3_dash_window(0) == 16 && doa3_dash_window(60) == 16);
    assert(doa3_dash_window(90) == 16 && doa3_dash_window(120) == 16);
    set_tuple(120, 0x3f000000);
    set_command_marker(60);
    memory[0x3393bf] = memory[0x3393cb] = 38;
    before = writes;
    assert(apply(120) && writes == before + 2 + 3 * DOA3_COMMAND_SITES + DOA3_COMMAND_GATES + DOA3_COMMAND_WORDS + 2);
    assert(memory[0x3393bf] == 16 && memory[0x3393cb] == 16);
    assert(doa3_command_rate(read_memory, NULL) == 120);
    for (unsigned field = 0; field < 2; field++) {
        set_tuple(60, 0x3f800000);
        memory[field ? 0x3393cb : 0x3393bf] = 17;
        before = writes;
        assert(!apply(120) && writes == before);
    }
    set_tuple(60, 0x3f800000);
    memory[0x3393bf] = 29;
    before = writes;
    assert(!apply(120) && writes == before);
    for (unsigned rate = 60; rate <= 120; rate += 30) {
        for (unsigned site = 0; site < DOA3_COMMAND_SITES; site++) {
            for (unsigned field = 0; field < 3; field++) {
                set_tuple(rate, rate == 60 ? 0x3f800000 :
                                rate == 90 ? 0x3f2aaaab : 0x3f000000);
                uint32_t address = field == 0 ? doa3_command_sib[site] :
                                   field == 1 ? doa3_command_magic[site] : doa3_command_sib[site] + 1;
                memory[address] ^= 1;
                before = writes;
                assert(!apply(120) && writes == before);
                set_tuple(rate, rate == 60 ? 0x3f800000 :
                                rate == 90 ? 0x3f2aaaab : 0x3f000000);
                failed_read = address;
                assert(!apply(120) && writes == before);
                failed_read = 0;
            }
        }
    }
    for (unsigned rate = 60; rate <= 120; rate += 30) {
        for (unsigned site = 0; site < DOA3_COMMAND_GATES; site++) {
            set_tuple(rate, rate == 60 ? 0x3f800000 :
                            rate == 90 ? 0x3f2aaaab : 0x3f000000);
            uint32_t address = doa3_command_gates[site].address;
            memory[address] ^= 1;
            before = writes;
            assert(!apply(120) && writes == before);
            set_tuple(rate, rate == 60 ? 0x3f800000 :
                            rate == 90 ? 0x3f2aaaab : 0x3f000000);
            failed_read = address;
            assert(!apply(120) && writes == before);
            failed_read = 0;
        }
    }
    for (unsigned rate = 60; rate <= 120; rate += 30) {
        for (unsigned site = 0; site < DOA3_COMMAND_WORDS; site++) {
            set_tuple(rate, rate == 60 ? 0x3f800000 :
                            rate == 90 ? 0x3f2aaaab : 0x3f000000);
            uint32_t address = doa3_command_words[site].address;
            memory[address] ^= 1;
            before = writes;
            assert(!apply(120) && writes == before);
            set_tuple(rate, rate == 60 ? 0x3f800000 :
                            rate == 90 ? 0x3f2aaaab : 0x3f000000);
            failed_read = address;
            assert(!apply(120) && writes == before);
            failed_read = 0;
        }
    }
    printf("PASS common command clocks, recipe-only save migration and malformed refusals\n");
    printf("PASS %u exact normal-speed requests including userOFF and special-speed preservation\n", normal_requests);
    printf("PASS %u exact elapsed-phase conversions plus observed119/120 repair and malformed refusals\n", phases);
    printf("PASS %u mode/read controls plus fingerprint, special-state and unwind checks\n", checks);
    if (argc == 2) {
        load_private_xbe(argv[1]);
        assert(doa3_fps_supported(read_memory, NULL));
        assert(doa3_command_supported(read_page_memory, NULL));
        for (unsigned rate = 60; rate <= 120; rate += 30) {
            memory[0x3393bf] = memory[0x3393cb] = 16;
            set_command_marker(rate);
            assert(doa3_fps_supported(read_memory, NULL));
            assert(doa3_command_supported(read_page_memory, NULL));
        }
        memory[0x3393bf] = memory[0x3393cb] = 16;
        set_tuple(60, 0x3f800000);
        assert(doa3_fps_apply(read_memory, write_memory, NULL, 120));
        assert(doa3_fps_apply(read_memory, write_memory, NULL, 0));
        const struct { uint32_t address, size; } spans[] = {
            {0x1cf24, 128},
            {0x1cfa4, 128},
            {0x1d024, 58},
            {0x1d0d0, 128},
            {0x1d150, 72},
            {0x1400f, 48},
            {0x20577, 48},
            {0x20609, 48},
            {0x207c3, 48},
            {0xa6b40, 128},
            {0xa70e0, 128},
            {0xa7160, 128},
            {0xa71e0, 78},
            {0x18db30, 128},
            {0x129c0, 48},
            {0x12a29, 48},
            {0x12a02, 48},
            {0x12bf0, 32},
            {0x10000, 4}, {0x10104, 32}, {0x10178, 12},
            {0x1152b, 48},
            {0x131e6, 48},
            {0x13b22, 48},
            {0x13c09, 48},
            {0x13c59, 48},
            {0x141dc, 48},
            {0x141fe, 48},
            {0x1424f, 48},
            {0x144fd, 48},
            {0x15acf, 48},
            {0x15d05, 48},
            {0x1aea6, 48},
            {0x1b30f, 48},
            {0x1b33e, 48},
            {0x1b368, 48},
            {0x20261, 48},
            {0x20338, 48},
            {0x152f7, 48},
            {0x15741, 48},
            {0x17b98, 48},
            {0x17f4d, 48},
 {0x1b6a0, 125}, {0x1bd00, 122},
            {0x1c5e0, 64}, {0x1ceb0, 116}, {0x1d060, 112},
            {0x9e552, 74}, {0x164fef, 63}, {0x9e6dc, 58}, {0x7170d, 35}, {0x71cb0, 17},
            {0x794fe, 47}, {0x79c8e, 78}, {0x79ce0, 49}, {0x79bde, 23},
            {0x70a9e, 59}, {0x84484, 118}, {0xa06d0, 20}, {0xb90e0, 75}, {0x9dda0, 6}, {0x9dd5f, 35},
            {0x9e1a7, 59}, {0x9e24e, 49}, {0x9e340, 59},
            {0x339c6c, 4}, {0x339c90, 4}, {0x3393b8, 23},
            {0x28566, 14}, {0x34d2b, 14}, {0x203560, 4},
            {0x259e94, 32}, {0x24f6c8, 32}, {0x33a0c, 96},
            {0x43cb4, 59}, {0x42a90, 62}, {0x42b56, 115}, {0x42bc7, 96}, {0x42c99, 65},
            {0x1048a0, 136}, {0x105340, 128}, {0x1053c0, 41},
            {0xda770, 128}, {0xda7f0, 18}, {0x105b20, 46},
            {0x3a1220, 72}, {0x3a140c, 12}, {0x3a1268, 96},
            {0x12780, 128}, {0x12800, 136}, {0x1b000, 116}, {0x128db, 128},
 {0x1cd00, 128}, {0x1cd80, 128}, {0x1ce00, 128}, {0x1ce80, 37},
            {0x8a100, 128}, {0x8a180, 128}, {0x8a300, 64}, {0x8b170, 64},
            {0x886b0, 128}, {0x88730, 128}, {0x887b0, 89},
            {0x1cea4, 11},
            {0xa6b80, 16},
            {0xa6a80, 15},
            {0x1b400, 14},
            {0x1b5d1, 14},
            {0x1b641, 13},
            {0x1b9c1, 12},
            {0x92f30, 128},
            {0x92fb0, 128},
            {0xa94c0, 58},
            {0x1ed554, 4},
            {0x1ed8b0, 4},
            {0x64ab2, 14},
            {0x64b30, 16},
            {0x64c51, 15},
            {0x64ca1, 15},
            {0x64cc0, 16},
            {0x64ec2, 14},
            {0x64ef2, 14},
            {0x65032, 14},
            {0x65082, 14},
            {0x65291, 15},
            {0x654f2, 14},
            {0x65610, 16},
            {0x66c00, 16},
            {0x671e1, 15},
            {0x672e2, 14},
            {0x68032, 14},
            {0x68930, 16},
            {0x69091, 15},
            {0x69341, 15},
            {0x693d1, 15},
            {0x69431, 15},
            {0x6a321, 15},
            {0x6bab2, 14},
            {0x6c2d0, 16},
            {0x6d221, 15},
            {0x6d402, 14},
            {0x6d550, 16},
            {0x6d990, 16},
            {0x6d9e2, 14},
            {0x6db20, 16},
#define DOA3_COMMAND_PURE(address, size, hash) {address, size},
#include "../../patches/doa3/xemu-doa3-command-pure.inc"
#undef DOA3_COMMAND_PURE
#define DOA3_LOCOMOTION_CODE(address, size, hash) {address, size},
#include "../../patches/doa3/xemu-doa3-locomotion-code.inc"
#undef DOA3_LOCOMOTION_CODE
            {0x1dd70, 16}, {0x1bba0, 16},
            {0x1b497, 9},
            {0x1b51b, 5},
            {0x59b60, 16},
            {0x5ab85, 11},
            {0x50e20, 16},
            {0x51f30, 16},
            {0x506f7, 9},
            {0x526d0, 16},
            {0x527a0, 16},
            {0x50762, 14},
            {0x501e5, 11},
            {0x11fd0, 48},
            {0x12000, 128},
            {0x12080, 128},
            {0x12100, 128},
            {0x12180, 37},
            {0x121b0, 128},
            {0x12230, 48},
            {0x52c10, 16},
            {0x9e9a0, 96}, {0x12a80, 128}, {0x12b00, 96},
            {0x137810, 126}, {0x137976, 79}, {0x137b70, 92}, {0x133560, 126},
        };
        unsigned mutations = 0;
        for (unsigned i = 0; i < sizeof(spans) / sizeof(spans[0]); i++) {
            for (unsigned j = 0; j < spans[i].size; j++) {
                uint32_t address = spans[i].address + j;
                memory[address] ^= 1;
                before = writes;
                assert(!doa3_fps_supported(read_memory, NULL));
                assert(!doa3_fps_apply(read_memory, write_memory, NULL, 120));
                assert(writes == before);
                memory[address] ^= 1;
                mutations++;
            }
        }
        assert(doa3_fps_supported(read_memory, NULL));
        /* Installed helpers remain valid after caller restoration so a saved
         * guest return address can finish its subroutine after switching OFF. */
        unsigned ambient_mutations = 0;
        for (unsigned i = 0; i < sizeof(doa3_ambient_helpers) / sizeof(doa3_ambient_helpers[0]); i++) {
            const Doa3AmbientSite *site = &doa3_ambient_helpers[i];
            memcpy(memory + site->address, site->bytes[0], site->size);
            assert(doa3_ambient_supported(read_memory, NULL));
            for (unsigned j = 0; j < site->size; j++) {
                memory[site->address + j] ^= 0x80;
                assert(!doa3_ambient_supported(read_memory, NULL));
                memory[site->address + j] ^= 0x80;
                ambient_mutations++;
            }
        }
        for (unsigned i = 0; i < sizeof(doa3_ambient_callers) / sizeof(doa3_ambient_callers[0]); i++) {
            const Doa3AmbientSite *site = &doa3_ambient_callers[i];
            for (unsigned mode = 0; mode < 3; mode++) {
                memcpy(memory + site->address, site->bytes[mode], site->size);
                assert(doa3_ambient_supported(read_memory, NULL));
                for (unsigned j = 0; j < site->size; j++) {
                    memory[site->address + j] ^= 0x80;
                    assert(!doa3_ambient_supported(read_memory, NULL));
                    memory[site->address + j] ^= 0x80;
                    ambient_mutations++;
                }
            }
            memcpy(memory + site->address, site->bytes[0], site->size);
        }
        assert(doa3_ambient_supported(read_memory, NULL));
        {
            Doa3LocomotionPlan locomotion;
            const unsigned modes[] = {120, 0, 90, 60};
            for (unsigned m = 0; m < 4; m++) {
                assert(doa3_locomotion_supported(read_page_memory, NULL));
                assert(doa3_locomotion_plan(read_page_memory, NULL, modes[m], &locomotion));
                for (unsigned i = 0; i < locomotion.count; i++)
                    write_memory(NULL, locomotion.writes[i].address,
                                 locomotion.writes[i].bytes, locomotion.writes[i].size);
                assert(doa3_locomotion_supported(read_page_memory, NULL));
                assert(doa3_fps_supported(read_memory, NULL));
            }
            puts("PASS locomotion original USA and installed/OFF canonical source identity");
        }
        assert(doa3_wait_supported(read_page_memory,NULL));
        Doa3WaitPlan wait_plan;assert(doa3_wait_plan(read_memory,NULL,120,&wait_plan));
        for(unsigned j=0;j<wait_plan.count;j++)write_memory(NULL,wait_plan.writes[j].address,wait_plan.writes[j].bytes,wait_plan.writes[j].size);
        assert(doa3_wait_supported(read_page_memory,NULL));assert(doa3_fps_supported(read_memory,NULL));
        memory[0x480b70]=1;store_u32(0x4a0474,3);store_u32(0x5e5a28,0);
        assert(doa3_wait_plan(read_page_memory,NULL,120,&wait_plan));
        unsigned winner_bytes=0;
        for(unsigned j=0;j<wait_plan.count;j++){winner_bytes+=wait_plan.writes[j].size;write_memory(NULL,wait_plan.writes[j].address,wait_plan.writes[j].bytes,wait_plan.writes[j].size);}
        assert(winner_bytes==DOA3_WINNER_BYTES);
        assert(doa3_wait_supported(read_page_memory,NULL));assert(doa3_fps_supported(read_memory,NULL));
        unsigned winner_mutations=0;
        for(unsigned i=0;i<sizeof(doa3_winner_helpers)/sizeof(doa3_winner_helpers[0]);i++)for(unsigned j=0;j<doa3_winner_helpers[i].size+16;j++){
            uint32_t a=doa3_winner_helpers[i].address-16+j;memory[a]^=1;
            assert(!doa3_wait_supported(read_page_memory,NULL));memory[a]^=1;winner_mutations++;
        }
        printf("PASS retained winner wait profile and %u prefix/payload mutations\n",winner_mutations);
        unsigned wait_mutations=0;
        for(unsigned h=0;h<sizeof(doa3_wait_helpers)/sizeof(doa3_wait_helpers[0]);h++)for(unsigned b=0;b<16;b++){
            uint32_t a=doa3_wait_helpers[h].address-1+b;memory[a]^=1;
            assert(!doa3_wait_supported(read_page_memory,NULL));memory[a]^=1;wait_mutations++;
        }
        memory[0x480b70]=0;assert(doa3_wait_plan(read_memory,NULL,0,&wait_plan)&&wait_plan.count==3);
        for(unsigned j=0;j<wait_plan.count;j++)write_memory(NULL,wait_plan.writes[j].address,wait_plan.writes[j].bytes,wait_plan.writes[j].size);
        assert(doa3_wait_supported(read_page_memory,NULL));assert(doa3_fps_supported(read_memory,NULL));
        printf("PASS retained wait source guards, OFF restoration and %u rejected mutations\n",wait_mutations);
        printf("PASS installed ambient helpers, restored callers and %u rejected mutations\n", ambient_mutations);
        printf("PASS private original USA build plus %u independently mutated guard bytes\n", mutations);
    }
    return 0;
}
