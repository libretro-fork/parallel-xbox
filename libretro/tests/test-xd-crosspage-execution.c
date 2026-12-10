/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Injected beside the unchanged 32-bit compatibility-mode oracle support.
 * Production xd_translate executes only the crossing first instruction.
 * No game assets or alternative arithmetic implementation are used. */
#include <assert.h>
static const unsigned cross_cuts[] = {1,2,1,2,3,4,5,6};
int parent_xd_translate(const XDConfig*,XDBlock*);
static void cross_ordinary_identity(const XDConfig *cfg,const XDBlock *input)
{
    uint8_t a[XD_CODE_BOUND(1)],b[XD_CODE_BOUND(1)];
    XDBlock x=*input,y=*input;
    x.pc=y.pc=LOW_BASE+0x1000;x.out=a;y.out=b;
    int n=xd_translate(cfg,&x),m=parent_xd_translate(cfg,&y);
    assert(n==m && x.out_len==y.out_len && !memcmp(a,b,x.out_len));
}
static void cross_case(unsigned n)
{
    static int mapped;
    if (!mapped) {
        float *table=mmap((void *)(uintptr_t)0x1bf000,4096,
            PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0);
        if(table==MAP_FAILED){perror("table mmap");exit(2);}
        for(unsigned i=0;i<1024;i++)table[i]=(float)((int)i-512)*0.125f;
        if(mprotect(table,4096,PROT_READ)){perror("table readonly");exit(2);}
        mapped=1;
    }
    xd_cross_pc=LOW_BASE+0x8000-cross_cuts[n];
    build_stub();
}
