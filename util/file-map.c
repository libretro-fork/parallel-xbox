/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/file-map.h"
#include <streams/file_stream.h>

bool xemu_file_map(XemuFileMap *m, const char *path)
{
    RFILE *f = NULL;
    int64_t len = 0;
    void *buf = NULL;

    m->data = NULL;
    m->len = 0;
    m->file = NULL;
    m->owned = NULL;
    if (!path || !path[0]) {
        return false;
    }
    /* One open: the mapping where there is one, else read straight into
     * the buffer the caller keeps. */
    if (!filestream_read_file_or_map(path, &buf, &len,
                                     RETRO_VFS_FILE_ACCESS_HINT_FREQUENT_ACCESS,
                                     &f)) {
        return false;
    }
    if (len < 0 || (uint64_t)len > SIZE_MAX) {
        if (f) {
            filestream_close(f);
        } else {
            free(buf);
        }
        return false;
    }
    if (f) {
        m->file = f;
    } else if (len == 0) {
        free(buf);
        return true;
    } else {
        m->owned = buf;
    }
    m->data = buf;
    m->len = (size_t)len;
    return true;
}

void xemu_file_unmap(XemuFileMap *m)
{
    if (m->file) {
        filestream_close(m->file);
    }
    free(m->owned);
    m->data = NULL;
    m->len = 0;
    m->file = NULL;
    m->owned = NULL;
}
