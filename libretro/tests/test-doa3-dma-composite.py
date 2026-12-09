#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free actual request pool, composite provider and DMA integration."""
from pathlib import Path
import os,re,shlex,subprocess,tempfile
r=Path(__file__).resolve().parents[2]
def fn(text,name):
 m=re.search(r'^.*\b'+name+r'\([^;{]*\)\s*\{',text,re.M);assert m,name
 a=m.start();b=text.index('{',a)+1;depth=1
 while depth:depth+=(text[b]=='{')-(text[b]=='}');b+=1
 return text[a:b]
s=(r/'block/libretro-disk.c').read_text();cache=(r/'patches/doa3/xemu-doa3-sector-cache.inc').read_text()
req=re.search(r'typedef struct LRDiskReq \{.*?\} LRDiskReq;',s,re.S).group()
view=re.search(r'typedef struct Doa3CacheView \{.*?\} Doa3CacheView;',cache,re.S).group()
request_code=fn(s,'lr_disk_req_done')+'\n'+fn(s,'lr_disk_submit')
cache_code='\n'.join(fn(cache,n)for n in ['doa3_cache_view_release','lr_doa3_cache_mapped_destination_safe','lr_doa3_cache_is_composite','lr_doa3_cache_read_slice','doa3_cache_dma_composite','lr_disk_aio_read_view_dma'])
code=Path(__file__).with_suffix('.c').read_text().replace('/* REQUEST TYPE */',req).replace('/* REQUEST FUNCTIONS */',request_code).replace('/* VIEW TYPE */',view).replace('/* CACHE FUNCTIONS */',cache_code)
negative=os.environ.get('DOA3_COMPOSITE_FLAT_NEGATIVE')=='1'
if negative:
 dma=(r/'system/dma-read-view.inc').read_text();before='if (r->composite) {';assert dma.count(before)==1
 dma=dma.replace(before,'if (false && r->composite) {');code=code.replace('#include "system/dma-read-view.inc"',dma)
with tempfile.TemporaryDirectory()as d:
 p=Path(d);src=p/'integration.c';src.write_text(code);exe=p/'integration'
 subprocess.run(shlex.split(os.environ.get('CC','cc'))+['-std=gnu11','-O1','-Wall','-Wextra','-Werror','-I'+str(r),*shlex.split(os.environ.get('CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all')),str(src),'-o',str(exe)],check=True)
 x=subprocess.run([*shlex.split(os.environ.get('DOA3_STAGE_RUNNER','')),str(exe)],capture_output=True,text=True)
 if negative:
  assert x.returncode and ('AddressSanitizer' in x.stderr or 'memcmp' in x.stderr),x.stdout+x.stderr
  print('PASS missing composite slice mutant rejected on NONCONTIGUOUS source')
 else:
  assert not x.returncode,x.stdout+x.stderr
  print(x.stdout.strip())
