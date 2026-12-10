# SPDX-License-Identifier: GPL-2.0-or-later
"""Production CHD worker lifetime, publication, queue pressure and byte oracles."""
from pathlib import Path
import importlib.util, os, shlex, struct, subprocess, sys, tempfile
root=Path(sys.argv[1]).resolve();cc=sys.argv[2] if len(sys.argv)>2 else 'cc'
windows='mingw' in cc
spec=importlib.util.spec_from_file_location('fixtures',Path(__file__).with_name('test-chd-codecs.py'))
fixtures=importlib.util.module_from_spec(spec);spec.loader.exec_module(fixtures)
with tempfile.TemporaryDirectory(prefix='chd-worker-') as tmp:
    work=Path(os.environ.get('CHD_WORKER_WORK',tmp)).resolve();work.mkdir(parents=True,exist_ok=True)
    fixtures.generate(work,trim=0)
    # Real createdvd-style metadata: the decoder synthesises one DVD track.
    def tagged(source,target,items):
        image=bytearray((work/source).read_bytes());at=len(image)
        struct.pack_into('>Q',image,48,at)
        for index,(tag,payload) in enumerate(items):
            following=at+16+len(payload) if index+1<len(items) else 0
            image+=struct.pack('>IIQ',tag,len(payload),following)+payload
            at=following
        (work/target).write_bytes(image)
    tagged('v5.chd','v5-dvd.chd',[(0x44564420,b'\0')])
    tagged('v5-zstd.chd','v5-zstd-dvd.chd',[(0x44564420,b'\0')])
    cd=(0x43485452,b'TRACK:1 TYPE:MODE1 SUBTYPE:NONE FRAMES:64\0')
    tagged('v5.chd','v5-cd.chd',[cd])
    tagged('v5.chd','v5-mixed.chd',[(0x44564420,b'\0'),cd])
    # Independent4MiB cooked-DVD fixture, no game assets or downloaded bytes.
    raw=bytes(((i*13)^(i>>9))&255 for i in range(0x400000))
    (work/'batch.raw').write_bytes(raw)
    subprocess.run([sys.executable,str(root/'libretro/tests/make-chd-fixture.py'),str(work/'batch.raw'),str(work/'batch.chd'),'v3-zlib'],check=True)
    subprocess.run([sys.executable,str(root/'libretro/tests/make-chd-fixture.py'),str(work/'batch.raw'),str(work/'batch-v5.chd'),'v5-zstd'],check=True)
    import hashlib
    image=bytearray((work/'batch-v5.chd').read_bytes())
    image[64:84]=hashlib.sha1(raw).digest()
    image[84:104]=hashlib.sha1(raw).digest()
    (work/'batch-v5.chd').write_bytes(image)
    block=(root/'block/libretro-disk.c').read_text()
    start=block.index('static bool lr_disk_chd_batch_empty(')
    end=block.index('QEMU_BUILD_BUG_ON',start)
    wrapper=block[start:end]
    (work/'block-batch-wrapper.inc').write_text(wrapper)
    files=['libretro-common/formats/chd/rchd.c',
           'libretro-common/formats/flac/rflac.c','libretro-common/formats/7z/r7z_lzma.c',
           *['libretro-common/encodings/encoding_'+n+'.c' for n in
             ['huffman','rzstd','xxh64','deflate','crc32']],
           'libretro-common/features/features_cpu.c','libretro-common/rthreads/rthreads.c',
           'libretro-common/rthreads/retro_eventcount.c','libretro-common/queues/retro_spsc.c']
    if windows:files+=['libretro-common/time/rtime.c','libretro-common/compat/compat_strl.c']
    binary=os.environ.get('CHD_WORKER_BINARY',str(work/'test'))
    flags=shlex.split(os.environ.get('CHD_WORKER_CFLAGS',
                     '-static' if windows else '-fsanitize=address,undefined'))
    common=[cc,'-O2','-g','-std=gnu11','-Wall','-Wextra',*flags,
            '-Wno-unused-parameter','-Wno-cast-function-type','-DHAVE_THREADS',
            '-DHAVE_RCHD_DEFLATE','-DHAVE_RCHD_LZMA','-DHAVE_RCHD_FLAC','-DHAVE_RCHD_ZSTD',
            '-I'+str(work),'-I'+str(root),'-I'+str(root/'include'),'-I'+str(root/'block'),'-I'+str(root/'libretro-common/include')]
    objects=[]
    for index,name in enumerate(files):
        obj=work/(str(index)+'.o')
        subprocess.run(common+['-c',str(root/name),'-o',str(obj)],check=True)
        objects.append(str(obj))
    def build(extra=()):
        subprocess.run(common+list(extra)+[str(root/'libretro/tests/test-chd-block-batch.c'),*objects,
            '-pthread','-lm','-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc','-o',binary],check=True)
    build()
    if not os.environ.get('CHD_WORKER_SKIP_RUN'):
        subprocess.run([binary,str(work)],check=True,timeout=60)
        mutants={
            'BQL':('!bql_locked() || !blk','false || !blk'),
            'optical-bus':('blk->dinfo->bus ||','false ||'),
            'optical-unit':('blk->dinfo->unit!=1','false'),
            'readonly':('blk->m.writable ||','false ||'),
            'registry':('blk_by_legacy_dinfo(disc)!=blk','(blk_by_legacy_dinfo(disc),false)'),
            'backend-token':('(uintptr_t)blk==b->backend_identity','true'),
            'decoder-token':('(uintptr_t)blk->m.chd==b->decoder_identity','true'),
            'decoded-range':('b->decoded.offset==b->image_base+b->offset','true'),
            'occupied':('!lr_disk_chd_batch_empty(out)','(lr_disk_chd_batch_empty(out),false)'),
        }
        for name,(old,new) in mutants.items():
            assert old in wrapper,name
            (work/'block-batch-wrapper.inc').write_text(wrapper.replace(old,new))
            build()
            result=subprocess.run([binary,str(work)],capture_output=True,timeout=60)
            assert result.returncode!=0,(name,result.stdout,result.stderr)
            print('Rejected block batch control:',name,flush=True)
