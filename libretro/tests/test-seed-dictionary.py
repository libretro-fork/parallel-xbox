# SPDX-License-Identifier: GPL-2.0-or-later
"""Linux CI: validate the actual bundled dictionary with native stage selectors.
The source file is mapped; each zlib stream decodes into one final owned record
buffer. No decoded file, second payload buffer or whole-file read is needed.
"""
from pathlib import Path
import os,subprocess,sys,tempfile,struct,zlib
r=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
def function(source,name):
 a=source.index(name);b=source.index('{',a)+1;depth=1
 while depth:depth+=(source[b]=='{')-(source[b]=='}');b+=1
 return source[a:b]
native=(r/'hw/xbox/nv2a/pgraph/vk/shaders.c').read_text(encoding='utf-8')
selectors='\n'.join(function(native,'static bool '+name+'(') for name in ['vk_module_line_options','vk_module_triangle_options','vk_module_quad_options'])
selectors+='\n'+function((r/'hw/xbox/nv2a/pgraph/glsl/geom.c').read_text(encoding='utf-8'),'bool pgraph_glsl_need_geom(')
code=Path(__file__).with_suffix('.c').read_text().replace('/* SELECTORS */',selectors)
with tempfile.TemporaryDirectory(prefix='seed-dictionary-') as tmp:
 d=Path(tmp);(d/'qemu').mkdir();(d/'qemu/osdep.h').write_text('#include <stdint.h>\n#include <stddef.h>\n#include <stdbool.h>\n#include <stdlib.h>\n');(d/'qemu/mstring.h').write_text('typedef struct MString MString;\n')
 (d/'test.c').write_text(code);exe=d/'test'
 subprocess.run([cc,'-O2','-std=gnu11','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-fsanitize=address,undefined','-I'+str(d),'-I'+str(r),'-I'+str(r/'deps/spirv-headers/include'),str(d/'test.c'),str(r/'hw/xbox/nv2a/pgraph/spv/vsh.c'),str(r/'hw/xbox/nv2a/pgraph/spv/psh.c'),'-Wl,--gc-sections','-lz','-o',str(exe)],check=True)
 source=r/'data/shader_seeds.bin'
 # seed-title.py: an entry by title ID, replaced when made again, with the
 # states of a seed file as Direct3D writes them and every other entry kept
 # byte for byte; and the dictionary has the console title it ships with.
 names=lambda b:[b[12+i*40:44+i*40].rstrip(b'\0') for i in range(struct.unpack_from('<I',b,8)[0])]
 shipped=source.read_bytes();assert b'title:54430001' in names(shipped)
 copy=d/'dictionary.bin';copy.write_bytes(shipped);seed=d/'a.seed'
 for fill in (1,2):
  seed.write_bytes(struct.pack('<8I',0x44455358,1,1,0,5,8,3,0)+bytes([fill])*16+b'\3'*8)
  subprocess.run([sys.executable,str(r/'libretro/tests/seed-title.py'),str(copy),'0000abcd',str(seed)],check=True,stdout=subprocess.DEVNULL)
 made=copy.read_bytes();n=len(names(shipped));assert names(made)==names(shipped)+[b'title:0000abcd']
 assert made[12:12+n*40]==shipped[12:12+n*40]
 body=shipped[12+n*40:];assert made[12+(n+1)*40:][:len(body)]==body
 assert zlib.decompress(made[12+(n+1)*40+len(body):])==struct.pack('<8I',0x44455358,1,1,0,3,8,2,0)+b'\2'*8+b'\3'*8
 subprocess.run([str(exe),str(source)],check=True,timeout=60)
 bad=subprocess.run([str(exe),str(source),'--omit-migration'],capture_output=True,timeout=60)
 assert bad.returncode and b'fragment eligibility' in bad.stderr
 print('Required dictionary control rejected: omitted legacy migration')
 def fixture(raw,declared=None):
  compressed=zlib.compress(raw)
  return struct.pack('<III',0x44445358,1,1)+b'fixture'.ljust(32,b'\0')+struct.pack('<II',len(raw) if declared is None else declared,len(compressed))+compressed
 for label,data,reason in [
  ('truncated entries',struct.pack('<III',0x44445358,1,1),b'dictionary entries truncated'),
  ('stale Vulkan ABI',fixture(struct.pack('<IIII',0x44455358,1,1,0)+struct.pack('<IIII',3,1,1,0)+b'\0'),b'Vulkan state ABI mismatch'),
  ('missing Vulkan fixtures',fixture(struct.pack('<IIII',0x44455358,1,0,0)),b'fixture coverage decreased or absent'),
  ('short decoded owner',fixture(struct.pack('<IIII',0x44455358,1,0,0),4),b'decompression size mismatch'),
 ]:
  file=d/'bad.bin';file.write_bytes(data) # Tiny parser metadata witnesses only.
  result=subprocess.run([str(exe),str(file)],capture_output=True,timeout=30)
  assert result.returncode and reason in result.stderr,(label,result.stderr)
  print('Required dictionary control rejected:',label)
