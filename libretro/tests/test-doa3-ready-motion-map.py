import os,pathlib,subprocess,shlex,tempfile
root=pathlib.Path(__file__).resolve().parents[2]
header=root/'patches/doa3/xemu-doa3-ready-motion-map.h';source=header.read_text()
mutants={
 'omit-kernel-proof':('!doa3_kernel_layout_attest(doa3_ready_motion_upper_size_read,t,o)','(doa3_kernel_layout_attest(doa3_ready_motion_upper_size_read,t,o),false)'),
 'omit-recipe-proof':('recipe.count','false'),
 'omit-bank-binding':('v!=0x80000000u+o->motion_physical+i*0x200000','false'),
 'omit-native-PFN-terminal':('!!(v&0x200)!=(k==0x297)','false'),
 'omit-RW-map':('doa3_ready_map_translate(t,va+off,true,&pa)','doa3_ready_map_translate(t,va+off,false,&pa)'),
 'omit-protected-alias':('doa3_ready_map_overlap(first,0x200000,q->physical,4096)','false'),
 'omit-global-alias':('((global_pa&~4095u)==q->physical&&(q->role!=2||q->va!=0x4a1000))','false'),
 'omit-loan-snapshot':('loan->snapshot!=t->cpu.epoch','false'),
}
for cc in shlex.split(os.environ.get('TEST_COMPILERS','gcc clang')):
 with tempfile.TemporaryDirectory() as d:
  d=pathlib.Path(d)
  for f in (root/'patches/doa3').glob('*.h'):(d/f.name).write_bytes(f.read_bytes())
  def run(text,negative=False):
   h=d/header.name;h.write_text(text);exe=d/'test'
   subprocess.run([cc,'-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-Wall','-Wextra','-Werror','-DREADY_MOTION_MAP_HEADER="'+str(h)+'"',str(root/'libretro/tests/test-doa3-ready-motion-map.c'),'-o',str(exe)],check=True)
   x=subprocess.run([str(exe)],capture_output=True,text=True)
   assert (x.returncode!=0)==negative,(cc,x.returncode,x.stdout,x.stderr)
   if not negative:print(cc,x.stdout.strip(),flush=True)
  run(source)
  for name,(a,b) in mutants.items():
   assert a in source;run(source.replace(a,b),True);print(cc,'killed',name,flush=True)
