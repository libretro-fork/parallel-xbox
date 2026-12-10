#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile the actual retained manager with asset-free transport and mutants."""
from pathlib import Path
import hashlib,json,os,shlex,subprocess,tempfile
try:
    import resource
    resource.setrlimit(resource.RLIMIT_CORE,(0,0))
except ImportError:
    pass
here=Path(__file__).resolve().parent
root=here.parent.parent
inc=root/'patches/doa3/xemu-doa3-retain-runtime.inc'
source=inc.read_text()
cases=['bank0-mode','positive','late','retry','generation','faults','restore','legacy','reset','owner','tables','continuation']
report={'source_sha256':hashlib.sha256(inc.read_bytes()).hexdigest(),'asset_free':True,'gpu_used':False,'performance_claim':False,'cases':[],'mutants':[]}
flags=['-O1','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-fno-sanitize-recover=all']
compilers=shlex.split(os.environ.get('TEST_COMPILERS','gcc clang'))
runner=shlex.split(os.environ.get('TEST_RUNNER',''))
extra=shlex.split(os.environ.get('TEST_FLAGS','-fsanitize=address,undefined'))
logs=[]
def execute(command,good=True):
    p=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    logs.append('$ '+shlex.join(command)+'\n'+p.stdout)
    assert (p.returncode==0)==good,(command,p.returncode,p.stdout)
    return p.returncode
with tempfile.TemporaryDirectory() as temporary:
    work=Path(temporary)
    def build(cc,exe,override=None):
        cmd=[cc,*flags,*extra,'-I',str(root),'-I',str(root/'include'),'-I',str(root/'patches/doa3')]
        if override:cmd+=['-DDOA3_RETAIN_RUNTIME_INCLUDE="'+str(override)+'"']
        execute(cmd+[str(here/'test-doa3-retain-runtime.c'),'-o',str(exe)])
    for cc in compilers:
        exe=work/('runtime-'+Path(cc).name);build(cc,exe)
        for case in cases:
            execute(runner+[str(exe),case]);report['cases'].append({'compiler':cc,'case':case,'pass':True})
    if not os.environ.get('SKIP_MUTANTS'):
        mutants={
            'omit-late-mode-read':('retain_admit(cpu, bank, f->profile->id, keys) != f->profile','false','bank0-mode'),
            'save-reenables-failed-slot':('if (restore) {\n        retain_runtime.claimed = meta.state == DOA3_RETAIN_META_READY;', 'if (true) {\n        retain_runtime.claimed = meta.state == DOA3_RETAIN_META_READY;', 'retry'),
            'omit-late-stack-table-proof':('!retain_tables_outside(cpu, va, 4, retain_runtime.physical,\n                              DOA3_RETAIN_BYTES) ||','false ||','late'),
            'omit-directory-owner-check':('(pd >= physical && pd - physical < bytes)', 'false', 'tables'),
            'omit-table-owner-check':('(pt >= physical && pt - physical < bytes)', 'false', 'tables'),
            'omit-late-length':('e->regs[R_EAX] != transfer / 2048 ||','false ||','late'),
            'omit-generation-proof':('!doa3_retain_context_matches(&current, &f->context) ||','false ||','retry'),
            'omit-duplicate-guard':('if (ldl_le_p(record) < retain_origin())','if (true)','positive'),
            'omit-canonical-index-hash':('index != retain_runtime.meta.index_fnv64 ||','false ||','restore'),
            'omit-restored-source-proof':('if (meta.state == DOA3_RETAIN_META_READY &&','if (false &&','restore'),
            'omit-continuation-cr3':('e->cr[3] != f->cr3 ||','false ||','continuation'),
            'wrong-final-destination':('retain_stack_target(cpu, original_sp + 8, &pa)','retain_stack_target(cpu, original_sp + 4, &pa)','positive'),
            'omit-native-epoch-guard':('bytes == DOA3_MOTION_BYTES','false','legacy'),
            'omit-pending-restore-guard':('!cpu || xemu_doa3_retain_pending() ||','!cpu || false ||','positive'),
        }
        for name,(old,new,case) in mutants.items():
            assert old in source,name
            mutant=work/(name+'.inc');mutant.write_text(source.replace(old,new))
            exe=work/name;build(compilers[0],exe,mutant)
            rc=execute(runner+[str(exe),case],False)
            report['mutants'].append({'name':name,'case':case,'compiled':True,'exit':rc,'killed':True})
if os.environ.get('TEST_OUTPUT'):
    out=Path(os.environ['TEST_OUTPUT']);out.mkdir(parents=True,exist_ok=True)
    (out/'retain-runtime.json').write_text(json.dumps(report,indent=2)+'\n')
    (out/'retain-runtime.log').write_text('\n'.join(logs))
print(f"PASS {len(report['cases'])} manager cases; {len(report['mutants'])} compiled semantic mutants killed")
