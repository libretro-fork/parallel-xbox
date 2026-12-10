#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import os,shlex,subprocess,sys,tempfile
r=Path(sys.argv[1]).resolve();cc=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc');l=r/'libretro-common'
source=(r/'block/libretro-disk.c').read_text()
def function(name):
 start=source.index('\n',source.index(name)) # find body from signature, not next function
 brace=source.index('{',start);depth=1;end=brace+1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 begin=source.rfind('\n',0,source.index(name))+1
 return source[begin:end]
api=function('bool lr_disk_retain_ready_raw_view(');release=function('void lr_disk_release_read_view(')
mutants={
 'BQL':('!bql_locked()','false'), 'media':('blk->media_id != media_id','false'),
 'optical-unit':('blk->dinfo->unit != 1','false'),
 'RAW':('blk->m.kind != LR_MEDIUM_FILE','false'),
 'readonly':('blk->m.writable','false'),
 'classification':('!blk->m.xbox_disc','false'),
 'extent':('size > (uint64_t)blk->m.length - offset','false'),
 'retain':('lr_file_retain_read_view(blk->m.file, blk->m.base + offset,\n                                     size, owner)','lr_file_view(blk->m.file, blk->m.base + offset, size)'),
}
with tempfile.TemporaryDirectory(prefix='ready-raw-') as td:
 p=Path(td);image=p/'input.raw';image.write_bytes(bytes((i*37+11)&255 for i in range(128*1024)))
 sources=['compat/fopen_utf8.c','string/rstrtod.c','time/rtime.c','streams/file_stream.c','vfs/vfs_implementation.c','file/file_path.c','file/file_path_io.c','encodings/encoding_utf.c','compat/compat_strl.c','compat/compat_posix_string.c','string/stdstring.c']
 flags=shlex.split(os.environ.get('READY_VIEW_CFLAGS','-fsanitize=address,undefined -fno-sanitize-recover=all'))
 flags+=['-DHAVE_MMAP'] if os.name!='nt' else []
 common=['-O1','-g','-std=gnu11','-D_GNU_SOURCE','-ffunction-sections','-fdata-sections','-I'+str(p),'-I'+str(r),'-I'+str(l/'include'),*flags]
 objects=[]
 for i,f in enumerate([r/'block/libretro-file.c',*[l/x for x in sources]]):
  obj=p/f'{i}.o';subprocess.run(cc+common+['-c',str(f),'-o',str(obj)],check=True);objects.append(str(obj))
 def run(body,negative=False):
  (p/'ready-view-source.inc').write_text(body+'\n'+release+'\n');exe=p/'test'
  subprocess.run(cc+common+[str(Path(__file__).with_suffix('.c')),*objects,'-Wl,--gc-sections','-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc','-pthread','-o',str(exe)],check=True)
  x=subprocess.run([str(exe),str(image)],capture_output=True,text=True,timeout=60)
  assert (x.returncode!=0)==negative,(x.returncode,x.stdout,x.stderr)
  if not negative:print(x.stdout.strip(),flush=True)
 run(api)
 for name,(a,b) in mutants.items():
  assert a in api,name;run(api.replace(a,b),True);print('killed',name,flush=True)
 # An actual native readonly file without mapping is a normal refusal, not
 # a fake NULL returned by a stubbed file transport.
 (p/'ready-view-source.inc').write_text(api+'\n'+release+'\n')
 exe=p/'unmapped'
 subprocess.run(cc+common+['-DLR_FILE_FILESTREAM=0','-DREADY_EXPECT_UNMAPPED',str(Path(__file__).with_suffix('.c')),str(r/'block/libretro-file.c'),'-Wl,--gc-sections','-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc','-pthread','-o',str(exe)],check=True)
 subprocess.run([str(exe),str(image)],check=True,timeout=60)
