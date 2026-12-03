"""Bounded cloth ownership, RAM-only page reads and exact response bytes.

Ordinary CI substitutes only the immutable private-asset identity predicate;
its real hash implementation remains compiled and is tested for refusal.
An optional private raw state exercises the actual positive geometry/build guards.
"""
from pathlib import Path
import math,os,re,shlex,struct,subprocess,sys,tempfile
root=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc');runner=shlex.split(os.environ.get('DOA3_CLOTH_RUNNER',''));flags=shlex.split(os.environ.get('DOA3_CLOTH_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
s=(root/'xemu-xbe.c').read_text();header=(root / 'patches/doa3/xemu-doa3-cloth.h').read_text()
def function(name):
 m=re.search(r'^(?:static )?bool '+name+r'\([^;{]*\)\s*\{',s,re.M);assert m,name
 end=s.index('{',m.start())+1;d=1
 while d:d+=(s[end]=='{')-(s[end]=='}');end+=1
 return s[m.start():end]
fixture=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */','\n'.join(function(n) for n in ('doa3_cloth_guest_read','xemu_doa3_normalize_cloth')))
# The independently calculated oracle reproduces the tested response, while
# keeping platform libm and float conversion outside the production hot path.
rows=[[0x3b83126e,0x3f800000,0x3e4ccccc,0x3dcccccc,0x3e4ccccc]]
for fps in (90,120):
 dt=60/fps;l1=(.96+math.sqrt(.96**2-.64))/2;l2=.16/l1;det=.16**dt;a=l1**dt+l2**dt-det;k=1-a;d=det/a;g=(k/a)*4;b=d-1+g*1.8/dt
 rows.append([struct.unpack('<I',struct.pack('<f',x))[0] for x in (.004*g,b,d,.1*g,k)])
oracle='static const uint32_t expected_response[3][5]={'+','.join('{'+','.join(hex(x) for x in row)+'}' for row in rows)+'};\n'
def instrument_header(text):
 text=text.replace('static inline bool doa3_cloth_geometry(', 'static inline bool doa3_cloth_geometry_actual(',1)
 point=text.index('static inline int doa3_cloth_response_index')
 return text[:point]+'''static inline bool doa3_cloth_geometry(Doa3Read read,void *opaque,uint32_t address,unsigned role){
 geometry_calls++;
 return trust_geometry || doa3_cloth_geometry_actual(read,opaque,address,role);
}
'''+text[point:]
def run_case(label, source, h, private=False, must_pass=True):
 with tempfile.TemporaryDirectory(prefix='doa3-cloth-') as name:
  tmp=Path(name);exe=tmp/'test.exe';test=tmp/'test.c';test.write_text(source)
  for filename in ('xemu-doa3-fps.h','xemu-doa3-camera.h','xemu-doa3-wave.h'):
   (tmp/filename).write_text((root/'patches/doa3'/filename).read_text())
  (tmp/'xemu-doa3-cloth.h').write_text(instrument_header(h));(tmp/'cloth-response-oracle.inc').write_text(oracle)
  command=cc+['-I',str(root),'-I',str(root/'patches/doa3'),'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-function',*flags,str(test),'-o',str(exe)]
  subprocess.run(command,check=True)
  result=subprocess.run(runner+[str(exe)]+(sys.argv[3:] if private else []),cwd=root,capture_output=True,text=True,timeout=60)
  if must_pass:
   if result.returncode: raise RuntimeError(label+' failed\n'+result.stdout+result.stderr)
   print(result.stdout.strip())
  elif result.returncode==0: raise RuntimeError('fault escaped: '+label)
  else: print('Rejected fault: '+label)
run_case('production',fixture,header,private=True)
def replace_once(text,before,after):
 assert text.count(before)==1,(before,text.count(before))
 return text.replace(before,after,1)
faults=[
 ('player mistaken for model bank',fixture,replace_once(header,'actor = 0x3c8408 + binding[2] * 0x215a0;','actor = 0x3c8408 + player * 0x215a0;')),
 ('lost model identity',fixture,replace_once(header,'memcmp(binding, model, sizeof(model))','false')),
 ('lost bank bound',fixture,replace_once(header,'binding[2] >= 4','false')),
 ('missing external owner',replace_once(fixture,'bool xemu_doa3_normalize_cloth(unsigned fps)\n{\n    LR_DSP_EXTERNAL_GUARD;','bool xemu_doa3_normalize_cloth(unsigned fps)\n{'),header),
 ('missing RAM read notification',replace_once(fixture,'lr_dsp_ownership_callback(NULL, region, offset, n, false);',';'),header),
 ('missing RAM write notification',replace_once(fixture,'lr_dsp_ownership_callback(NULL, maps[i].region, maps[i].offset,\n                                      DOA3_CLOTH_PARAMETER_BYTES, true);',';'),header),
 ('wrong high-rate response',fixture,replace_once(header,'0x3aa600a9','0x3aa600aa')),
 ('lost OFF restore',fixture,replace_once(header,'unsigned target = fps == 90 ? 1 : fps == 120 ? 2 : 0;','unsigned target = fps == 90 ? 1 : 2;')),
 ('skip geometry identity',fixture,replace_once(header,'if (!doa3_cloth_geometry(read, opaque, anchor[0], 0) ||','if (false && (!doa3_cloth_geometry(read, opaque, anchor[0], 0) ||').replace('!doa3_cloth_geometry(read, opaque, anchor[1], 1))','!doa3_cloth_geometry(read, opaque, anchor[1], 1)))',1)),
 ('rehash unchanged owner',fixture,replace_once(header,'if ((unsigned)row == target)','if (false && (unsigned)row == target)')),
 ('omit title validation',replace_once(fixture,'if (!doa3_fps_validated)','if (false && !doa3_fps_validated)'),header),
 ('omit page split',replace_once(fixture,'MIN(size - done, TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK))','size - done'),header),
 ('accept unavailable write maps',replace_once(fixture,'length < DOA3_CLOTH_PARAMETER_BYTES)','false)'),header),
 ('lose shared owner dedupe',replace_once(fixture,'maps[i].duplicate = true;','maps[i].duplicate = false;'),header),
 ('cross-page coefficient write',replace_once(fixture,'DOA3_CLOTH_PARAMETER_BYTES >\n                TARGET_PAGE_SIZE - (physical & ~TARGET_PAGE_MASK)','false'),header),
]
for label,source,h in faults: run_case(label,source,h,must_pass=False)
