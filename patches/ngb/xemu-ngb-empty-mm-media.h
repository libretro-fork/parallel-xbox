/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_EMPTY_MM_MEDIA_H
#define XEMU_NGB_EMPTY_MM_MEDIA_H
#include "xemu-ngb-empty-mm-state.h"
#include "patches/ngb/xemu-ngb-fast-io-disc.h"

/* Identity of the logical mounted game partition. This is metadata identity,
 * not a replacement for the independent qualified-title/source admission.
 * Never retain optical data or read executable sections/asset payloads. */
typedef struct NgbEmptyMediaReader {
    NgbIoDiscRead read;
    void *opaque;
    uint64_t bytes, transferred;
    unsigned calls;
} NgbEmptyMediaReader;
static inline bool ngb_empty_media_read(void *opaque,uint64_t at,void *p,unsigned n)
{
    NgbEmptyMediaReader *r=opaque;
    if(!n||n>2048||r->calls>=256||r->transferred>32768||
       n>32768-r->transferred||at>r->bytes||n>r->bytes-at)return false;
    r->calls++;r->transferred+=n;
    return r->read(r->opaque,at,p,n);
}
static inline bool ngb_empty_media_identity(NgbIoDiscRead read,void *opaque,
                                           uint64_t bytes,NgbEmptyMmState *out)
{
    if(!read||!out||bytes<0x10800||bytes>INT64_MAX)return false;
    NgbEmptyMediaReader reader={.read=read,.opaque=opaque,.bytes=bytes};
    NgbIoDisc d={.read=ngb_empty_media_read,.opaque=&reader,.bytes=bytes};
    uint8_t descriptor[2048],header[0x178],scratch[64];
    uint64_t file;uint32_t size;
    if(!ngb_io_disc_read(&d,65536,descriptor,sizeof(descriptor))||
       memcmp(descriptor,"MICROSOFT*XBOX*MEDIA",20)||
       memcmp(descriptor+2028,"MICROSOFT*XBOX*MEDIA",20))return false;
    d.root=(uint64_t)ngb_io_u32(descriptor+20)*2048;
    d.root_bytes=ngb_io_u32(descriptor+24);
    if(d.root_bytes<14||d.root_bytes>8u*1024u*1024u||d.root>bytes||
       d.root_bytes>bytes-d.root||
       !ngb_io_disc_file(&d,"default.xbe",&file,&size)||size<sizeof(header)||
       !ngb_io_disc_read(&d,file,header,sizeof(header))||memcmp(header,"XBEH",4))return false;
    uint32_t base=ngb_io_u32(header+0x104),cert=ngb_io_u32(header+0x118);
    if(cert<base)return false;
    uint64_t cert_at=(uint64_t)cert-base;
    if(cert_at<sizeof(header)||cert_at>size||16>size-cert_at||
       !ngb_io_disc_read(&d,file+cert_at,scratch,16))return false;
    uint32_t cert_bytes=ngb_io_u32(scratch),title=ngb_io_u32(scratch+8);
    if(cert_bytes<16||cert_bytes>4096||cert_bytes>size-cert_at)return false;
    uint64_t hash=UINT64_C(14695981039346656037);
    hash=ngb_io_hash(hash,descriptor,sizeof(descriptor));
    hash=ngb_io_hash(hash,header,sizeof(header));
    /* Bind the directory-selected file extent without relying on host endian. */
    ngb_empty_mm_put(scratch,file,8);ngb_empty_mm_put(scratch+8,size,4);
    hash=ngb_io_hash(hash,scratch,12);
    for(unsigned at=0;at<cert_bytes;){
        unsigned n=cert_bytes-at<sizeof(scratch)?cert_bytes-at:sizeof(scratch);
        if(!ngb_io_disc_read(&d,file+cert_at+at,scratch,n))return false;
        hash=ngb_io_hash(hash,scratch,n);at+=n;
    }
    NgbEmptyMmState proposed={.version=1,.media_kind=NGB_EMPTY_MM_XISO,
        .title_id=title,.certificate_bytes=cert_bytes,.disc_bytes=bytes,
        .partition_base=0,.xbe_bytes=size,.media_tag=hash};
    if(!ngb_empty_mm_valid(&proposed))return false;
    *out=proposed;return true;
}
#endif
