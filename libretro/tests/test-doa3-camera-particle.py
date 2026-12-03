#!/usr/bin/env python3
"""Public synthetic overlap guards, plus optional original Ice Cave RAM proof."""
import argparse,os,shlex,subprocess,tempfile,re,struct
from pathlib import Path
p=argparse.ArgumentParser(description=__doc__);p.add_argument('--ram',type=Path);a=p.parse_args()
r=Path(__file__).resolve().parents[2];cc=shlex.split(os.environ.get('CC','cc'))
flags=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function']
# Public synthetic source exercises the unchanged production validation code.
# Only expected source/prefix hashes are substituted to describe a NOP fixture;
# helper payloads, caller identities, ranges and all validation branches remain.
def public_test():
 headers={n:(r/'patches/doa3'/n).read_text()for n in ['xemu-doa3-particles.h','xemu-doa3-camera-period.h','xemu-doa3-camera-period-code.h']}
 image=bytearray(b'\x90'*0xa00000)
 callers=re.findall(r'\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+)\s*\}',headers['xemu-doa3-particles.h'].split('doa3_particle_callers[] =')[1].split('};')[0])
 for address,native,owned in callers:struct.pack_into('<I',image,int(address,16),int(native,16))
 image[0x34a90:0x34a96]=bytes([0x8b,0x8b,0x84,0,0,0]);image[0x34a9e:0x34aa5]=bytes([0xff,0x14,0x8d,0xb0,0x8c,0x2e,0]);struct.pack_into('<I',image,0x32815,0x4a0d94)
 def digest(data):
  h=14695981039346656037
  for byte in data:h=((h^byte)*1099511628211)&((1<<64)-1)
  return h
 def rows(match):
  a,n=int(match[1],16),int(match[2]);return '{'+match[1]+','+match[2]+',UINT64_C(0x%x)}'%digest(image[a:a+n])
 for name in ['xemu-doa3-particles.h','xemu-doa3-camera-period-code.h']:
  h=headers[name]
  # Both source table styles use fixed numeric addresses and sizes.
  h=re.sub(r'\{\s*(0x[0-9a-f]+),\s*(\d+),\s*(?:UINT64_C\(0x[0-9a-f]+\)|0x[0-9a-f]+(?:ULL|ull))\s*\}',rows,h)
  key='doa3_particle_predecessors'if'particles.h'in name else'doa3_camera_period_prefix_hash'
  start=h.index('{',h.index(key))+1;end=h.index('};',start)
  h=h[:start]+re.sub(r'(?:UINT64_C\(0x[0-9a-f]+\)|0x[0-9a-f]+(?:ULL|ull))','UINT64_C(0x%x)'%digest(b'\x90'*16),h[start:end])+h[end:];headers[name]=h
 with tempfile.TemporaryDirectory(prefix='doa3-camera-particle-public-')as d:
  t=Path(d)
  for n,h in headers.items():(t/n).write_text(h)
  source=Path(__file__).with_name('test-doa3-camera-particle-public.c')
  for negative in [False,True]:
   h=headers['xemu-doa3-camera-period.h']
   if negative:
    changed=h.replace('bytes[address - a] = 0x90;','/* Deliberately omit the typed owner canonicalization. */');assert changed!=h;h=changed
   (t/'xemu-doa3-camera-period.h').write_text(h);exe=t/('negative.exe'if negative else'positive.exe')
   subprocess.run(cc+flags+shlex.split(os.environ.get('CFLAGS',''))+['-I',str(t),str(source),'-o',str(exe)],check=True)
   result=subprocess.run([str(exe)],capture_output=True,text=True);assert(result.returncode==0)!=negative,result.stdout+result.stderr
   print('PASS synthetic missing-canonicalization negative rejected'if negative else result.stdout.strip())
public_test()
if not a.ram:raise SystemExit(0)
with tempfile.TemporaryDirectory(prefix='doa3-camera-particle-') as d:
 t=Path(d);(t/'libretro/tests').mkdir(parents=True)
 for f in r.glob('xemu*'):
  if f.is_file():(t/f.name).write_bytes(f.read_bytes())
 for name in ['test-doa3-adoption.c','test-doa3-camera-particle.c']:(t/'libretro/tests'/name).write_bytes((r/'libretro/tests'/name).read_bytes())
 (t/'patches/doa3').mkdir(parents=True)
 for f in (r/'patches/doa3').iterdir():
  if f.is_file():(t/'patches/doa3'/f.name).write_bytes(f.read_bytes())
 h=t/'patches/doa3/xemu-doa3-camera-period.h';original=h.read_text()
 for negative in [False,True]:
  if negative:
   mutant=original.replace('bytes[address - a] = 0x90;','/* Deliberately omit the typed owner canonicalization. */')
   assert mutant!=original;h.write_text(mutant)
  exe=t/('negative.exe' if negative else 'positive.exe')
  subprocess.run(cc+flags+[str(t/'libretro/tests/test-doa3-camera-particle.c'),'-o',str(exe)],check=True)
  result=subprocess.run([str(exe),str(a.ram.resolve())],capture_output=True,text=True)
  assert (result.returncode==0)!=negative,result.stdout+result.stderr
  print('PASS omitted-canonicalization negative rejected' if negative else result.stdout.strip())
