/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_PACKET_READ_H
#define XEMU_DOA3_PACKET_READ_H
/* Read the same predecessor and payload bytes with one fresh reader call when
 * they share a page. No lend or payload survives this invocation. Cross-page
 * packets retain bounded, separately admitted reads for every touched page. */
static inline bool doa3_packet_read(Doa3Read read, void *opaque,
                                    uint32_t address, unsigned size,
                                    uint8_t bytes[31])
{
    if (address < 16 || !size || size > 15 ||
        (uint64_t)address + size > (UINT64_C(1) << 32))
        return false;
    uint32_t first = address - 16;
    unsigned total = 16 + size;
    if (total <= 4096 - (first & 4095))
        return read(opaque, first, bytes, total);
    for (unsigned done = 0; done < total;) {
        unsigned n = 4096 - ((first + done) & 4095);
        if (n > total - done) n = total - done;
        if (!read(opaque, first + done, bytes + done, n)) return false;
        done += n;
    }
    return true;
}
#endif
