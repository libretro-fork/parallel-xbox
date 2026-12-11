"""Extract current production adapter control flow, with explicit transport seams."""
from pathlib import Path
import os,re,shlex,subprocess,tempfile
HERE=Path(__file__).resolve().parent
SOURCE=(HERE.parents[1]/'patches/doa3/xemu-doa3-file-runtime.inc').read_text()
NAMES=['file_read','file_other_pending','file_admission_scope','file_cpu_owner','file_segment_equal','file_context_mode','file_context','file_rf_decline_context','file_alive','file_abandoned_exit','file_bad','file_restore','xemu_doa3_file_pending','xemu_doa3_file_cancel','file_snapshot','file_return','file_stack_write_mode','file_stack_write','file_stack_install','file_rf_preentry_decline','file_hook']
def extract(source,name):
 m=re.search(r'^(?:static )?[^;{}\n]*\b'+name+r'\([^;{}]*\)\s*\{',source,re.M);assert m,name
 i=m.end();depth=1
 while depth:
  if source[i]=='{':depth+=1
  if source[i]=='}':depth-=1
  i+=1
 return source[m.start():i]
def translation(source):
 types=source[source.index('enum Doa3FilePhase'):source.index('/* Separate domains:')]
 types+=re.search(r'enum Doa3FileContextMode\s*\{[^}]+\};',source).group(0)
 functions=[extract(source,n) for n in NAMES]
 prototypes='\n'.join(f[:f.index('{')].strip()+';' for f in functions)
 prototypes+='\nstatic bool file_entry_proof(CPUState*,const Doa3FileSaved*,enum Doa3FileContextMode);\nstatic bool file_entry(CPUState*,const Doa3FileSaved*);\nstatic bool file_initial(CPUState*,Doa3FileSaved*);'
 fixture=(HERE/'test-doa3-file-runtime.c').read_text()
 return fixture.replace('/* ACTUAL TYPES */',types).replace('/* ACTUAL PROTOTYPES */',prototypes).replace('/* ACTUAL FUNCTIONS */','\n'.join(functions))
mutants={
 'erase-current-RF':SOURCE.replace('(cpu_compute_eflags(e)&RF_MASK)','0'),
 'allow-debug-change':SOURCE.replace('(e->dr[7]&0x20ff)','0'),
 'ignore-foreign-thread':SOURCE.replace('if(!got||thread!=s.thread)return;','if(!got)return;'),
 'lose-after-store-cancel':SOURCE.replace('if(!file_alive(&s)){ready_memory_close(&m);return -1;}\n  if(r!=MEMTX_OK||!file_context_mode(c,&s,mode)){ready_memory_close(&m);return 0;}', '(void)r;'),
}
assert all(s!=SOURCE for s in mutants.values())
for cc in shlex.split(os.environ.get('CCS',os.environ.get('CC','gcc clang'))):
 with tempfile.TemporaryDirectory(prefix='doa3-file-runtime-') as td:
  td=Path(td)
  for name,source in [('actual',SOURCE)]+list(mutants.items()):
   c=td/'test.c';c.write_text(translation(source));exe=td/'test'
   subprocess.run([cc,'-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',str(c),'-o',str(exe)],check=True)
   p=subprocess.run([str(exe)],capture_output=True,text=True,timeout=30)
   assert (p.returncode==0)==(name=='actual'),(cc,name,p.stdout,p.stderr)
   if name=='actual':print(cc,p.stdout.strip(),flush=True)
  print(cc,len(mutants),'actual adapter mutants killed',flush=True)
