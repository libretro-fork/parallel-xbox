# SPDX-License-Identifier: GPL-2.0-or-later
"""Validate production query scopes and sample totals on Vulkan."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

repo=Path(sys.argv[1]).resolve()
source=(repo/'hw/xbox/nv2a/pgraph/vk/draw.c').read_text()
parts=[]
for name in ('begin_query','end_query','begin_render_pass','vk_cost_close_recorded_queries',
             'end_render_pass','vk_cost_probe_active','vk_cost_materialize','clear_needs_color_draw','begin_draw','end_draw'):
    match=re.search(r'^static (?:void|bool) '+name+r'\([^;{]*\)\s*\{',source,re.M);assert match,name
    end=source.index('{',match.start())+1;depth=1
    while depth:depth+=(source[end]=='{')-(source[end]=='}');end+=1
    parts.append(source[match.start():end])
code=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */','\n'.join(parts))
has_so='shader_objects_begin_rendering' in '\n'.join(parts)
header=(repo/'libretro/tests/vk-query-fixture.h').read_text()
needle='    bool host_query_reset,in_command_buffer,in_render_pass,in_draw;'
assert header.count(needle)==1
header=header.replace(needle,needle+'\n    struct {bool draw,rendering,bound,enabled,clear_draw;void *clear_vertex,*clear_fragment;} shader_objects;')
header=header.replace('#include "../../hw/xbox/nv2a/nv2a_regs.h"','#include "'+(repo/'hw/xbox/nv2a/nv2a_regs.h').as_posix()+'"')
code=code.replace('#include "vk-query-fixture.h"',header)
code='#define HAVE_OBJECT_ROUTE %d\n' % has_so+code
with tempfile.TemporaryDirectory(prefix='vk-query-scope-') as directory:
    folder=Path(directory);(folder/'test.c').write_text(code);exe=folder/('test.exe' if os.name=='nt' else 'test')
    command=[sys.argv[2] if len(sys.argv)>2 else 'gcc','-O2','-std=gnu11','-Wall','-Wextra','-Werror',
                    '-Wno-unused-parameter','-Wno-sign-compare',
                    '-I'+str(repo/'libretro/tests'),'-I'+str(repo/'deps/vulkan-headers'),str(folder/'test.c'),'-lvulkan','-o',str(exe)]
    subprocess.run(command,check=True)
    subprocess.run([str(exe)],check=True,timeout=30)
    if has_so:
        for name,before,after in [
            ('lost classic unbind','    shader_objects_unbind(r);','    /* omitted classic unbind */'),
            ('unexpected object route','r.shader_objects.bound=true;','r.shader_objects.bound=true;r.shader_objects.draw=true;')]:
            assert code.count(before)==(2 if name=='lost classic unbind' else 1),(name,code.count(before))
            (folder/'test.c').write_text(code.replace(before,after));subprocess.run(command,check=True)
            result=subprocess.run([str(exe)],capture_output=True,timeout=30)
            assert result.returncode and b'assert' in result.stderr.lower(),(name,result.stderr)
            print('Required Vulkan query fault rejected:',name)
