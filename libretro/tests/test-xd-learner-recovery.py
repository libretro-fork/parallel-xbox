#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,re,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
def fn(path,n):
 s=(r/path).read_text();pat=r'^(?:(?:static|XD_PROFILE_EXPORT) )?(?:(?:inline|QEMU_ALWAYS_INLINE) )*(?:void|bool|int|unsigned|uint32_t|uint64_t|size_t|tb_page_addr_t|const void \*)\s*'+n+r'\('
 m=next(x for x in re.finditer(pat,s,re.M) if ';' not in s[x.end():s.index('{',x.end())])
 e=s.index('{',m.end())+1;d=1
 while d:d+=(s[e]=='{')-(s[e]=='}');e+=1
 return s[m.start():e]
g='accel/tcg/xd-glue.c';c='accel/tcg/cpu-exec.c';t='accel/tcg/tb-maint.c'
cache='\n'.join(fn(g,n) for n in ('xd_ret_id','xd_ret_page_mark','xd_ret_half_purge','xd_ret_cache_purge','xd_ret_cache_forget','xd_tcg_cache_put','xd_tcg_cache_forget','xd_ret_cache_generation','xd_tcg_cache_generation'))
cache+='\n'+'\n'.join(fn(t,n) for n in ('do_tb_phys_invalidate','tb_phys_invalidate_impl','tb_phys_invalidate_recompile'))
parent=(r/'libretro/tests/test-xd-tcg-cache-invalidation.c').read_text()
parent=parent.replace('typedef uint64_t tb_page_addr_t;','typedef int64_t tb_page_addr_t;')
parent=parent.replace('struct {void *ptr;} tc;','struct {void *ptr;unsigned size;} tc;uint64_t ihash;unsigned size;retro_atomic_64_t jmp_dest[2];')
parent=parent.replace('.tc={code}', '.tc={.ptr=code}')
parent=parent.replace('static struct {unsigned purges,tcg_purges,forgets;} xd_stats;','static struct {unsigned purges,tcg_purges,forgets,left,sites;} xd_stats;')
transport='''static void qemu_thread_jit_write(void){} static void qemu_thread_jit_execute(void){}
static void tb_lock_pages(TranslationBlock*t){(void)t;} static void tb_unlock_pages(TranslationBlock*t){(void)t;}
'''
parent=parent.replace('/* PRODUCTION */',transport+cache)
source=Path(__file__).with_suffix('.c').read_text().replace('#include "test-xd-tcg-cache-invalidation.c"',parent)
s=(r/g).read_text();decl=s[s.index('#define XD_SITES'):s.index('static unsigned xd_site_slot')]
header=(r/'hw/xbox/xbe-runtime.h').read_text()
a=header.index('static inline bool xemu_doa3_file_pc(');b=header.index('\n}',a)+2
file_predicate=header[a:b]
body=decl+'\n'+'\n'.join(fn(g,n) for n in ('xd_site_slot','xd_site_page_only','xd_site_stop','xd_site_hit','xd_site_fp_affinity','xd_site_context','xd_page_forgive','xd_recover_fp_site','xd_reuse_allowed','xd_recover_fp_link','xd_left','xd_left_by_lookup'))
# Execute actual NGB hook predicates; host ownership state is an explicit fixture adapter.
ngb='patches/ngb/xemu-ngb-ram-runtime.inc'
body='\n'.join(fn(ngb,n) for n in ('xemu_ngb_ram_hook_pc','xemu_ngb_ram_direct_block'))+'\n'+file_predicate+'\n'+body
body+='\n'+fn(c,'xd_lookup_tb_ptr')+'\n'+fn(c,'inv_tb_lookup_cmp')
source=source.replace('/* RECOVERY */',body)
# Shared context masks must remain identical to native Direct admission.
for name in ('need','deny','cdeny'):
 pattern=r'const uint32_t '+name+r' = (.*?);'
 assert re.search(pattern,fn(g,'xd_site_context'),re.S)[1]==re.search(pattern,fn(g,'xd_block_prepare'),re.S)[1]
with tempfile.TemporaryDirectory(prefix='xd-learner-recovery-') as d:
 p=Path(d);src=p/'test.c';exe=p/'test'
 args=cc+['-O1','-g','-Wall','-Wextra','-Werror','-I'+str(r/'target/i386/direct')]+shlex.split(os.environ.get('XD_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 def run(code):
  src.write_text(code);subprocess.run(args+[str(src),'-o',str(exe)],check=True)
  return subprocess.run([str(exe)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=60)
 result=run(source);assert not result.returncode,result.stdout;print(result.stdout.decode(),end='')
 for name,old,new in (
  ('NGB block recovered','!xemu_ngb_ram_direct_block(pc) && ',' '),
  ('retained hook recovered','!(xemu_doa3_retain_hooks &&','!(false &&'),
  ('late strong cause lost','xd_sites[i].reasons |= reason;','if (xd_sites[i].n != XD_SITE_TCG) xd_sites[i].reasons |= reason;'),
  ('mixed cause overwritten','xd_sites[i].reasons |= reason;','xd_sites[i].reasons = reason;'),
  ('affinity not recorded','xd_sites[i].fp_affinity = 1;','/* missing affinity */'),
  ('advisory count not cleared','xd_sites[i].n = 0;\n    xd_sites[i].reasons = 0;','xd_sites[i].n = XD_SITE_TCG;\n    xd_sites[i].reasons = 0;'),
  ('strong cause recoverable','xd_sites[i].reasons != XD_SITE_LEFT','!(xd_sites[i].reasons & XD_SITE_LEFT)'),
  ('source validity ignored','!from->xd_entry || (tb_cflags(from) & CF_INVALID)','0'),
  ('target validity ignored','target->xd_entry || (tb_cflags(target) & CF_INVALID)','0'),
  ('live FP not materialized','cpu->neg.xd_fp_live || pc > UINT32_MAX','pc > UINT32_MAX'),
  ('stale FP allowed','    if (!cpu->neg.xd_fp_left) {','    if (0) {'),
  ('pending forced flags ignored','cpu->cflags_next_tb == (uint32_t)-1','1'),
  ('page never forgiven','target->xd_fp && xd_page_forgive(','0 && xd_page_forgive('),
  ('page forgiven at once','xd_site_pages[i].due) < 0','xd_site_pages[i].due) < INT32_MIN'),
  ('page wait never grows','xd_site_pages[i].times++;','/* no growth */'),
  ('page wait outlives its instruction','xd_site_pages[i].times = 0;','/* kept */'),
  ('another cause forgiven with it','(!xd_site_page_only(i) ||','((xd_sites[i].reasons & XD_SITE_PAGE) == 0 ||'),
  ('only the first instruction looked at','end = pc + tb->size;','end = pc + MIN(tb->size, 1);'),
  ('device access forgiven','if (tb_io_insn_known(a) ||','if ('),
  ('stop not told from a device access','promoted && !io && xd_site_page_only(i)','promoted && xd_site_page_only(i)'),
  ('unmarked block looked at','if (target->xd_fp && xd_page_forgive(','if (xd_page_forgive('),
  ('retired target held against its source','        !env_cpu(env)->neg.xd_fp_left) {','        false) {'),
  ('IO recovery allowed','|| tb_io_insn_known(pc))',' )'),
  ('no epilogue before code return','        return tcg_code_gen_epilogue;\n    }\n    if (!tb->xd_entry)', '        /* invalid pointer escape */\n    }\n    if (!tb->xd_entry)'),
  ('obsolete kept TCG accepted','xd_reuse_allowed(env_cpu(desc->env), tb, desc->s.pc, desc->s.flags,\n                              desc->s.cs_base, desc->s.cflags)','true'),
  ('wrong stored PC for pcrel','tb, desc->s.pc, desc->s.flags','tb, tb->pc, desc->s.flags'),
  ('recovery reuses stale bytehash','tb_phys_invalidate_impl(tb, -1, false);','tb_phys_invalidate_impl(tb, -1, true);')):
  if '--fixed-only' in sys.argv:break
  assert old in source,name
  q=run(source.replace(old,new));assert q.returncode and b'Assertion' in q.stdout,(name,q.stdout)
  print('Required negative rejected:',name,flush=True)
 for name,old,new in (
  ('fixed callback never recovers','if (slot < 2 && xd_recover_fp_link(env, tb, slot) &&','if (slot > 99 && xd_recover_fp_link(env, tb, slot) &&'),
  ('forced target reused','tb_cflags(target) != s.cflags ||',''),
  ('target CS mismatch accepted','target->cs_base != s.cs_base ||',''),
  ('ANY accepted without Boost','xemu_cpu_boost && target->flags','target->flags'),
  ('PCREL identity uses stored zero','!(tb_cflags(target) & CF_PCREL) && target->pc != s.pc','target->pc != s.pc'),
  ('tagged destination dereferenced','if (!link || (link & 1))','if (!link)'),
  ('computed sentinel indexes link','if (slot >= 2 || !from ||','if (!from ||')):
  assert old in source,name
  q=run(source.replace(old,new));assert q.returncode and any(x in q.stdout for x in (b'Assertion',b'runtime error:',b'AddressSanitizer')),(name,q.stdout)
  print('Required fixed-link negative rejected:',name,flush=True)
