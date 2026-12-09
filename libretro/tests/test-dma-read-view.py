# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual owned-source DMA state machine and backend range/capability query."""
from pathlib import Path
import os,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
s=(r/'block/libretro-disk.c').read_text()
a=s.index('size_t lr_disk_read_view_max(');b=s.index('uint64_t lr_disk_read_identity(',a)
query=s[a:b].replace('lr_disk_read_view_max(', 'actual_view_limit(')
a=b;b=s.index('static bool lr_chd_provider_ready(',a)
query+=s[a:b]
core=(r/'hw/ide/core.c').read_text()
a=core.index('static bool ide_abandon_dma_view(');b=core.index('/**',a)
ide=core[a:b]
a=core.index('static void ide_cd_change_cb(');b=core.index('static void ide_cd_eject_request_cb(',a)
media=core[a:b].replace('Error **errp', 'Error **errp __attribute__((unused))')
code=Path(__file__).with_suffix('.c').read_text().replace('/* QUERY */',query).replace('/* IDE HELPER */',ide).replace('/* MEDIA CALLBACK */',media)
negative=os.environ.get('DMA_VIEW_CACHE_NEGATIVE')=='1'
if negative:
    dma=(r/'system/dma-read-view.inc').read_text()
    before='if (!lr_doa3_cache_mapped_destination_safe(mem, n)) {'
    assert dma.count(before)==1
    dma=dma.replace(before,'if (false && !lr_doa3_cache_mapped_destination_safe(mem, n)) {')
    code=code.replace('#include "system/dma-read-view.inc"',dma)
with tempfile.TemporaryDirectory(prefix='dma-read-view-') as tmp:
    p=Path(tmp);(p/'test.c').write_text(code)
    binary=os.environ.get('DMA_VIEW_BINARY',str(p/'test'))
    flags=shlex.split(os.environ.get('DMA_VIEW_CFLAGS',
                        '-static' if 'mingw' in cc else '-fsanitize=address,undefined'))
    subprocess.run([cc,'-O2','-g','-std=gnu11','-Wall','-Wextra','-Werror',*flags,
                    '-I'+str(r),str(p/'test.c'),'-o',binary],check=True)
    if not os.environ.get('DMA_VIEW_SKIP_RUN'):
        result=subprocess.run([binary],capture_output=True,text=True,timeout=60)
        if negative:
            assert result.returncode and 'result==-EINVAL' in result.stderr,result.stdout+result.stderr
            print('PASS omitted late cache-alias guard rejected before a passing DMA suite')
        else:
            assert result.returncode==0,result.stdout+result.stderr
            print(result.stdout.strip())
