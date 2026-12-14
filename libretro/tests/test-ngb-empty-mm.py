#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual empty-MM codecs/transactions and UI transport, synthetic adapters only.
No original media/kernel payload, live migration, GPU or performance claim.
"""
import argparse,hashlib,json,os,shlex,shutil,subprocess,tempfile
from pathlib import Path
try:
 import resource
 resource.setrlimit(resource.RLIMIT_CORE,(0,0))
except ImportError:pass
here=Path(__file__).resolve().parent
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--root',type=Path,default=here.parents[1]);p.add_argument('--cc',action='append')
p.add_argument('--temporary-root',type=Path);p.add_argument('--report',type=Path)
p.add_argument('--base-only',action='store_true')
p.add_argument('--suite',action='append',choices=['empty-mm-state','empty-mm-media','empty-mm-transaction','metadata-owner','atomic-motion','v6-envelope','state-records'])
p.add_argument('--sanitize',action=argparse.BooleanOptionalAction,default=os.name!='nt')
a=p.parse_args();root=a.root.resolve();rows=[]
def function(source,marker):
 assert source.count(marker)==1,marker
 start=source.index(marker);return source[start:source.index('\n}',start)+2]
block=(root/'block/libretro-disk.c').read_text()
owner='\n'.join(function(block,'bool '+name+'(') for name in ['lr_disk_metadata_owner_current','lr_disk_retain_metadata_owner'])+'\n'
state=(root/'ui/libretro-state.c').read_text()
state='\n'.join(line for line in state.splitlines() if not line.startswith('#include') or 'xemu-ngb-empty-mm-ui-flow.inc' in line)+'\n'
idle=function((root/'patches/doa3/xemu-doa3-empty-mm-restore.inc').read_text(),'static bool doa3_empty_restore_idle(void)')
suites={'empty-mm-state': ('test-ngb-empty-mm-state.c', None, [('base', None, None)]),
 'empty-mm-media': ('test-ngb-empty-mm-media.c', None, [('base', None, None)]),
 'empty-mm-transaction': ('test-ngb-empty-mm-transaction.c',
                          'patches/ngb/xemu-ngb-empty-mm-transaction.h',
                          [('base', None, None),
                           ('begin-phase', 'f->phase!=NGB_EMPTY_RESTORE_IDLE', 'false'),
                           ('migration-phase', 'f->phase!=NGB_EMPTY_RESTORE_PREPARED', 'false'),
                           ('claim',
                            'ngb_empty_mm_same_media(&a->claim,&b->claim)',
                            '(ngb_empty_mm_same_media(&a->claim,&b->claim),true)'),
                           ('ngb-generation', 'ngb!=ticket->ngb_generation', '((void)ngb,false)'),
                           ('doa-generation', 'doa!=ticket->doa_generation', '((void)doa,false)'),
                           ('flow-generation', 'f->generation!=ticket->generation', 'false'),
                           ('exhaustion', 'f->generation>=UINT64_MAX-1', 'f->generation==UINT64_MAX'),
                           ('source-exhaustion',
                            'ngb>=UINT64_MAX-1||doa>=UINT64_MAX-1',
                            'ngb==UINT64_MAX||doa==UINT64_MAX'),
                           ('cancellation',
                            'if(f->generation<UINT64_MAX)f->generation++;',
                            'if(f->generation<UINT64_MAX){(void)f;}')]),
 'metadata-owner': ('test-ngb-metadata-owner.c',
                    'ngb-metadata-owner-api.c',
                    [('base', None, None),
                     ('registry',
                      'if(!disc||blk_by_legacy_dinfo(disc)!=blk)return false;',
                      'if(!disc){return false;}(void)blk_by_legacy_dinfo(disc);'),
                     ('readonly', '!blk->m.writable', 'true'),
                     ('retain', 'blk->refcnt++;', '(void)blk;'),
                     ('dvd-role', 'disc->media_cd&&', ''),
                     ('bql', '!bql_locked()', '(bql_locked(),false)')]),
 'atomic-motion': ('test-doa-atomic-restore.c',
                   'patches/doa3/xemu-doa3-motion-restore-transaction.inc',
                   [('base', None, None),
                    ('late-payload',
                     'doa3_restore_retained_plan(cpu,saved,&retained)',
                     '(doa3_restore_retained_plan(cpu,saved,&retained),true)'),
                    ('late-cache-map',
                     'doa3_restore_cache_maps(cpu,saved->cache_physical,saved->cache_bytes)',
                     '(doa3_restore_cache_maps(cpu,saved->cache_physical,saved->cache_bytes),true)'),
                    ('native-bindings',
                     '(!patched||doa3_motion_bindings(doa3_mm_read,&memory,owners.motion_physical))',
                     '(!patched||(doa3_motion_bindings(doa3_mm_read,&memory,owners.motion_physical),true))'),
                    ('kernel-owner',
                     'doa3_kernel_layout_attest(doa3_mm_read,&memory,&owners)',
                     '(doa3_kernel_layout_attest(doa3_mm_read,&memory,&owners),true)'),
                    ('source-recipe',
                     'doa3_motion_recipe(doa3_mm_read,&memory,owners.motion_physical,patched)',
                     '(doa3_motion_recipe(doa3_mm_read,&memory,owners.motion_physical,patched),true)'),
                    ('source-generation',
                     'generation!=doa3_retire_clock.generation',
                     '((void)generation,false)'),
                    ('ngb-ticket',
                     '!ngb_empty_mm_doa_commit_ready(ngb_generation)',
                     '(ngb_empty_mm_doa_commit_ready(ngb_generation),false)'),
                    ('media-generation',
                     'lr_disk_metadata_owner_current(disc,media)',
                     '(lr_disk_metadata_owner_current(disc,media),true)'),
                    ('host-snapshot',
                     'memcmp(&before,&after,sizeof(before))',
                     '((void)memcmp(&before,&after,sizeof(before)),0)'),
                    ('early-publication',
                     'doa3_restore_retained_plan(cpu,saved,&retained)',
                     '(ngb_empty_mm_doa_commit(),doa3_restore_retained_plan(cpu,saved,&retained))'),
                    ('option-off',
                     'xemu_doa3_motion_restore_requested()',
                     '(xemu_doa3_motion_restore_requested(),true)'),
                    ('claim-profile', '!claim', '((void)claim,false)'),
                    ('counter-exhaustion', 'doa3_retire_clock.generation>=UINT64_MAX-1', 'false'),
                    ('initial-ngb-generation', 'initial_ngb==ngb_generation', '((void)initial_ngb,true)'),
                    ('claim-snapshot',
                     'const LRDoa3CacheState cache_claim=*cache;const Doa3MotionState motion_claim=*saved;\n'
                     '    cache=&cache_claim;saved=&motion_claim;',
                     '(void)cache;(void)saved;')]),
 'v6-envelope': ('test-ngb-v6-envelope.c',
                 'ngb-v6-envelope-actual.inc',
                 [('base', None, None),
                  ('migration-authority', 'if(ret==0&&empty_layout)', 'if(empty_layout)'),
                  ('failed-stop', 'if(!post_load_valid)vm_stop(RUN_STATE_INTERNAL_ERROR);', ';'),
                  ('failed-resume', 'if (was_running && post_load_valid)', 'if (was_running)'),
                  ('legacy-empty',
                   'xemu_ngb_empty_mm_active()&&!empty_layout&&!ngb_layout&&!motion_layout',
                   'false'),
                  ('empty-proof', '!xemu_ngb_empty_mm_restore()', '(xemu_ngb_empty_mm_restore(),false)'),
                  ('motion-proof',
                   '!xemu_doa3_motion_restore_transaction(&cache,&motion)',
                   '(xemu_doa3_motion_restore_transaction(&cache,&motion),false)')])}
state_body=(root/'patches/ngb/xemu-ngb-ram-body.inc').read_text()
records_actual=function(state_body,'static bool ngb_ram_state_memory(')+'\n'+function(state_body,'static bool ngb_ram_state_save_quiet(')+'\n'+function(state_body,'bool ngb_ram_state_save(')+'\n'
assert state_body.count('ngb_ram_state_memory(saved,NULL,disc)')==1
suites['state-records']=('test-ngb-state-records.c','ngb-state-records-actual.inc',[
 ('base',None,None),
 ('early-slot-output','if(valid&&observed_slot)*observed_slot=slot;','if(observed_slot)*observed_slot=slot;'),
 ('restore-slot-claim','if(!observed_slot&&(slot!=s->common_slot||!!slot!=!!(s->flags&NGB_XRAM_COMMON_ACTIVE)))return false;','if(false)return false;'),
 ('borrowed-record','r[28]','false'),
 ('redundant-record-read','valid=ngb_ram_state_memory(&s,&observed_slot,disc);','valid=ngb_ram_state_memory(&s,&observed_slot,disc);uint8_t redundant[255*32];valid=valid&&guest_ram(cpu,0xdb33e0,redundant,sizeof(redundant),false);'),
 ('save-generation','generation==xemu_ngb_retire_generation()','((void)generation,true)'),
 ('save-foreign-generation','foreign_generation==xemu_doa3_retire_generation()','((void)foreign_generation,true)'),
 ('save-media','lr_disk_metadata_owner_current(disc,media)','(lr_disk_metadata_owner_current(disc,media),true)'),
 ('save-quiet','valid=valid&&ngb_ram_state_save_quiet()','valid=valid&&true'),
 ('save-host','!memcmp(before,after,sizeof(before))','((void)memcmp(before,after,sizeof(before)),true)'),
 ('save-owner','current_p==s.physical&&current_n==s.bytes','((void)current_p,(void)current_n,true)'),
 ('save-cpu','cpu==first_cpu&&disc==ngb_ram_disc','true&&disc==ngb_ram_disc'),
 ('save-final-context','ngb_mm_context(&X86_CPU(cpu)->env)&&\n     generation','(ngb_mm_context(&X86_CPU(cpu)->env),true)&&\n     generation')])
if a.suite:suites={name:suites[name] for name in a.suite}
def source_pins():
 files=[root/'ui/libretro-state.c',root/'block/libretro-disk.c',Path(__file__)]
 files += [here/fixture for fixture,_,_ in suites.values()]
 for title in ['ngb','doa3']:files += list((root/'patches'/title).glob('*'))
 return {(p.relative_to(root).as_posix() if p.is_relative_to(root) else 'fixture/'+p.name):hashlib.sha256(p.read_bytes()).hexdigest() for p in files if p.is_file()}
input_pins_before=source_pins()
expected_occurrences={'state-records:early-slot-output':1,'state-records:restore-slot-claim':1,'state-records:borrowed-record':1,'state-records:redundant-record-read':1,'state-records:save-generation':1,'state-records:save-foreign-generation':1,'state-records:save-media':1,'state-records:save-quiet':1,'state-records:save-host':1,'state-records:save-owner':1,'state-records:save-cpu':1,'state-records:save-final-context':1,'empty-mm-transaction:begin-phase': 1,
 'empty-mm-transaction:migration-phase': 1,
 'empty-mm-transaction:claim': 1,
 'empty-mm-transaction:ngb-generation': 3,
 'empty-mm-transaction:doa-generation': 3,
 'empty-mm-transaction:flow-generation': 3,
 'empty-mm-transaction:exhaustion': 1,
 'empty-mm-transaction:source-exhaustion': 1,
 'empty-mm-transaction:cancellation': 1,
 'metadata-owner:registry': 2,
 'metadata-owner:readonly': 1,
 'metadata-owner:retain': 1,
 'metadata-owner:dvd-role': 1,
 'metadata-owner:bql': 2,
 'atomic-motion:late-payload': 1,
 'atomic-motion:late-cache-map': 1,
 'atomic-motion:native-bindings': 1,
 'atomic-motion:kernel-owner': 1,
 'atomic-motion:source-recipe': 1,
 'atomic-motion:source-generation': 1,
 'atomic-motion:ngb-ticket': 1,
 'atomic-motion:media-generation': 1,
 'atomic-motion:host-snapshot': 1,
 'atomic-motion:early-publication': 1,
 'atomic-motion:option-off': 3,
 'atomic-motion:claim-profile': 1,
 'atomic-motion:counter-exhaustion': 1,
 'atomic-motion:initial-ngb-generation': 1,
 'atomic-motion:claim-snapshot': 1,
 'v6-envelope:migration-authority': 1,
 'v6-envelope:failed-stop': 1,
 'v6-envelope:failed-resume': 1,
 'v6-envelope:legacy-empty': 1,
 'v6-envelope:empty-proof': 1,
 'v6-envelope:motion-proof': 1}
report={'status':'INCOMPLETE','results':rows,'selected_suites':list(suites),'source_pins_before':input_pins_before,'limits':['Actual production fragments/codecs compiled; native owner/source/PFN/payload, CPU, block registry and device migration are explicit adapters.','Synthetic media only; no original-media/kernel payload, real migration, gameplay, hardware or timing qualification.','Mutants must compile and reach an assertion; compiler/sanitizer failures are not mutation passes.']}
try:
 for cc in a.cc or shlex.split(os.environ.get('CCS','gcc clang')):
  for suite,(fixture,target,variants) in suites.items():
   with tempfile.TemporaryDirectory(prefix='ngb-empty-mm-',dir=a.temporary_root) as tmp:
    d=Path(tmp)
    for title in ['ngb','doa3']:
     (d/'patches'/title).mkdir(parents=True)
     for f in (root/'patches'/title).iterdir():
      if f.suffix in ('.h','.inc'):shutil.copyfile(f,d/'patches'/title/f.name)
    for name,text in [('ngb-metadata-owner-api.c',owner),('ngb-v6-envelope-actual.inc',state),('doa-idle.inc',idle),('ngb-state-records-actual.inc',records_actual)]:
     (d/name).write_text(text)
    shutil.copyfile(here/fixture,d/'test.c')
    original=(d/target).read_text() if target else ''
    for variant,before,after in variants[:1] if a.base_only else variants:
     if target:(d/target).write_text(original)
     if before:
      expected=expected_occurrences[suite+':'+variant]
      assert original.count(before)==expected,(suite,variant,original.count(before))
      (d/target).write_text(original.replace(before,after))
     flags=['-std=c11','-O1','-g','-Wall','-Wextra','-Werror']
     if a.sanitize:flags+=['-fsanitize=address,undefined','-fno-sanitize-recover=all']
     if before:flags+=['-Wno-unused-function']
     exe=d/('test.exe' if os.name=='nt' else 'test')
     build=subprocess.run(shlex.split(cc)+flags+['-I'+str(d),'-I'+str(d/'patches/ngb'),str(d/'test.c'),'-o',str(exe)],capture_output=True,text=True,timeout=60)
     row={'compiler':cc,'suite':suite,'variant':variant,'compile_returncode':build.returncode,'compile_stdout':build.stdout,'compile_stderr':build.stderr};rows.append(row)
     assert build.returncode==0,row
     run=subprocess.run([str(exe)],capture_output=True,text=True,timeout=45)
     row.update(returncode=run.returncode,stdout=run.stdout,stderr=run.stderr)
     if before:assert run.returncode!=0 and 'Assertion' in run.stderr,row
     else:assert run.returncode==0 and 'PASS' in run.stdout and not run.stderr,row
     print(cc,suite,variant,'assertion rejected' if before else run.stdout.strip(),flush=True)
 report['status']='PASS actual empty-MM and atomic state fixtures'+(' BASES ONLY' if a.base_only else '')
except BaseException as error:
 report['status']='FAILED/INCOMPLETE';report['error']=str(error)
 raise
finally:
 input_pins_after=source_pins();report['source_pins_after']=input_pins_after;report['source_inputs_unchanged']=input_pins_before==input_pins_after
 if input_pins_before!=input_pins_after:report['status']='FAILED source inputs changed'
 if a.report:a.report.write_text(json.dumps(report,indent=2)+'\n')

assert input_pins_before==input_pins_after, "source inputs changed during tests"
