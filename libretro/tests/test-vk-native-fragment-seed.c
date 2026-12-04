/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#undef assert
#define assert(x)                                           \
    do {                                                    \
        if (!(x)) {                                         \
            fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); \
            _Exit(1);                                       \
        }                                                   \
    } while (0)
#include "qemu/file-map.h"
#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"
#ifdef _WIN32
#include <windows.h>
#endif
#define SEED_MAGIC 0x44455358u
#define SEED_VERSION 1u
#define SEED_MAX_ITEMS 65536u
static bool active, fail_replace, title_known = true;
static unsigned seed_paths;
static unsigned commits, maps, unmaps;
static char *seed_path(void)
{
    seed_paths++;
    return g_strdup("native.seed");
}
bool xemu_file_map(XemuFileMap *m, const char *path)
{
    assert(!active);
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    assert(!fseek(f, 0, SEEK_END));
    long n = ftell(f);
    assert(n >= 0 && !fseek(f, 0, SEEK_SET));
    void *p = malloc(n ? n : 1);
    assert(p && fread(p, 1, n, f) == (size_t)n && !fclose(f));
    *m = (XemuFileMap){ .data = p, .len = (size_t)n, .owned = p };
    active = true;
    maps++;
    return true;
}
void xemu_file_unmap(XemuFileMap *m)
{
    assert(active);
    memset(m->owned, 0xa5, m->len);
    free(m->owned);
    *m = (XemuFileMap){ 0 };
    active = false;
    unmaps++;
}
typedef FILE RFILE;
static RFILE *filestream_open_atomic(const char *path)
{
    assert(path);
    return fopen("native.tmp", "wb");
}
static int64_t filestream_write(RFILE *f, const void *p, int64_t n)
{
    assert(f && n > 0);
    return fwrite(p, 1, (size_t)n, f);
}
static int filestream_commit_atomic(RFILE *f, const char *path, bool ok)
{
    assert(!active);
    bool closed = !fclose(f);
    if (!ok || !closed) {
        remove("native.tmp");
        return -1;
    }
    if (fail_replace)
        return 1;
    commits++;
#ifdef _WIN32
    return MoveFileExA("native.tmp", path,
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ?
               0 :
               1;
#else
    return rename("native.tmp", path) ? 1 : 0;
#endif
}
static int filestream_finish_atomic(const char *path, bool ok)
{
    assert(path && !ok && !active);
    return remove("native.tmp");
}
static uint64_t xxh3_64(const void *p, size_t n, unsigned seed)
{
    (void)seed;
    const uint8_t *b = p;
    uint64_t h = 1;
    for (size_t i = 0; i < n; i++)
        h = h * 33 + b[i];
    return h;
}
bool pgraph_seed_write(int, size_t, const void *, unsigned);
/* PRODUCTION */
#define PSH_UBO_BINDING 1
#define PSH_TEX_BINDING 2
#define PGRAPH_SEED_VK_NATIVE_FRAGMENT_DRAW 4
static bool pgraph_vk_spirv_1_6, pgraph_vk_preserve_float32;
static struct {
    struct {
        bool shader_seeding;
    } perf;
} g_config = { .perf.shader_seeding = true };
typedef struct ShaderModuleInfo {
    bool shader_object;
    unsigned ready_fragment_index;
    uint64_t identity;
} ShaderModuleInfo;
typedef struct ShaderBinding {
    struct {
        PshState psh;
    } state;
    bool shader_object_route, ready_fragment_route;
    struct {
        ShaderModuleInfo *module_info;
    } psh;
} ShaderBinding;
typedef struct PGRAPHVkState {
    ShaderBinding *shader_binding;
    struct {
        bool draw;
    } shader_objects;
} PGRAPHVkState;
struct PGRAPHState {
    PGRAPHVkState *vk_renderer_state;
};
static const char *pgraph_seed_game_tag(void)
{
    return title_known ? "game" : NULL;
}
/* FRAGMENT */
static void reset_table(void)
{
    vk_fragment_count = 0;
    vk_fragment_dirty = false;
    vk_fragment_last_draw = 0;
}
static void observe(unsigned value)
{
    ShaderModuleInfo m = { .shader_object = true, .identity = 1000 + value };
    ShaderBinding b = { .shader_object_route = true,
                        .psh.module_info = &m,
                        .state.psh.combiner_control = value };
    PGRAPHVkState r = { .shader_binding = &b, .shader_objects.draw = true };
    PGRAPHState pg = { &r };
    pgraph_vk_fragment_native_draw(&pg);
}
static void unrelated(void)
{
    uint32_t expected[] = { 0x11122233, 0xdeadbeef, 0x98765432 };
    unsigned n;
    for (unsigned section = 1; section <= 3; section += 2) {
        void *p = pgraph_seed_read(section, sizeof(expected), &n);
        assert(n == 1 && !memcmp(p, expected, sizeof(expected)));
        g_free(p);
    }
    assert(!active && maps == unmaps);
}
static void disk_history(unsigned count, bool old_target)
{
    VkFragmentDemand items[64];
    assert(count <= 64);
    for (unsigned i = 0; i < count; i++) {
        PshState s = { 0 };
        s.combiner_control = i;
        vk_fragment_record(&s, &items[i]);
        if (old_target)
            items[i].spirv_1_6 ^= 1;
    }
    assert(pgraph_seed_write(4, sizeof(*items), items, count));
}
static void check_records(unsigned history_count, int observed_control)
{
    unsigned n;
    VkFragmentDemand *items = pgraph_seed_read(4, sizeof(*items), &n);
    bool seen[64] = { false };
    assert(n == history_count + (observed_control >= 0));
    assert(n <= 64);
    for (unsigned i = 0; i < n; i++) {
        unsigned control = items[i].state.combiner_control;
        unsigned index = control;
        if (observed_control >= 0 && control == (unsigned)observed_control) {
            index = history_count;
        } else {
            assert(control < history_count);
        }
        assert(!seen[index]);
        seen[index] = true;
        PshState expected_state = { .combiner_control = control };
        VkFragmentDemand expected;
        vk_fragment_record(&expected_state, &expected);
        assert(!memcmp(&expected, &items[i], sizeof(expected)));
    }
    g_free(items);
    unrelated();
}
int main(void)
{
    remove("native.seed");
    remove("native.tmp");
    uint32_t other[] = { 0x11122233, 0xdeadbeef, 0x98765432 };
    assert(pgraph_seed_write(1, sizeof(other), other, 1));
    assert(pgraph_seed_write(3, sizeof(other), other, 1));
    disk_history(64, true);
    VkFragmentDemand current;
    PshState state = { .combiner_control = 123 };
    vk_fragment_record(&state, &current);
    unsigned total = 0, c = commits;
    assert(!pgraph_seed_merge(4, sizeof(current), &current, 1, 64, &total) &&
           total == 64 && commits == c);
    puts("Production real-file reproduction: full old target blocks "
         "current-target merge");
    reset_table();
    observe(123);
    assert(vk_fragment_dirty && vk_fragment_count == 1);
    vk_fragment_write();
    assert(!vk_fragment_dirty);
    check_records(0, 123);
    disk_history(5, false);
    reset_table();
    observe(99);
    title_known = false;
    c = commits;
    unsigned paths = seed_paths;
    vk_fragment_write();
    assert(vk_fragment_dirty && commits == c && seed_paths == paths);
    title_known = true;
    vk_fragment_write();
    assert(!vk_fragment_dirty && vk_fragment_count == 6);
    check_records(5, 99);
    disk_history(5, false);
    reset_table();
    observe(99);
    vk_fragment_seed();
    assert(vk_fragment_count == 6 && vk_fragment_dirty);
    vk_fragment_write();
    check_records(5, 99);
    disk_history(5, false);
    reset_table();
    observe(99);
    fail_replace = true;
    c = commits;
    vk_fragment_write();
    assert(vk_fragment_dirty && commits == c);
    check_records(5, -1);
    FILE *temp = fopen("native.tmp", "rb");
    assert(!temp);
    fail_replace = false;
    vk_fragment_write();
    assert(!vk_fragment_dirty);
    check_records(5, 99);
    reset_table();
    vk_fragment_seed();
    assert(vk_fragment_count == 6 && !vk_fragment_dirty);
    c = commits;
    vk_fragment_write();
    assert(commits == c);
    check_records(5, 99);
    disk_history(64, false);
    reset_table();
    vk_fragment_seed();
    assert(vk_fragment_count == 64 && !vk_fragment_dirty);
    observe(500);
    assert(vk_fragment_count == 64 && !vk_fragment_dirty);
    c = commits;
    vk_fragment_write();
    assert(commits == c);
    check_records(64, -1);
    assert(!active && maps == unmaps);
    puts("Actual native-fragment real-file retention: old-target capacity, "
         "pre-title observations, late seed load, write failure+retry, "
         "unchanged no-write, current-target cap, unrelated sections and real "
         "temp-file replacement PASS");
    return 0;
}
