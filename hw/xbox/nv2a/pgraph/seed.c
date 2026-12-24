/*
 * Geforce NV2A PGRAPH shader seeds -- one file per game
 *
 * Copyright (c) 2026 Réda Chérif-Touil
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, see <http://www.gnu.org/licenses/>.
 */

#include "qemu/osdep.h"
#include <glib/gstdio.h>
#include <encodings/xxh3.h>
#include "qemu/file-map.h"
#include "ui/xemu-settings.h"
#include "hw/xbox/nv2a/pgraph/pgraph.h"
#include "hw/xbox/nv2a/pgraph/seed.h"
#include <encodings/deflate.h>
#include <retro_atomic.h>
#include "hw/xbox/nv2a/nv2a.h"
#include <streams/file_stream.h>
#include "data/shader_seeds.bin.h"

#define SEED_MAGIC 0x44455358u /* "XSED" */
#define SEED_VERSION 1u
#define SEED_MAX_ITEMS 65536u

typedef struct SeedHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t nsections;
    uint32_t reserved;
} SeedHeader;

typedef struct SeedSection {
    uint32_t id;
    uint32_t itemsize;
    uint32_t count;
    uint32_t reserved;
} SeedSection;

static char *seed_path(void)
{
    const char *tag = pgraph_seed_game_tag();
    if (!tag) {
        return NULL;
    }
    char *dir = g_strdup_printf("%sshader_seeds",
                                xemu_settings_get_base_path());
    qemu_mkdir(dir);
    char *path = g_strdup_printf("%s/%s.seed", dir, tag);
    g_free(dir);
    return path;
}

void pgraph_seed_rename(const char *from, const char *to)
{
    if (strcmp(from, to) == 0) {
        return;
    }
    char *dir = g_strdup_printf("%sshader_seeds",
                                xemu_settings_get_base_path());
    char *old_path = g_strdup_printf("%s/%s.seed", dir, from);
    char *new_path = g_strdup_printf("%s/%s.seed", dir, to);
    if (g_file_test(old_path, G_FILE_TEST_EXISTS) &&
        !g_file_test(new_path, G_FILE_TEST_EXISTS) &&
        g_rename(old_path, new_path) == 0) {
        fprintf(stderr, "nv2a: shader seed %s renamed %s\n", old_path,
                new_path);
    }
    g_free(new_path);
    g_free(old_path);
    g_free(dir);
}

/* Walk the sections of a seed image; `visit` returns false to stop.
 * Returns false when the image is not a seed file at all. */
static bool seed_walk(const uint8_t *buf, size_t len,
                      bool (*visit)(const SeedSection *sec,
                                    const uint8_t *items, void *opaque),
                      void *opaque)
{
    SeedHeader hdr;
    if (len < sizeof(hdr)) {
        return false;
    }
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != SEED_MAGIC || hdr.version != SEED_VERSION) {
        return false;
    }
    size_t off = sizeof(hdr);
    for (uint32_t i = 0; i < hdr.nsections; i++) {
        SeedSection sec;
        if (len - off < sizeof(sec)) {
            return false;
        }
        memcpy(&sec, buf + off, sizeof(sec));
        off += sizeof(sec);
        if (sec.count > SEED_MAX_ITEMS ||
            (sec.count && sec.itemsize > (len - off) / sec.count)) {
            return false;
        }
        size_t bytes = (size_t)sec.itemsize * sec.count;
        if (!visit(&sec, buf + off, opaque)) {
            return true;
        }
        off += bytes;
    }
    return true;
}

struct SeedFind {
    int section;
    size_t itemsize;
    const void *items;
    unsigned count;
};

static bool seed_find_visit(const SeedSection *sec, const uint8_t *items,
                            void *opaque)
{
    struct SeedFind *f = opaque;
    if (sec->id != (uint32_t)f->section || sec->itemsize != f->itemsize ||
        sec->count == 0) {
        return true;
    }
    f->items = items;
    f->count = sec->count;
    return false;
}

/* Borrowed until the input mapping or decompression buffer is released. */
static const void *seed_find_view(const uint8_t *buf, size_t len, int section,
                                 size_t itemsize, unsigned *count)
{
    struct SeedFind f = { .section = section, .itemsize = itemsize };
    seed_walk(buf, len, seed_find_visit, &f);
    *count = f.count;
    return f.items;
}

static void *seed_find(const uint8_t *buf, size_t len, int section,
                       size_t itemsize, unsigned *count)
{
    const void *items = seed_find_view(buf, len, section, itemsize, count);
    return items ? g_memdup2(items, itemsize * *count) : NULL;
}

void *pgraph_seed_read(int section, size_t itemsize, unsigned *count)
{
    *count = 0;
    char *path = seed_path();
    if (!path) {
        return NULL;
    }
    XemuFileMap m;
    void *items = NULL;
    if (xemu_file_map(&m, path)) {
        items = seed_find(m.data, m.len, section, itemsize, count);
        xemu_file_unmap(&m);
    }
    g_free(path);
    return items;
}

/* The embedded dictionary, data/shader_seeds.bin: a header, one entry per
 * game, then the zlib-compressed seed files of those games in entry order.
 * It covers the very first play of a fresh install; a local seed learned
 * since is read alongside it by the callers. Regenerate it whenever the
 * ShaderState or ShaderModuleCacheKey layouts change: the item-size check
 * rejects a dictionary built for another size, not a layout change that
 * keeps the size. */
#define SEED_DICT_MAGIC 0x44445358u /* "XSDD" */
#define SEED_DICT_VERSION 1u

typedef struct SeedDictHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t ngames;
} SeedDictHeader;

typedef struct SeedDictEntry {
    char game[32]; /* NUL-padded */
    uint32_t raw_len;
    uint32_t z_len;
} SeedDictEntry;

static uint8_t *seed_dict_open_entry(const char *tag, size_t *length)
{
    *length = 0;
    /* An entry name holds at most 31 characters and its NUL. */
    if (!tag || strlen(tag) >= sizeof_field(SeedDictEntry, game)) {
        return NULL;
    }
    SeedDictHeader h;
    if (shader_seeds_size < sizeof(h)) {
        return NULL;
    }
    memcpy(&h, shader_seeds_data, sizeof(h));
    if (h.magic != SEED_DICT_MAGIC || h.version != SEED_DICT_VERSION ||
        h.ngames > (shader_seeds_size - sizeof(h)) / sizeof(SeedDictEntry)) {
        return NULL;
    }
    size_t off = sizeof(h) + h.ngames * sizeof(SeedDictEntry);
    for (uint32_t i = 0; i < h.ngames; i++) {
        SeedDictEntry e;
        memcpy(&e, shader_seeds_data + sizeof(h) + i * sizeof(e), sizeof(e));
        if (e.z_len > shader_seeds_size - off) {
            return NULL;
        }
        const uint8_t *z = shader_seeds_data + off;
        off += e.z_len;
        if (strncmp(e.game, tag, sizeof(e.game)) != 0) {
            continue;
        }
        if (!e.raw_len || e.raw_len > (64u << 20)) {
            return NULL;
        }
        uint8_t *raw = g_malloc(e.raw_len);
        size_t dlen = 0;
        void *items = NULL;
        void *inf = rinflate_new(15);
        if (inf) {
            rinflate_set_in(inf, z, e.z_len);
            rinflate_set_out(inf, raw, e.raw_len);
            if (rinflate_process(inf, NULL, &dlen) == RDEFLATE_PROCESS_END &&
                dlen == e.raw_len) {
                *length = dlen;
                items = raw;
                raw = NULL;
            }
            rinflate_free(inf);
        }
        g_free(raw);
        return items;
    }
    return NULL;
}

static uint8_t *seed_dict_open(size_t *length)
{
    return seed_dict_open_entry(pgraph_seed_game_tag(), length);
}

/* of the running title (nv2a_set_title_id), 0: not known */
static retro_atomic_int_t seed_title;

void nv2a_set_title_id(uint32_t title)
{
    if ((uint32_t)retro_atomic_load_relaxed_int(&seed_title) != title) {
        retro_atomic_store_relaxed_int(&seed_title, (int)title);
    }
}

bool pgraph_seed_title_known(void)
{
    return retro_atomic_load_relaxed_int(&seed_title) != 0;
}

void *pgraph_seed_title_read(int section, size_t itemsize, unsigned *count)
{
    char name[sizeof_field(SeedDictEntry, game)];
    size_t length;
    uint8_t *raw;
    void *items;

    *count = 0;
    snprintf(name, sizeof(name), "title:%08x",
             (unsigned)retro_atomic_load_relaxed_int(&seed_title));
    raw = seed_dict_open_entry(name, &length);
    items = raw ? seed_find(raw, length, section, itemsize, count) : NULL;
    g_free(raw);
    return items;
}

void *pgraph_seed_dict_read(int section, size_t itemsize, unsigned *count)
{
    size_t length;
    uint8_t *raw = seed_dict_open(&length);
    *count = 0;
    void *items = raw ? seed_find(raw, length, section, itemsize, count) : NULL;
    g_free(raw);
    return items;
}

static void seed_read_batch(PGRAPHSeedRead *reads, size_t count, bool first_only)
{
    if (!count) {
        return;
    }
    for (size_t i = 0; i < count; i++) {
        reads[i].items = NULL;
        reads[i].count = reads[i].dict_count = 0;
    }
    XemuFileMap mapping = { 0 };
    char *path = seed_path();
    bool mapped = path && xemu_file_map(&mapping, path);
    g_free(path);
    size_t length;
    uint8_t *raw = seed_dict_open(&length);
    for (size_t i = 0; i < count; i++) {
        PGRAPHSeedRead *read = &reads[i];
        unsigned local_count = 0, dict_count = 0;
        const void *local = mapped ? seed_find_view(mapping.data, mapping.len,
                          read->section, read->itemsize, &local_count) : NULL;
        const void *dict = raw ? seed_find_view(raw, length, read->section,
                                          read->itemsize, &dict_count) : NULL;
        size_t total = (size_t)local_count + dict_count;
        if (!total || !read->itemsize || total > UINT_MAX ||
            total > SIZE_MAX / read->itemsize) {
            continue;
        }
        /* Borrow both inputs until their one final allocation is populated. */
        uint8_t *items = g_malloc(total * read->itemsize);
        if (local_count) {
            memcpy(items, local, (size_t)local_count * read->itemsize);
        }
        if (dict_count) {
            memcpy(items + (size_t)local_count * read->itemsize, dict,
                   (size_t)dict_count * read->itemsize);
        }
        read->items = items;
        read->count = total;
        read->dict_count = dict_count;
        if (first_only) {
            break;
        }
    }
    if (mapped) {
        xemu_file_unmap(&mapping);
    }
    g_free(raw);
}

void pgraph_seed_read_combined(PGRAPHSeedRead *reads, size_t count)
{
    seed_read_batch(reads, count, false);
}

void pgraph_seed_read_first(PGRAPHSeedRead *reads, size_t count)
{
    seed_read_batch(reads, count, true);
}

struct SeedRewrite {
    int section;
    RFILE *file;
    uint32_t nsections;
    bool ok;
};

static bool seed_stream_write(RFILE *file, const void *data, uint64_t size)
{
    return !size || (size <= INT64_MAX &&
                    filestream_write(file, data, (int64_t)size) == (int64_t)size);
}

static bool seed_rewrite_visit(const SeedSection *sec, const uint8_t *items,
                               void *opaque)
{
    struct SeedRewrite *w = opaque;
    if (sec->id == (uint32_t)w->section) {
        return true;
    }
    if (!w->file) {
        w->nsections++;
    } else {
        /* seed_walk validated this original contiguous header/payload span. */
        w->ok = seed_stream_write(w->file, items - sizeof(*sec),
                        sizeof(*sec) + (uint64_t)sec->itemsize * sec->count);
    }
    return w->ok;
}

bool pgraph_seed_write(int section, size_t itemsize, const void *items,
                       unsigned count)
{
    char *path = seed_path();
    if (!path || !count || count > SEED_MAX_ITEMS ||
        itemsize > UINT32_MAX || itemsize > SIZE_MAX / count) {
        g_free(path);
        return false;
    }
    XemuFileMap old = { 0 };
    bool mapped = xemu_file_map(&old, path);
    struct SeedRewrite w = { .section = section, .ok = true };
    if (mapped) {
        seed_walk(old.data, old.len, seed_rewrite_visit, &w);
    }
    SeedHeader hdr = { .magic = SEED_MAGIC, .version = SEED_VERSION,
                       .nsections = w.nsections + 1 };
    w.file = filestream_open_atomic(path);
    if (w.file) {
        w.ok = seed_stream_write(w.file, &hdr, sizeof(hdr));
        if (w.ok && mapped) {
            seed_walk(old.data, old.len, seed_rewrite_visit, &w);
        }
        SeedSection sec = { .id = section, .itemsize = itemsize, .count = count };
        w.ok = w.ok && seed_stream_write(w.file, &sec, sizeof(sec)) &&
               seed_stream_write(w.file, items, (uint64_t)itemsize * count);
    }
    /* Borrowed spans are consumed before unmapping; replacement follows it. */
    if (mapped) {
        xemu_file_unmap(&old);
    }
    int result = w.file ? filestream_commit_atomic(w.file, path, w.ok) : -1;
    if (result == 1) {
        /* Match write_file_atomic: discard a complete but unrenamed temp. */
        filestream_finish_atomic(path, false);
    }
    g_free(path);
    return result == 0;
}

GHashTable *pgraph_seed_hash_set_new(void)
{
    return g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
}

bool pgraph_seed_hash_set_add(GHashTable *set, uint64_t h)
{
    if (g_hash_table_contains(set, &h)) {
        return false;
    }
    g_hash_table_add(set, g_memdup2(&h, sizeof(h)));
    return true;
}

unsigned pgraph_seed_merge(int section, size_t itemsize, const void *items,
                           unsigned count, unsigned cap, unsigned *total)
{
    unsigned n_disk = 0;
    char *path = seed_path();
    XemuFileMap mapping;
    bool mapped = path && xemu_file_map(&mapping, path);
    const uint8_t *disk = mapped ?
        seed_find_view(mapping.data, mapping.len, section, itemsize, &n_disk) :
        NULL;
    g_free(path);
    GHashTable *seen = pgraph_seed_hash_set_new();
    GPtrArray *records = g_ptr_array_new();
    unsigned n = 0, added = 0;

    for (unsigned i = 0; i < n_disk; i++) {
        const uint8_t *it = disk + (size_t)i * itemsize;
        if (pgraph_seed_hash_set_add(seen, xxh3_64(it, itemsize, 0))) {
            g_ptr_array_add(records, (gpointer)it);
            n++;
        }
    }
    for (unsigned i = 0; i < count && n < cap; i++) {
        const uint8_t *it = (const uint8_t *)items + (size_t)i * itemsize;
        if (pgraph_seed_hash_set_add(seen, xxh3_64(it, itemsize, 0))) {
            g_ptr_array_add(records, (gpointer)it);
            n++;
            added++;
        }
    }
    /* Unchanged seeds need no payload allocation or record copies. Keep
     * only borrowed references until deduplication proves a write is needed. */
    uint8_t *out = NULL;
    if (added && itemsize) {
        out = g_malloc_n(n, itemsize);
        for (unsigned i = 0; i < n; i++) {
            memcpy(out + (size_t)i * itemsize, records->pdata[i], itemsize);
        }
    }
    g_ptr_array_free(records, TRUE);
    /* No borrowed record survives the merge. Release the file mapping before
     * rewriting the seed file, including on Windows. */
    if (mapped) {
        xemu_file_unmap(&mapping);
    }
    if (added && !pgraph_seed_write(section, itemsize, out, n)) {
        added = 0;
    }
    *total = n;
    g_free(out);
    g_hash_table_destroy(seen);
    return added;
}
