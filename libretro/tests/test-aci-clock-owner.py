# SPDX-License-Identifier: GPL-2.0-or-later
"""Run actual APU clock/control dispatch with observed DSP and ACI endpoints."""
from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile
root=Path(sys.argv[1]).resolve()
compiler=shlex.split(sys.argv[2] if len(sys.argv)>2 else 'cc')
apu=(root/'hw/xbox/mcpx/apu/apu.c').read_text(encoding='utf-8')
def function(name):
    match=re.search(r'^(?:static )?(?:void|bool)\s+'+name+r'\([^;{]*\)\s*\{',apu,re.M)
    assert match,name
    end=apu.index('{',match.start())+1;depth=1
    while depth:
        depth+=(apu[end]=='{')-(apu[end]=='}');end+=1
    return apu[match.start():end]
production='\n'.join(function(n)for n in ['apu_controls_running','mcpx_apu_sound_engine_active','mcpx_apu_write','apu_tick_advance','apu_step','apu_tick_hold','apu_catch_up','mcpx_apu_tick_release'])
fixture=Path(__file__).with_suffix('.c').read_text().replace('/* PRODUCTION */',production)
faults={
 'no-op-write-service':('old_running != apu_controls_running(sectl, fectl)','true','!count && !timer_updates && state.next_tick_ns==666666'),
 'host-now-for-catchup':('mcpx_aci_service(d->aci, deadline_ns);','mcpx_aci_service(d->aci, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));','services[0]==10666667'),
 'no-catchup-guard':('if (d->tick_running) {','if (false) {','frames==1 && maximum_depth==1 && count==2'),
 'unrounded-source-grid':('d->next_tick_ns + (d->tick_rem != 0)','d->next_tick_ns','services[0]==10666667'),
 'tick-not-held':('if (apu_tick_hold(d, now)) {','if (apu_tick_hold(d, now) && false) {','count==2 && services[0]==now && services[1]==now'),
 'nested-global-time':('d->tick_running ? d->tick_deadline_ns : now','now','services[0]==666667 && services[1]==666667'),
}
flags=shlex.split(os.environ.get('ACI_CLOCK_OWNER_CFLAGS','-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner=shlex.split(os.environ.get('ACI_CLOCK_OWNER_RUNNER',''))
# Device links are non-migrated and both teardown orders disconnect them.
assert 'mcpx_apu_connect_aci(apu, aci);' in (root/'hw/xbox/xbox.c').read_text()
assert 'mcpx_apu_connect_aci(dev, NULL);' in apu
assert 'mcpx_apu_connect_aci(d->apu, NULL);' in (root/'hw/xbox/mcpx/aci.c').read_text()
with tempfile.TemporaryDirectory(prefix='aci-clock-owner-')as directory:
    path=Path(directory);source=path/'test.c';exe=path/'test'
    for name in ['production',*faults]:
        code=fixture
        if name in faults:
            old,new,marker=faults[name];assert code.count(old)==1,(name,code.count(old));code=code.replace(old,new,1)
        source.write_text(code)
        subprocess.run(compiler+['-std=gnu11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-unused-variable','-I'+str(root),str(source),*flags,'-o',str(exe)],check=True)
        result=subprocess.run(runner+[str(exe)],capture_output=True,timeout=30)
        if name=='production':
            sys.stdout.buffer.write(result.stdout);sys.stderr.buffer.write(result.stderr);result.check_returncode()
        else:
            assert result.returncode==1 and re.sub(rb'\s+',b'',marker.encode()) in re.sub(rb'\s+',b'',result.stderr),(name,result.returncode,result.stderr)
            print('ACI owner fault rejected:',name,result.stderr.decode().strip(),flush=True)
