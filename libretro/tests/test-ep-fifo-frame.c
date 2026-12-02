/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw/xbox/mcpx/apu/apu_regs.h"
#include "hw/xbox/mcpx/apu/apu_debug.h"
#include "hw/xbox/mcpx/apu/dsp/dsp_dma.h"
typedef uint64_t hwaddr;
static unsigned checks, cases;
#define CHECK(x)                                                                     \
    do {                                                                             \
        if (!(x)) {                                                                  \
            fprintf(stderr, "EP FIFO frame line %u: %s\n", __LINE__, #x);            \
            exit(1);                                                                 \
        }                                                                            \
        checks++;                                                                    \
    } while (0)
#define assert(x) CHECK(x)
#define DPRINTF(...) ((void)0)
#define GET_MASK(v, m) ((v) & (m))
#define APU_REG_SET_MASK(d, r, m, v)                                                 \
    ((d)->regs[(r) / 4] = ((d)->regs[(r) / 4] & ~(m)) | ((v) & (m)))
enum {
    RING_BYTES = 8192,
    MAX_BYTES = 4096,
    FRAME_BYTES = 1024,
    BASE = 256,
    END = 8192
};
typedef struct MCPXAPUState {
    uint32_t regs[0x1100];
    struct {
        int point;
    } monitor;
    struct {
        uint64_t ep_monitor_drops;
        int16_t ep_spare[256][2];
    } dsp_state;
} MCPXAPUState;
static MCPXAPUState state;
static int16_t (*expected_destination)[2];
static unsigned publications;
static struct {
    uint32_t before;
    int16_t frame[256][2];
    uint32_t after;
} queue;
static uint8_t ring[RING_BYTES], expected_ring[RING_BYTES], consumer[MAX_BYTES],
    expected_consumer[MAX_BYTES];
static uint8_t expected_frame[FRAME_BYTES], expected_spare[FRAME_BYTES];
static unsigned cursor, source_calls, frame_calls, walk_calls, next_address;
static bool direction;
static uint32_t apu_reg_r(MCPXAPUState *d, hwaddr addr)
{
    CHECK(d == &state && addr / 4 < 0x1100);
    return d->regs[addr / 4];
}
static unsigned sample(unsigned i) { return ((i * 29 + 7) ^ 0x5a) & 255; }
static void producer(void *user, uint8_t *host, size_t bytes)
{
    CHECK(user == &state && bytes <= MAX_BYTES - cursor);
    if (host == (uint8_t *)expected_destination) {
        CHECK(direction && bytes == FRAME_BYTES && !cursor);
        frame_calls++;
    } else {
        uintptr_t a = (uintptr_t)host, b = (uintptr_t)ring;
        CHECK(a >= b && a - b < sizeof(ring) && bytes <= sizeof(ring) - (a - b));
    }
    source_calls++;
    for (size_t i = 0; i < bytes; i++) {
        if (direction)
            host[i] = sample(cursor + i);
        else
            consumer[cursor + i] = host[i];
    }
    cursor += bytes;
}
/* Model the SGE memory lends only: the production circular and FIFO walkers
 * select addresses, wrap and preserve the same producer across fragments. */
static void scatter_gather_walk(MCPXAPUState *d, hwaddr table, unsigned max_sge,
                                uint32_t addr, size_t len, bool dir,
                                dsp_dma_run_func fn, void *user)
{
    CHECK(d == &state && user == &state && table == 0x123400 && max_sge == 7 &&
          dir == direction);
    CHECK(addr == next_address && addr >= BASE && addr < END && len <= END - addr);
    walk_calls++;
    while (len) {
        size_t chunk = 128 - (addr % 128);
        if (chunk > len)
            chunk = len;
        fn(user, ring + addr, chunk);
        addr += chunk;
        len -= chunk;
    }
    next_address = addr == END ? BASE : addr;
}
static int16_t *mcpx_apu_monitor_begin_ahead(size_t frames)
{
    CHECK(frames == 256);
    return expected_destination == state.dsp_state.ep_spare ? NULL : &queue.frame[0][0];
}
static void mcpx_apu_monitor_end_stream(int16_t *out, size_t frames)
{
    CHECK(frames == 256 && out == &queue.frame[0][0]);
    publications++;
}
/* PRODUCTION */
static void run_case(unsigned monitor, unsigned initial_written, unsigned spare,
                     bool dir, unsigned port, size_t len, unsigned start)
{
    state.monitor.point = monitor;
    publications = initial_written;
    expected_destination = spare ? state.dsp_state.ep_spare : queue.frame;
    queue.before = 0x12345678;
    queue.after = 0x87654321;
    memset(queue.frame, 0xa7, sizeof(queue.frame));
    memset(state.dsp_state.ep_spare, 0xa7, sizeof(state.dsp_state.ep_spare));
    memset(expected_frame, 0xa7, sizeof(expected_frame));
    memset(expected_spare, 0xa7, sizeof(expected_spare));
    memset(ring, 0x6d, sizeof(ring));
    memset(expected_ring, 0x6d, sizeof(expected_ring));
    memset(consumer, 0xa5, sizeof(consumer));
    memset(expected_consumer, 0xa5, sizeof(expected_consumer));
    uint32_t reg = (dir ? NV_PAPU_EPOFBASE0 : NV_PAPU_EPIFBASE0) + port * 0x10;
    state.regs[reg / 4] = BASE;
    state.regs[(reg + 4) / 4] = END;
    state.regs[(reg + 8) / 4] = 0xa5000000 | start;
    state.regs[NV_PAPU_EPFADDR / 4] = 0x123400;
    state.regs[NV_PAPU_EPFMAXSGE / 4] = 7;
    cursor = source_calls = frame_calls = walk_calls = 0;
    direction = dir;
    next_address = start;
    bool sink =
        dir && port == 0 && len == FRAME_BYTES && monitor != MCPX_APU_DEBUG_MON_AC97;
    bool routed = sink && (monitor == MCPX_APU_DEBUG_MON_EP ||
                            monitor == MCPX_APU_DEBUG_MON_GP_OR_EP);
    bool publish = routed && !spare;
    unsigned position = start;
    for (size_t i = 0; i < len; i++) {
        if (dir)
            expected_ring[position] = sink ? 0 : sample(i);
        else
            expected_consumer[i] = 0x6d;
        position++;
        if (position == END)
            position = BASE;
    }
    if (routed)
        for (unsigned i = 0; i < FRAME_BYTES; i++)
            (spare ? expected_spare : expected_frame)[i] = sample(i);
    ep_fifo_walk(&state, port, len, dir, producer, &state);
    CHECK(publications == initial_written + publish);
    CHECK(frame_calls == (unsigned)routed);
    CHECK(cursor == (routed ? FRAME_BYTES : sink ? 0 : len));
    CHECK((!len) == (!walk_calls));
    CHECK(!memcmp(ring, expected_ring, sizeof(ring)));
    CHECK(!memcmp(consumer, expected_consumer, sizeof(consumer)));
    CHECK(!memcmp(queue.frame, expected_frame, sizeof(expected_frame)));
    CHECK(!memcmp(state.dsp_state.ep_spare, expected_spare, sizeof(expected_spare)));
    CHECK(queue.before == 0x12345678 && queue.after == 0x87654321);
    CHECK(state.regs[(reg + 8) / 4] == (0xa5000000 | position));
    CHECK(next_address == position);
    CHECK(!len || source_calls || sink);
    cases++;
}
int main(int argc, char **argv)
{
    (void)argv;
    for (unsigned l = 0; l <= 2050; l++) {
        size_t len = l <= 2048 ? l : l == 2049 ? 3072 : 4096;
        if (argc > 1 && len != 4 && len != 1024 && len != 1028 && len != 2048)
            continue;
        for (unsigned point = 0; point < 5; point++)
            for (unsigned written = 0; written < 2; written++)
                for (unsigned spare = 0; spare < 2; spare++)
                    for (unsigned wrap = 0; wrap < 2; wrap++)
                        for (unsigned dir = 0; dir < 2; dir++)
                            for (unsigned port = 0; port < (dir ? 4 : 2); port++)
                                run_case(point, written, spare, dir, port, len,
                                         wrap ? END - 12 : 512);
    }
    printf("EP FIFO frame: %u exact-size/monitor/port/direction/lend/flag/wrap "
           "cases, %u checks PASS\n",
           cases, checks);
    return 0;
}
