# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the EP smoke ROM with its actual CPU-seeded DMA control on both engines."""
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
flash=(r/'libretro/tests/rom/flash.asm').read_text()
control=int(re.search(r'mov dword \[EPMMIO \+ 0x11 \* 4\], (0x[0-9a-fA-F]+)',flash)[1],16)
program=[int(x,16) for x in re.findall(r'^\s*dd 0x([0-9a-fA-F]+)',(r/'libretro/tests/rom/ep.inc').read_text(),re.M)]
assert program
code=r'''
int dspdiff_main(int argc,char **argv);
#define main dspdiff_main
#include "dspdiff.c"
#undef main
#include "hw/xbox/mcpx/apu/dsp/dsp_dma_regs.h"
#define CHECK(x) do { if(!(x)) {fprintf(stderr,"EP ramp line %u: %s\n",__LINE__,#x);return 1;}checks++; }while(0)
int main(int argc,char **argv) {
 (void)argv;unsigned checks=0;
 const uint32_t program[]={/* WORDS */};
 for(unsigned jit=0;jit<2;jit++)for(unsigned boot=0;boot<2;boot++) {
  Machine *m=machine_new(jit);dsp_core_t *c=m->dsp->backend;
  m->dsp->is_gp=m->dsp->core.is_gp=c->is_gp=false;
  memset(c->xram,0,sizeof(c->xram));memset(c->yram,0,sizeof(c->yram));memset(c->pram,0,sizeof(c->pram));
  memcpy(c->pram,program,sizeof(program));m->dsp->ops->invalidate_opcache(m->dsp);
  c->xram[16]=NODE_POINTER_EOL;c->xram[17]=/* CONTROL */;
  if(argc>1)c->xram[17]&=~(0x3ffu<<14);
  c->xram[18]=512;c->xram[19]=0x100;
  for(unsigned frame=0;frame<512;frame++) {
   unsigned start=m->fifo_cur[0];CHECK(!run_frame(m,10000,false));
   CHECK(m->fifo_cur[0]==(start+1024)%FIFO_BYTES);
   for(unsigned sample=0;sample<512;sample++) {
    uint16_t got;memcpy(&got,m->fifo[0]+(start+sample*2)%FIFO_BYTES,2);
    CHECK(got==(uint16_t)(frame*512+sample));
   }
  }
  m->dsp->ops->finalize(m->dsp);free(m->dsp);free(m);
 }
 printf("EP ramp: both engines, two fresh boots, 2048 kicks, 1048576 exact samples; %u checks PASS\n",checks);
 return 0;
}
'''.replace('/* WORDS */',','.join(hex(x) for x in program)).replace('/* CONTROL */',hex(control))
with tempfile.TemporaryDirectory(prefix='ep-ramp-') as tmp:
 p=Path(tmp);src=p/'test.c';binary=p/('test.exe' if os.name=='nt' else 'test');src.write_text(code)
 options=['CC='+cc]+(['ARCH=aarch64'] if 'aarch64' in cc else [])
 dry=subprocess.check_output(['make','-Bn',*options,'dspdmaspans'],cwd=r,text=True)
 commands=[shlex.split(x) for x in dry.splitlines() if ' -o ' in x and 'test-dsp-dma-spans.c' in x];assert len(commands)==1
 command=commands[0];command[command.index('-o')+1]=str(binary)
 command=[str(src) if x.endswith('test-dsp-dma-spans.c') else x for x in command]
 command+=['-I'+str(r/'libretro/tests')]+shlex.split(os.environ.get('EP_RAMP_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
 subprocess.run(command,cwd=r,check=True)
 runner=shlex.split(os.environ.get('EP_RAMP_RUNNER',''))
 subprocess.run(runner+[str(binary)],check=True,timeout=60)
 result=subprocess.run(runner+[str(binary),'--zero-step'],capture_output=True,timeout=60)
 assert result.returncode and b'EP ramp line' in result.stderr,result.stderr
 print('Required EP ramp fault rejected: original zero-stride descriptor')
