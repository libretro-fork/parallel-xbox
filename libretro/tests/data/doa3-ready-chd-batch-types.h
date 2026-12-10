/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Fixed metadata transport seam; actual decoder/wrapper have separate tests. */
typedef struct {
    void *request[2]; uint64_t offset; size_t length; unsigned count;
} LRCHDBatch;
typedef struct {
    LRCHDBatch decoded; uintptr_t backend_identity, decoder_identity;
    uint64_t media_id,image_base,disc_bytes,offset; size_t length;
    uint8_t raw_sha1[20],sha1[20];
} LRDiskCHDBatch;
typedef struct { const void *data; size_t length; uint64_t offset; } LRCHDSpan;
