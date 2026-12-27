/*
 * QEMU Executable loader
 *
 * Copyright (c) 2006 Fabrice Bellard
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "qemu/osdep.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "system/reset.h"
#include "hw/loader.h"
#include "qapi/error.h"
#include "trace.h"

/* return the size or -1 if error */
int64_t get_image_size(const char *filename, Error **errp)
{
    int fd;
    int64_t size;
    fd = qemu_open(filename, O_RDONLY | O_BINARY, errp);
    if (fd < 0)
        return -1;
    size = lseek(fd, 0, SEEK_END);
    if (size < 0) {
        error_setg_errno(errp, errno, "lseek failure: %s", filename);
        return -1;
    }
    close(fd);
    return size;
}

/*
 * Images written to the machine's memory at reset. One whose place is ROM is
 * written once, as nothing in the machine can change it; the others keep
 * their data for the next reset.
 */
typedef struct Rom Rom;

struct Rom {
    const char *name;
    uint8_t *data;
    size_t size;
    hwaddr addr;
    bool isrom;
    QTAILQ_ENTRY(Rom) next;
};

static QTAILQ_HEAD(, Rom) roms = QTAILQ_HEAD_INITIALIZER(roms);

void rom_add_blob_fixed(const char *name, const void *blob, size_t len,
                        hwaddr addr)
{
    Rom *rom = g_new0(Rom, 1);

    rom->name = name;
    rom->data = g_memdup2(blob, len);
    rom->size = len;
    rom->addr = addr;
    QTAILQ_INSERT_TAIL(&roms, rom, next);
}

static void rom_reset(void *unused)
{
    Rom *rom;

    QTAILQ_FOREACH(rom, &roms, next) {
        if (!rom->data) {
            continue;
        }
        address_space_write_rom(&address_space_memory, rom->addr,
                                MEMTXATTRS_UNSPECIFIED, rom->data, rom->size);
        if (rom->isrom) {
            g_clear_pointer(&rom->data, g_free);
        }
        trace_loader_write_rom(rom->name, rom->addr, rom->size, rom->isrom);
    }
}

void rom_register_reset(void)
{
    MemoryRegionSection section;
    Rom *rom;

    QTAILQ_FOREACH(rom, &roms, next) {
        section = memory_region_find(get_system_memory(), rom->addr, 1);
        rom->isrom = int128_nz(section.size) &&
                     memory_region_is_rom(section.mr);
        memory_region_unref(section.mr);
    }
    qemu_register_reset(rom_reset, NULL);
}
