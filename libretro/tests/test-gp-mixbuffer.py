# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise production GP MMIO routing with a traced backend/ownership model."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
s=(r/'hw/xbox/mcpx/apu/dsp/gp_ep.c').read_text()
def function(name):
 m=re.search(r'^static (?:bool|void|uint64_t) '+name+r'\([^;{]*\)\s*\{',s,re.M);assert m,name
 end=s.index('{',m.start())+1;depth=1
 while depth:depth+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[m.start():end]
code='\n'.join(function(n) for n in ('gp_is_mixbuffer','gp_is_memory','gp_read','gp_apply','gp_write'))
fixture=Path(__file__).with_suffix('.c').read_text()
faults={
 'admitted-write':('/* The VP owns this aperture. Also discard already-admitted writes. */',"dsp_write_memory(d->gp.dsp, 'X', GP_DSP_MIXBUF_BASE + (addr - NV_PAPU_GPMIXBUF) / 4, val);"),
 'front-door':('if (gp_is_mixbuffer(addr)) {','if (false && gp_is_mixbuffer(addr)) {'),
 'narrow-aperture':('addr < NV_PAPU_GPMIXBUF + 0x400 * 4;','addr < NV_PAPU_GPMIXBUF + 0x3ff * 4;'),
 'wide-aperture':('addr < NV_PAPU_GPMIXBUF + 0x400 * 4;','addr < NV_PAPU_GPMIXBUF + 0x401 * 4;'),
 'read-fence':('static uint64_t gp_read(void *opaque, hwaddr addr, unsigned int size)\n{\n    lr_dsp_ownership_quiesce();','static uint64_t gp_read(void *opaque, hwaddr addr, unsigned int size)\n{\n    /* missing read fence */'),
 'spurious-fence':('if (gp_is_mixbuffer(addr)) {\n        return;','if (gp_is_mixbuffer(addr)) {\n        lr_dsp_ownership_quiesce(); return;'),
}
flags=['-O2','-std=gnu11','-Wall','-Wextra','-Werror','-I'+str(r)]+shlex.split(os.environ.get('GP_MIXBUFFER_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('GP_MIXBUFFER_RUNNER',''))
with tempfile.TemporaryDirectory(prefix='gp-mixbuffer-') as tmp:
 p=Path(tmp)
 for name in ['production',*faults]:
  source=code
  if name in faults:
   old,new=faults[name];assert source.count(old)==1,(name,source.count(old));source=source.replace(old,new,1)
  c=p/'test.c';binary=p/'test.exe';c.write_text(fixture.replace('/* PRODUCTION */',source))
  subprocess.run(cc+flags+[str(c),'-o',str(binary)],check=True)
  result=subprocess.run(runner+[str(binary)],capture_output=True,timeout=30)
  if name=='production':
   sys.stdout.buffer.write(result.stdout)
   if result.returncode:sys.stderr.buffer.write(result.stderr)
   result.check_returncode()
  else:
   assert result.returncode and b'GP mixbuffer line' in result.stderr,(name,result.stdout,result.stderr)
   print('Required GP aperture fault rejected:',name)
