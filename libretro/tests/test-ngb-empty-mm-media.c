/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "xemu-ngb-empty-mm-media.h"
static unsigned controls,calls,fail_at,total,max_read;
static uint8_t image[0x18000];
static bool read_image(void *opaque,uint64_t at,void *p,unsigned n)
{
    (void)opaque;calls++;total+=n;if(n>max_read)max_read=n;
    if(calls==fail_at||at>sizeof(image)||n>sizeof(image)-at)return false;
    memcpy(p,image+at,n);return true;
}
static void put(uint64_t at,uint64_t v,unsigned n){ngb_empty_mm_put(image+at,v,n);}
static void fresh(void)
{
    memset(image,0,sizeof(image));calls=fail_at=total=max_read=0;
    memcpy(image+65536,"MICROSOFT*XBOX*MEDIA",20);
    memcpy(image+65536+2028,"MICROSOFT*XBOX*MEDIA",20);
    put(65536+20,0x11000/2048,4);put(65536+24,0x800,4);
    put(0x11000+4,0x12000/2048,4);put(0x11000+8,0x3000,4);
    image[0x11000+13]=11;memcpy(image+0x11000+14,"default.xbe",11);
    memcpy(image+0x12000,"XBEH",4);put(0x12104,0x10000,4);
    put(0x12118,0x10400,4);put(0x12400,0x1d0,4);
    put(0x12408,0x5443000d,4);
}
static NgbEmptyMmState identity(void)
{
    NgbEmptyMmState s={0};assert(ngb_empty_media_identity(read_image,NULL,sizeof(image),&s));
    controls++;assert(s.title_id==0x5443000d&&s.certificate_bytes==ngb_io_u32(image+0x12400)&&
                     s.xbe_bytes==0x3000&&s.partition_base==0);
    controls++;return s;
}
static void refuses(uint64_t bytes)
{
    NgbEmptyMmState s,saved;memset(&s,0xa5,sizeof(s));saved=s;
    assert(!ngb_empty_media_identity(read_image,NULL,bytes,&s));
    assert(!memcmp(&s,&saved,sizeof(s)));controls++;
}
int main(void)
{
    fresh();NgbEmptyMmState original=identity();unsigned reads=calls;
    assert(total<32768&&max_read<=2048&&reads<256);controls++;
    for(unsigned i=1;i<=reads;i++){fresh();fail_at=i;refuses(sizeof(image));}
    fresh();assert(!ngb_empty_media_identity(NULL,NULL,sizeof(image),&original));controls++;
    assert(!ngb_empty_media_identity(read_image,NULL,sizeof(image),NULL));controls++;
    for(unsigned i=0;i<20;i++){
        fresh();image[65536+i]^=1;refuses(sizeof(image));
        fresh();image[65536+2028+i]^=1;refuses(sizeof(image));
    }
    fresh();put(0x12118,0xffff,4);refuses(sizeof(image));
    fresh();put(0x12118,0x10150,4);put(0x12150,16,4);
    put(0x12158,0x5443000d,4);refuses(sizeof(image));
    fresh();put(0x12118,0xffffffff,4);refuses(sizeof(image));
    const unsigned invalid_cert[]={0,1,15,4097,0xffffffff};
    for(unsigned i=0;i<sizeof(invalid_cert)/sizeof(*invalid_cert);i++){
        fresh();put(0x12400,invalid_cert[i],4);refuses(sizeof(image));
        assert(calls==5);controls++;
    }
    fresh();put(0x11000+8,0x500,4);refuses(sizeof(image));
    fresh();image[0x11000+12]=16;refuses(sizeof(image));
    fresh();put(65536+24,13,4);refuses(sizeof(image));
    fresh();put(65536+24,0x800001,4);refuses(sizeof(image));
    fresh();put(65536+20,0xffffffff,4);refuses(sizeof(image));
    fresh();image[0x12000]='Y';refuses(sizeof(image));
    fresh();refuses(0x107ff);refuses(UINT64_MAX);
    /* A repeated directory node must terminate without reading the whole tree. */
    fresh();memcpy(image+0x11000+14,"aaaaaaaaaaa",11);
    put(0x11000+2,8,2);memcpy(image+0x11020,image+0x11000,25);
    refuses(sizeof(image));assert(calls<256);controls++;
    /* All certificate metadata is part of identity, not only title ID. */
    fresh();original=identity();
    for(unsigned i=16;i<0x1d0;i++){
        fresh();image[0x12400+i]^=1;NgbEmptyMmState changed=identity();
        assert(!ngb_empty_mm_same_media(&original,&changed));controls++;
    }
    fresh();put(0x12400,4096,4);identity();
    fresh();put(0x12400,16,4);identity();
    /* Budget failure never calls the underlying reader or changes outputs. */
    NgbEmptyMediaReader r={.read=read_image,.bytes=sizeof(image),.calls=256};
    uint8_t b=0x5a;calls=0;assert(!ngb_empty_media_read(&r,0,&b,1)&&!calls&&b==0x5a);controls++;
    r.calls=0;r.transferred=32768;
    assert(!ngb_empty_media_read(&r,0,&b,1)&&!calls&&b==0x5a);controls++;
    assert(!ngb_empty_media_read(&r,0,&b,0)&&!calls);controls++;
    printf("PASS %u bounded metadata controls\n",controls);return 0;
}
