#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual admitted shape, sampler create-info and renderer-local cache identity."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
s=(r/'hw/xbox/nv2a/pgraph/vk/texture.c').read_text();common=(r/'hw/xbox/nv2a/pgraph/texture.c').read_text();h=(r/'hw/xbox/nv2a/pgraph/texture.h').read_text();ph=(r/'hw/xbox/nv2a/pgraph/pgraph.h').read_text();rh=(r/'hw/xbox/nv2a/pgraph/vk/renderer.h').read_text();const=(r/'hw/xbox/nv2a/pgraph/vk/constants.h').read_text()
def fn(src,n):
 m=re.search(r'^.*\b'+n+r'\([^;{]*\)\s*\{',src,re.M);assert m,n
 end=src.index('{',m.start())+1;depth=1
 while depth:depth+=(src[end]=='{')-(src[end]=='}');end+=1
 return src[m.start():end]
types='\n'.join(re.search(r'typedef struct '+n+r' \{.*?\} '+n+r';',text,re.S)[0] for n,text in [('TextureShape',h),('BasicColorFormatInfo',h),('VkSamplerCacheKey',rh)])+'\n#define VK_SAMPLER_CACHE_SIZE 512\n'
tables=re.search(r'^const BasicColorFormatInfo kelvin_color_format_info_map.*?^\};',common,re.M|re.S)[0]+'\n'+'\n'.join(re.search(r'^static const '+ty+' '+n+r'\[\] = \{.*?^\};',const,re.M|re.S)[0] for ty,n in [('VkFilter','pgraph_texture_min_filter_vk_map'),('VkFilter','pgraph_texture_mag_filter_vk_map'),('VkSamplerAddressMode','pgraph_texture_addr_vk_map')])
functions='\n'.join([fn(h,'pgraph_convert_lod_bias_to_float'),fn(ph,'pgraph_argb_pack32_to_rgba_float'),fn(common,'pgraph_get_texture_shape'),fn(common,'pgraph_texture_force_anisotropy'),fn(s,'lookup_texture_address_mode'),fn(s,'is_linear_filter_supported_for_format'),fn(s,'create_sampler_for_state'),fn(s,'sampler_cache_get'),fn(s,'sampler_cache_destroy')])
code=Path(__file__).with_suffix('.c').read_text().replace('/* TYPES */',types).replace('/* TABLES */',tables).replace('/* FUNCTIONS */',functions)
with tempfile.TemporaryDirectory(prefix='sampler-shape-') as tmp:
 p=Path(tmp);src=p/'t.c';exe=p/'t';cmd=[cc,'-O2','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-sign-compare','-Wno-missing-field-initializers','-I'+str(r),'-I'+str(r/'deps/vulkan-headers'),'-I'+str(r/'libretro-common/include')]+shlex.split(os.environ.get('CFLAGS',''))+[str(src),'-o',str(exe)]
 def run(text,negative=False):
  src.write_text(text);subprocess.run(cmd+(['-Wno-unneeded-internal-declaration'] if 'clang' in Path(cc).name else []),check=True);done=subprocess.run(shlex.split(os.environ.get('TEST_RUNNER',''))+[str(exe)],capture_output=True,timeout=30)
  if negative:assert done.returncode and b'same_info' in done.stderr,done.stderr
  else:assert not done.returncode,done.stderr;print(done.stdout.decode(),end='')
 run(code)
 if not os.environ.get('SKIP_MUTANTS'):
  for label,before in [('old-key-cube','    k.cubemap = state->cubemap;'),('old-key-border','    k.border = state->border;')]:
   assert before in code;run(code.replace(before,'',1),True);print('Required negative rejected:',label)
