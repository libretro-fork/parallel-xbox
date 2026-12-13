"""Compile actual file guards with explicit synthetic source-metadata seams.
No proprietary bytes or external checkout/history dependency. Optional original
verification: DOA3_TEST_XBE and/or DOA3_TEST_KERNEL_RAM. Kernel reads are bounded.
"""
from pathlib import Path
import hashlib,json,os,re,shlex,struct,subprocess,tempfile
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
PAT=r'\{0x([0-9a-f]+)u?,(\d+)u?,UINT64_C\(0x([0-9a-f]+)\)\}'
def fnv(data):
 h=14695981039346656037
 for b in data:h=((h^b)*1099511628211)&0xffffffffffffffff
 return h

def headers():
 pin=json.loads((HERE/'doa3-file-source-profile.json').read_text())
 out={};xbe=None;sections=[]
 if os.environ.get('DOA3_TEST_XBE'):
  xbe=Path(os.environ['DOA3_TEST_XBE']).read_bytes()
  u=lambda a:struct.unpack_from('<I',xbe,a)[0]
  sections=[struct.unpack_from('<5I',xbe,u(0x120)-u(0x104)+i*56) for i in range(u(0x11c))]
 profiles=json.loads((HERE/'doa3-file-asset-profiles.json').read_text())
 asset_source=(ROOT/'patches/doa3/xemu-doa3-file-assets.h').read_text()
 actual_rows=[[int(v) for v in m[:6]]+[int(m[6],16)] for m in re.findall(r'\{(\d+)u,(\d+)u,(\d+)u,(\d+)u,(\d+)u,UINT64_C\((\d+)\),0x([0-9a-f]+)u\}',asset_source)]
 assert actual_rows==profiles,'Exact 37 asset metadata changed'
 for name,expected in pin.items():
  source=(ROOT/'patches/doa3'/name).read_text()
  assert [list(x) for x in re.findall(PAT,source)]==expected,('frozen profile changed',name)
  def synthetic(m):
   a,n,h=int(m[1],16),int(m[2]),int(m[3],16)
   if a>=0x80000000 and os.environ.get('DOA3_TEST_KERNEL_RAM'):
    with Path(os.environ['DOA3_TEST_KERNEL_RAM']).open('rb') as f:f.seek(a&0x7fffffff);data=f.read(n)
    assert len(data)==n and fnv(data)==h,(name,hex(a),'kernel original')
   elif a<0x80000000 and xbe is not None:
    data=[xbe[o+a-va:o+a-va+n] for _,va,z,o,raw in sections if va<=a and a+n<=va+raw]
    assert len(data)==1 and fnv(data[0])==h,(name,hex(a),'XBE original')
   data=bytearray(((a+j)*17+29)&255 for j in range(n))
   for p,v in [(0x3bef68+0x2c,0x1713f0),(0x3bef68+0x10,0x1717e0)]:
    if a<=p and p+4<=a+n:struct.pack_into('<I',data,p-a,v)
   for p,v in [(0x301618,0x3015c4),(0x30161c,0x3015e0)]:
    if a<=p and p+4<=a+n:struct.pack_into('<I',data,p-a,v)
   for row in profiles:
    if row[2]<2:
     p=(0x3015e0 if row[2] else 0x3015c4)+row[1]
     if a<=p<a+n:data[p-a]=row[3]
    else:
     p=0x308568+row[1]*4
     if a<=p and p+2<=a+n:struct.pack_into('<H',data,p-a,row[0])
   return '{0x%x,%d,UINT64_C(0x%016x)}'%(a,n,fnv(data))
  out[name]=re.sub(PAT,synthetic,source)
 for name in ['xemu-doa3-ready-memory.h','xemu-doa3-ready-read.h']:out[name]=(ROOT/'patches/doa3'/name).read_text()
 return out

def mutations(stage,base):
 actual=base
 if stage=='objects':
  mutants={
   'omit-source':actual.replace('h!=nmc_sources[i].hash','((void)h,false)'),
   'wrong-middle-field':actual.replace('v.M=nmc_u32(u+4)','v.M=nmc_u32(u+8)'),
   'omit-middle-bound':actual.replace('!nmc_pool(v.M,0xc05ac0,0xc064c0,0x40)','false'),
   'omit-wrapper-bound':actual.replace('!nmc_pool(v.O,0xb24ff0,0xb25130,8)','false'),
   'omit-file-bound':actual.replace('!nmc_pool(v.F,0xbfa920,0xbfdd00,0x14c)','false'),
   'omit-backlink':actual.replace('nmc_u32(f+0x13c)!=v.F','false'),
   'wrong-IOSB':actual.replace('v.information=nmc_u32(f+0x130)','v.information=nmc_u32(f+0x134)'),
   'wrong-upper-dest':actual.replace('v.upper_dest=nmc_u32(u+0x24)','v.upper_dest=nmc_u32(u+0x18)'),
   'wrong-completed-chunk':actual.replace('v.file_completed=nmc_u32(f+0x1c)','v.file_completed=nmc_u32(f+0x20)'),
   'wrong-capacity':actual.replace('v.upper_capacity=nmc_u32(u+0x28)','v.upper_capacity=nmc_u32(u+0x1c)'),
   'wrong-high-offset':actual.replace('nmc_u32(f+0x138)<<32','nmc_u32(f+0x134)<<32'),
  }
 elif stage=='assets':
  mutants={'omit-source':base.replace('!doa3_file_asset_sources(read,o)', 'false'),
   'wrong-caller':base.replace('p->caller==caller','(p->caller==caller||true)'),
   'omit-kind':base.replace('v[8]!=p->kind','false'),
   'omit-bank-bound':base.replace('bank>=4','false'),
   'omit-char':base.replace('character!=p->character','false'),
   'omit-dest-binding':base.replace('destination!=dest','false'),
   'omit-output-ID':base.replace('((uint32_t)id[0]|(uint32_t)id[1]<<8)!=p->asset','false')}
 elif stage=='conditions':
  mutants={'omit-FMV':base.replace('!fmv->verified||fmv->active','false'),
   'omit-callback':base.replace('if(v.middle[14])','if(false)'),
   'omit-stream':base.replace('if(v.stream_active)','if(false)'),
   'omit-pending':base.replace('if(v.other_file_pending)','if(false)')}
 elif stage=='memory':
  mutants={'omit-lower-bound':base.replace('S-88<p.limit','false'),
   'omit-alias':base.replace('b->owner!=c->owner','false'),
   'omit-PT':base.replace('t->protected_pages[j].role==1','false'),
   'omit-thread-recheck':base.replace('thread2!=p.thread','false'),
   'omit-payload-map':base.replace('if(!nmm_range(t,&p,e->dest,e->bytes,11,false,false))return false;', ''),
   'omit-pool-alias':base.replace('(p.segments[j].pa&~4095u)==(pa&~4095u)', 'false')}
 elif stage=='return':
  mutants={'omit-thread':base.replace('p.thread!=saved->thread','false'),
   'omit-bounds':base.replace('p.base!=saved->base','false'),
   'omit-restore-map':base.replace('pa!=b->pa+(va-b->va)','false'),
   'omit-PT':base.replace('t->protected_pages[j].role==1','false')}
 else:
  mutants={'omit-post-compare':base.replace('return !memcmp(&expected, after, sizeof(expected));','return !memcmp(&expected, after, sizeof(expected)-1);'),
   'wrong-ready-count':base.replace('nm_post_u32(expected.B + 0xc, bytes);','nm_post_u32(expected.B + 0xc, bytes+1);'),
   'omit-capture-link':base.replace('nmc_u32(value.U + 4) != chain->M','false'),
   'publish-early':base.replace('expected.M[1] = 3;','expected.M[1] = 2;')}
 assert all(v!=base for v in mutants.values()),stage
 return mutants

def run(stage):
 allheaders=headers();name='xemu-doa3-file-'+stage+'.h';base=allheaders[name]
 compilers=shlex.split(os.environ.get('CCS',os.environ.get('CC','gcc clang')))
 for cc in compilers:
  with tempfile.TemporaryDirectory(prefix='doa3-file-') as td:
   tmp=Path(td)
   for n,source in allheaders.items():(tmp/n).write_text(source)
   for n in ['objects','conditions','memory','return','post','assets']:
    source=(HERE/('test-doa3-file-'+n+'.c')).read_text()
    if n=='conditions' and stage in ['memory','return','assets']:source=source.replace('int main(void)','int terminal_fixture_main(void)')
    if n=='memory' and stage=='return':source=source.replace('int main(void)','int memory_fixture_main(void)')
    (tmp/('test-doa3-file-'+n+'.c')).write_text(source)
   mutants=mutations(stage,base)
   for variant,source in [('actual',base)]+list(mutants.items()):
    (tmp/name).write_text(source);exe=tmp/'test'
    subprocess.run([cc,'-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(tmp),str(tmp/('test-doa3-file-'+stage+'.c')),'-o',str(exe)],check=True)
    p=subprocess.run([str(exe)],capture_output=True,text=True,timeout=30)
    assert (p.returncode==0)==(variant=='actual'),(stage,cc,variant,p.stdout,p.stderr)
    if variant=='actual':print(cc,p.stdout.strip(),flush=True)
   print(cc,stage,len(mutants),'compiled mutants killed',flush=True)
