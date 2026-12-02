# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual stream marker/bitmap operations: masks, ownership, boundaries and clear/read ordering."""
from pathlib import Path
import argparse
import ctypes
import os
import re
import shlex
import subprocess
import tempfile

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('checkout',type=Path)
p.add_argument('cc',nargs='?',default='cc')
p.add_argument('--runner',default='')
p.add_argument('--real-block-size',action='store_true')
p.add_argument('--trials',type=int,default=20000)
p.add_argument('--skip-faults',action='store_true')
p.add_argument('--keep',type=Path)
a=p.parse_args();r=a.checkout.resolve()

def function(text,name):
    m=re.search(r'^(?:static\s+inline\s+)?(?:void|bool|uint8_t)\s+'+name+r'\([^;{]*\)\s*\{',text,re.M)
    assert m,name
    end=text.index('{',m.start())+1
    depth=1
    while depth:
        depth+=(text[end]=='{')-(text[end]=='}')
        end+=1
    return text[m.start():end]

def defines(text,names):
    result=[]
    lines=text.splitlines()
    for i,line in enumerate(lines):
        if any(re.match(r'#define\s+'+name+r'(?:\s|\()',line) for name in names):
            value=line
            while value.endswith('\\'):
                i+=1;value+='\n'+lines[i]
            result.append(value)
    assert len(result)==len(names),(names,result)
    return '\n'.join(result)

phys=(r/'system/physmem.c').read_text()
mem=(r/'system/memory.c').read_text()
bit=(r/'include/qemu/bitops.h').read_text()
bitmap=(r/'util/bitmap.c').read_text()
headers=(r/'include/qemu/bitmap.h').read_text()
ram=(r/'include/exec/ramlist.h').read_text()
client_masks=defines((r/'include/system/physmem.h').read_text(),['DIRTY_CLIENTS_ALL'])
clients='\n'.join(x for x in ram.splitlines() if x.startswith('#define DIRTY_MEMORY_'))
lo=bit.index('#if ULONG_MAX');hi=bit.index('\n#endif',lo)+len('\n#endif')
access=bit[lo:hi]+'\n'+defines(bit,['BIT_MASK','BIT_WORD','BITS_PER_BYTE','BITS_PER_LONG'])
masks=defines(headers,['BITMAP_FIRST_WORD_MASK','BITMAP_LAST_WORD_MASK'])
ops='\n'.join([function(bit,'set_bit_atomic'),function(bitmap,'bitmap_set_atomic'),function(bitmap,'bitmap_test_and_clear_atomic')])
baseline=function(phys,'physical_memory_set_dirty_range').replace('void physical_memory_set_dirty_range(', 'void physical_memory_set_dirty_range_impl(',1)
stream=function(phys,'physical_memory_set_stream_dirty')
wrappers='\n'.join(function(mem,n) for n in ('memory_region_set_dirty','memory_region_set_stream_dirty'))
fixture=Path(__file__).with_suffix('.c').read_text()

def source(marker=stream,wrapper=wrappers):
    code=fixture
    for token,value in [('CLIENTS',clients),('CLIENT MASKS',client_masks),('BITMAP ACCESS',access),('BITMAP MASKS',masks),('BITMAP FUNCTIONS',ops),('BASELINE',baseline),('STREAM',marker),('WRAPPERS',wrapper)]:
        code=code.replace('/* '+token+' */',value)
    return code

# These are source-order contracts, in addition to the actual concurrent run.
assert 'bitmap_word_read(word)' in stream
assert stream.index('retro_atomic_thread_fence_seq_cst();')<stream.index('bitmap_word_read(word)')
assert 'memory_region_set_stream_dirty(d->ram, paddr, bytes_to_copy);' in (r/'hw/xbox/mcpx/apu/dsp/gp_ep.c').read_text()
assert 'memory_region_set_stream_dirty' in (r/'include/system/memory.h').read_text()
assert 'physical_memory_set_stream_dirty' in (r/'include/system/physmem.h').read_text()

env=os.environ.copy();env['PATH']=str(Path(a.cc).resolve().parent)+os.pathsep+env.get('PATH','')
if os.name=='nt':ctypes.windll.kernel32.SetErrorMode(0x8003)
runner=shlex.split(a.runner)
with tempfile.TemporaryDirectory(prefix='apu-stream-dirty-') as name:
    d=Path(name);src=d/'test.c';exe=d/('test.exe' if os.name=='nt' else 'test')
    cmd=[a.cc,'-O2','-std=gnu11','-fno-strict-aliasing','-Wall','-Wextra','-Werror','-Wno-sign-compare','-pthread',
         '-I'+str(r/'libretro-common/include'),'-I'+str(r/'include'),
         *shlex.split(os.environ.get('STREAM_DIRTY_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))]
    if a.real_block_size:cmd+=['-DREAL_BLOCK_SIZE']
    def build(code):
        src.write_text(code)
        subprocess.run(cmd+[str(src),'-o',str(exe)],check=True,env=env)
    code=source();build(code)
    subprocess.run(runner+[str(exe)],check=True,env=env,timeout=120)
    if a.trials:subprocess.run(runner+[str(exe),str(a.trials)],check=True,env=env,timeout=120)
    if a.keep:
        import shutil
        a.keep.mkdir(parents=True,exist_ok=False)
        shutil.copy2(src,a.keep/'test.c');shutil.copy2(exe,a.keep/exe.name)
    if not a.skip_faults and not a.real_block_size:
        variants=[
            ('missing store-to-scan fence',stream.replace('    retro_atomic_thread_fence_seq_cst();','    /* omitted publication fence */',1),wrappers),
            ('non-atomic scan',stream.replace('bitmap_word_read(word)','*word',1),wrappers),
            ('wrong bitmap client',stream.replace('ram_list.dirty_memory[client]','ram_list.dirty_memory[0]',1),wrappers),
            ('wrong physical bit',stream.replace('1UL << (offset % BITS_PER_LONG)','1UL',1),wrappers),
            ('logical instead of physical page',stream.replace('length > TARGET_PAGE_SIZE - (start & (TARGET_PAGE_SIZE - 1))','length > TARGET_PAGE_SIZE',1),wrappers),
            ('omit CODE client',stream.replace('if (!(mask & (1u << client)))','if (client==DIRTY_MEMORY_CODE || !(mask & (1u << client)))',1),wrappers),
            ('ended bitmap owner',stream.replace('WITH_RCU_READ_LOCK_GUARD()','WITHOUT_OWNER()',1),wrappers),
            ('duplicate skip fence',stream.replace('    retro_atomic_thread_fence_seq_cst();','    retro_atomic_thread_fence_seq_cst(); retro_atomic_thread_fence_seq_cst();',1),wrappers),
            ('drop RAM block base',stream,wrappers.replace('memory_region_get_ram_addr(mr) + addr,','addr,',1)),
            ('bypass alias fallback',stream,wrappers.replace('if (mr->alias) {\n        memory_region_set_dirty(mr, addr, size);','if (false && mr->alias) {\n        memory_region_set_dirty(mr, addr, size);',1)),
        ]
        for title,marker,wrapper in variants:
            mutated=source(marker,wrapper)
            assert mutated!=code,title
            build(mutated)
            result=subprocess.run(runner+[str(exe)],capture_output=True,env=env,timeout=120)
            assert result.returncode!=0 and b'FAIL stream-dirty' in result.stderr,(title,result.returncode,result.stderr[-500:])
            print('Required exact fault rejected:',title,flush=True)
