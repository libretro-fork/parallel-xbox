#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Asset-free guest-cache recurrence and production provider/state contracts."""
from pathlib import Path
import os,shlex,subprocess,tempfile,sys
root=Path(__file__).resolve().parents[2]
cc=shlex.split(os.environ.get('CC','cc'));runner=shlex.split(os.environ.get('DOA3_STAGE_RUNNER',''))
flags=shlex.split(os.environ.get('CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
with tempfile.TemporaryDirectory() as d:
 d=Path(d)
 for name in ['cache','provider','provider-noassert','provider-sideeffect-negative','provider-noownership-negative','provider-fill-read-negative','provider-fill-repeat-negative','provider-marker-read-negative','provider-rollback-negative','provider-second-release-negative','cache-map-negative','cache-cross-negative','cache-pins-negative']:
  provider=name.startswith('provider')
  source=root/'libretro/tests'/('test-doa3-sector-'+('provider' if provider else 'cache')+'.c')
  if provider:
   actual=(root/'patches/doa3/xemu-doa3-sector-cache.inc').read_text().replace('#include "system/address-spaces.h"','').replace('#include "system/dma.h"','')
   if name=='provider-noownership-negative':
    before='static void doa3_cache_miss_done(void *opaque,int ret)\n{\n    LR_DSP_EXTERNAL_GUARD;'
    assert actual.count(before)==1
    actual=actual.replace(before,'static void doa3_cache_miss_done(void *opaque,int ret)\n{')
   if name=='provider-marker-read-negative':
    before='    lr_dsp_ownership_callback(NULL,mr,offset,DOA3_SECTOR_META,!restore);\n    uint32_t mapping=restore?doa3_sector_u32(guest+DOA3_SECTOR_MAP_OFFSET):DOA3_SECTOR_MAP_FOLD;'
    after='    uint32_t mapping=restore?doa3_sector_u32(guest+DOA3_SECTOR_MAP_OFFSET):DOA3_SECTOR_MAP_FOLD;\n    lr_dsp_ownership_callback(NULL,mr,offset,DOA3_SECTOR_META,!restore);'
    assert actual.count(before)==1
    actual=actual.replace(before,after)
   if name=='provider-fill-read-negative':
    before='            lr_dsp_ownership_callback(NULL,doa3_cache.mr,\n                doa3_cache.mr_offset+DOA3_SECTOR_TAGS+slot*4,span*4,false);'
    assert actual.count(before)==1
    actual=actual.replace(before,'')
   if name=='provider-fill-repeat-negative':
    before='doa3_sector_u32(doa3_sector_tag(&doa3_cache.core,slot))==expected'
    assert actual.count(before)==1
    actual=actual.replace(before,'false')
   if name=='provider-rollback-negative':
    before='bool rolled_back=doa3_sector_release(&doa3_cache.core,slot,count);'
    assert actual.count(before)==1
    actual=actual.replace(before,'bool rolled_back=true;assert(doa3_sector_release(&doa3_cache.core,slot,count));')
   if name=='provider-second-release-negative':
    before='bool second_released=doa3_sector_release(&doa3_cache.core,v->slot2,v->count2);'
    assert actual.count(before)==1
    actual=actual.replace(before,'bool second_released=true;assert(doa3_sector_release(&doa3_cache.core,v->slot2,v->count2));')
   if name=='provider-sideeffect-negative':
    before='bool released=doa3_sector_release(&doa3_cache.core,v->slot,v->count);'
    assert actual.count(before)==1
    actual=actual.replace(before,'bool released=true;assert(doa3_sector_release(&doa3_cache.core,v->slot,v->count));')
   if name in ['provider-noassert','provider-sideeffect-negative','provider-rollback-negative','provider-second-release-negative']:
    # Model NDEBUG only for production assertions; fixture checks stay enabled.
    actual='#define DOA3_CACHE_RUNTIME_ASSERT(x) ((void)0)\n'+actual.replace('assert(','DOA3_CACHE_RUNTIME_ASSERT(')
   code=source.read_text().replace('/* PRODUCTION */',actual)
   source=d/'provider.c';source.write_text(code)
  if name.startswith('cache-'):
   core=(root/'patches/doa3/xemu-doa3-sector-cache-core.h').read_text()
   if name=='cache-map-negative':
    before='doa3_sector_slot(&selected,tag-1)!=slot'
    core=core.replace(before,'(doa3_sector_slot(&selected,tag-1)!=slot && false)')
   elif name=='cache-cross-negative':
    before='if(doa3_sector_span(c,sector,n)!=n)return NULL;'
    core=core.replace(before,'if(c->mapping==DOA3_SECTOR_MAP_DIRECT && doa3_sector_span(c,sector,n)!=n)return NULL;')
   else:
    before='if(c->pins[slot])continue;'
    core=core.replace(before,'if(c->pins[slot] && false)continue;')
   assert before in (root/'patches/doa3/xemu-doa3-sector-cache-core.h').read_text()
   (d/'xemu-doa3-sector-cache-core.h').write_text(core)
   code=source.read_text().replace('../../patches/doa3/xemu-doa3-sector-cache-core.h','xemu-doa3-sector-cache-core.h')
   source=d/'core.c';source.write_text(code)
  exe=d/name
  subprocess.run(cc+['-std=gnu11','-O1','-Wall','-Wextra','-Werror','-I'+str(root),'-I'+str(root/'patches/doa3'),*flags,str(source),'-o',str(exe)],check=True)
  result=subprocess.run(runner+[str(exe)],capture_output=True,text=True,timeout=60)
  if name.startswith('cache-'):
   assert result.returncode,result.stdout+result.stderr
   print('PASS folded-cache mutation rejected: '+name)
  elif name=='provider-noownership-negative':
   assert result.returncode and 'external_depth' in result.stderr,result.stdout+result.stderr
   print('PASS omitted cold-fill ownership guard rejected')
  elif name in ['provider-rollback-negative','provider-second-release-negative']:
   assert result.returncode and 'composite_tests' in result.stderr,result.stdout+result.stderr
   print('PASS composite pin lifetime mutant rejected with assertions disabled: '+name)
  elif name=='provider-marker-read-negative':
   assert result.returncode and 'mapping_restore_tests' in result.stderr,result.stdout+result.stderr
   print('PASS decode-before-ownership marker mutant rejected')
  elif name in ['provider-fill-read-negative','provider-fill-repeat-negative','provider-marker-read-negative','provider-rollback-negative','provider-second-release-negative','cache-map-negative','cache-cross-negative','cache-pins-negative']:
   assert result.returncode and ('read_bytes-r==16' in result.stderr or 'write_bytes-w==2052' in result.stderr),result.stdout+result.stderr
   print('PASS selective-fill ownership/copy mutant rejected: '+name)
  elif name=='provider-sideeffect-negative':
   assert result.returncode and 'lr_doa3_cache_disable' in result.stderr,result.stdout+result.stderr
   print('PASS assertion-only unpin mutant rejected with production assertions disabled')
  else:
   assert result.returncode==0,result.stdout+result.stderr
   print(result.stdout.strip())

subprocess.run([sys.executable,str(root/"libretro/tests/test-doa3-cache-map-replay.py")],check=True)
subprocess.run([sys.executable,str(root/"libretro/tests/test-doa3-dma-composite.py")],check=True)
env=os.environ.copy();env['DOA3_COMPOSITE_FLAT_NEGATIVE']='1'
subprocess.run([sys.executable,str(root/"libretro/tests/test-doa3-dma-composite.py")],env=env,check=True)
