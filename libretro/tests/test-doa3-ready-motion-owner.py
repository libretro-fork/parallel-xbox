import os,pathlib,subprocess,shlex,tempfile
root=pathlib.Path(__file__).resolve().parents[2]
header=root/'patches/doa3/xemu-doa3-ready-motion-map.h';source=header.read_text()
mutants={
 'tracker':('r->tracker==t','true'),
 'epoch':('r->epoch==t->cpu.epoch','true'),
 'CR3':('r->cr3==t->cpu.cr3','true'),
 'RAM':('r->ram_host==t->ram_host','true'),
 'read':('r->read==t->read','true'),
 'resolver':('r->ram==t->ram','true'),
 'opaque':('r->opaque==t->opaque','true'),
 'ram-bytes':('r->ram_bytes==t->cpu.ram_bytes','true'),
 'cache-owner':('r->owners.cache_physical==o->cache_physical','true'),
 'motion-owner':('r->owners.motion_physical==o->motion_physical','true'),
 'motion-size':('r->owners.motion_bytes==o->motion_bytes','true'),
 'PFN-start':('if(base<first)base=first','if(base<first)base=first-4'),
 'PFN-end':('limit=base+4096','limit=base+4100'),
}
for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
 with tempfile.TemporaryDirectory() as d:
  d=pathlib.Path(d);exe=d/'owner'
  for f in (root/'patches/doa3').glob('*.h'):(d/f.name).write_bytes(f.read_bytes())
  def run(text,negative=False):
   h=d/header.name;h.write_text(text)
   subprocess.run([cc,'-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-Wall','-Wextra','-Werror','-DREADY_MOTION_MAP_HEADER="'+str(h)+'"',str(root/'libretro/tests/test-doa3-ready-motion-owner.c'),'-o',str(exe)],check=True)
   p=subprocess.run([str(exe)],capture_output=True,text=True)
   assert (p.returncode!=0)==negative,(cc,p.stdout,p.stderr)
  run(source);print(cc,'owner receipt/PFN controls PASS',flush=True)
  for name,(a,b) in mutants.items():
   assert a in source;run(source.replace(a,b),True);print(cc,'killed',name,flush=True)
