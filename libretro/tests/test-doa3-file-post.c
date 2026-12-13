#include <assert.h>
#include <stdio.h>
#include "xemu-doa3-file-post.h"

typedef struct {NmTerminalMetadata data;NonmotionObjectChain chain;unsigned calls,fail;} ReadFixture;
static bool read_fixture(void *opaque,uint32_t a,void *out,unsigned n)
{
    ReadFixture *f=opaque;
    if (++f->calls==f->fail) return false;
    uint32_t b=nmc_u32(f->data.M+4);
    if(a==f->chain.M+4&&n==4){memcpy(out,f->data.M+4,4);return true;}
    const uint32_t addresses[]={f->chain.U,f->chain.M,f->chain.O,f->chain.F,b,0xb2562c};
    const unsigned sizes[]={sizeof(f->data.U),sizeof(f->data.M),sizeof(f->data.O),sizeof(f->data.F),sizeof(f->data.B),4};
    const uint8_t *parts[]={f->data.U,f->data.M,f->data.O,f->data.F,f->data.B,f->data.depth};
    for(unsigned i=0;i<6;i++)if(a==addresses[i]&&n==sizes[i]){memcpy(out,parts[i],n);return true;}
    return false;
}

int main(void)
{
    unsigned mutations = 0;
    for (unsigned run = 0; run < 5; run++) {
        const uint32_t sizes[]={6144,8192,69632,77824,75776};
        uint32_t bytes = sizes[run];
        NmTerminalMetadata before, after;
        uint8_t *raw = (uint8_t *)&before;
        for (unsigned i = 0; i < sizeof(before); i++) raw[i] = (uint8_t)(i * 37 + 19);
        before.M[0] = 1; before.M[1] = 2; before.M[2] = 1; before.M[3] = 0;
        nm_post_u32(before.M + 0x34, 0); nm_post_u32(before.M + 0x38, 0);
        nm_post_u32(before.B + 0xc, 0); nm_post_u32(before.depth, 0);
        after = before;
        nm_post_u32(after.B + 0xc, bytes); nm_post_u32(after.M + 0x34, bytes);
        after.M[1] = 3; after.M[2] = 0; after.M[3] = 0;
        assert(nm_terminal_post_matches(&before, &after, bytes));
        for (unsigned i = 0; i < sizeof(after); i++) {
            uint8_t *p = (uint8_t *)&after; p[i] ^= 1;
            assert(!nm_terminal_post_matches(&before, &after, bytes));
            p[i] ^= 1; mutations++;
        }
        assert(!nm_terminal_post_matches(&before, &before, bytes));
        assert(!nm_terminal_post_matches(&before, &after, 0));
        assert(!nm_terminal_post_matches(NULL, &after, bytes));
        before.depth[0] = 1;
        assert(!nm_terminal_post_matches(&before, &after, bytes));
    }
    ReadFixture f={0};
    f.chain=(NonmotionObjectChain){.U=0xc07a40,.M=0xc05cc0,.O=0xb24ff0,.F=0xbfa920,.V=0x3bef68,.handle=0x1c};
    nm_post_u32(f.data.U+4,f.chain.M);nm_post_u32(f.data.U+8,0xc09500);
    nm_post_u32(f.data.M+4,0xc09500);nm_post_u32(f.data.M+8,f.chain.O);
    nm_post_u32(f.data.O,f.chain.V);nm_post_u32(f.data.O+4,f.chain.F);
    nm_post_u32(f.data.F+0x128,f.chain.handle);nm_post_u32(f.data.F+0x13c,f.chain.F);
    nm_post_u32(f.data.B,0x3beeb8);
    NmTerminalMetadata captured,sentinel;
    assert(nm_terminal_capture(read_fixture,&f,&f.chain,&captured));
    assert(!memcmp(&captured,&f.data,sizeof(captured)));
    memset(&sentinel,0xa5,sizeof(sentinel));
    for(unsigned i=1;i<=7;i++){
        captured=sentinel;f.calls=0;f.fail=i;
        assert(!nm_terminal_capture(read_fixture,&f,&f.chain,&captured));
        assert(!memcmp(&captured,&sentinel,sizeof(captured)));
    }
    f.fail=0;f.calls=0;f.data.U[4]^=1;captured=sentinel;
    assert(!nm_terminal_capture(read_fixture,&f,&f.chain,&captured));
    assert(!memcmp(&captured,&sentinel,sizeof(captured)));
    f.data.U[4]^=1;f.chain.M=UINT32_MAX;f.calls=0;
    assert(!nm_terminal_capture(read_fixture,&f,&f.chain,&captured)&&!f.calls);
    printf("PASS native metadata oracle: five sizes, %u changed-byte refusals, admission/frontier controls\n", mutations);
    return 0;
}
