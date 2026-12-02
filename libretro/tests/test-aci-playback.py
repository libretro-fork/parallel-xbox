# SPDX-License-Identifier: GPL-2.0-or-later
"""Run production ACI timers, descriptor walking and MMIO against a virtual clock."""
from pathlib import Path
import os, shlex, subprocess, sys, tempfile
root = Path(sys.argv[1]).resolve()
source = (root / 'hw/xbox/mcpx/aci.c').read_text()
def function(signature):
    start = source.index(signature); end = source.index('{', start) + 1; depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}'); end += 1
    return source[start:end]
constants = source[source.index('#define SR_FIFOE'):source.index('/* codec registers */')]
registers = source[source.index('/* codec registers */'):source.index('/* PCM out pacing:')]
pacing = source[source.index('#define PO_PERIOD_NS'):source.index('typedef struct BD {')]
types = source[source.index('typedef struct BD {'):source.index('#define MCPX_ACI_DEVICE')]
production = '\n'.join(function(name) for name in (
    'static bool aci_sound_engine_active(', 'static uint16_t mixer_load(MCPXACIState *s, uint32_t i)\n{', 'static void po_open(', 'static void po_set_active(', 'static void po_earn(', 'static uint32_t po_take(',
    'static void so_set_active(', 'static void so_earn(', 'static uint32_t so_take(',
    'static void advance_bd(', 'static void fetch_bd(', 'static void update_sr(', 'static void voice_set_active(',
    'static void reset_bm_regs(', 'static void reset_bus_masters(', 'static void playback_payload(', 'static void transfer_playback(',
    'static void transfer_po(', 'static void transfer_so(', 'static void aci_service_po(MCPXACIState *s, int64_t deadline_ns)\n{', 'static void aci_service_so(MCPXACIState *s, int64_t deadline_ns)\n{', 'void mcpx_aci_service(', 'static void po_tick(', 'static void so_tick(',
    'static uint32_t nabm_readb(', 'static uint32_t nabm_readw(', 'static uint32_t nabm_readl(',
    'static void nabm_writeb(', 'static void nabm_writew(', 'static void nabm_writel(', 'static uint64_t nabm_read(',
    'static void nabm_write(', 'static int mcpx_aci_post_load('))
assert '.post_load = mcpx_aci_post_load,' in source
schema = source[source.index('static const VMStateDescription vmstate_mcpx_aci'):source.index('static void mcpx_aci_class_init(')]
assert '.version_id = 3,' in schema and '.minimum_version_id = 1,' in schema
for field in ('so_active', 'so_credit', 'so_last_ns', 'so_rem', 'so_timer'):
    assert f'({field}, MCPXACIState, 3)' in source, field
realize = function('static void mcpx_aci_realize(')
assert 'lr_dsp_register_guarded_timer(so_tick);' in realize
assert 'timer_new_ns(QEMU_CLOCK_VIRTUAL, so_tick, d)' in realize
assert 'timer_free(d->so_timer);' in function('static void mcpx_aci_exit(')
code = Path(__file__).with_suffix('.c').read_text().replace('/* CONSTANTS */', constants).replace('/* REGISTERS */', registers).replace('/* PACING */', pacing).replace('/* TYPES */', types).replace('/* PRODUCTION */', production)
compiler = shlex.split(sys.argv[2] if len(sys.argv) > 2 else 'cc')
flags = ['-I', str(root), '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror'] + shlex.split(os.environ.get('ACI_PLAYBACK_CFLAGS', '-fsanitize=undefined -fsanitize-undefined-trap-on-error'))
runner = shlex.split(os.environ.get('ACI_PLAYBACK_RUNNER', ''))
mutations = {
    'active-PO-cap': ('s->po_credit = aci_sound_engine_active(s) ? 0 : s->po_cap;', 's->po_credit = s->po_cap;', b's.po_credit==0 && s.so_credit==0'),
    'active-SO-cap': ('s->so_credit = aci_sound_engine_active(s) ? 0 : SO_CAP_BYTES;', 's->so_credit = SO_CAP_BYTES;', b's.po_credit==0 && s.so_credit==0'),
    'active-fallback-PO': ('if (!aci_sound_engine_active(s)) {\n        aci_service_po(s, now);', 'if (true) {\n        aci_service_po(s, now);', b'position(&s,PO_INDEX)-before_po<=128'),
    'active-fallback-SO': ('if (!aci_sound_engine_active(s)) {\n        aci_service_so(s, now);', 'if (true) {\n        aci_service_so(s, now);', b's.po_last_ns==po_last && s.so_last_ns==so_last'),
    'global-time-credit': ('po_earn(s, deadline_ns);', 'po_earn(s, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));', b'position(&s,PO_INDEX)==(uint64_t)deadline*rates[ri]/NANOSECONDS_PER_SECOND*4'),
    'rate-settlement-omitted': ('        aci_service_po(s, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));', '        (void)s;', b's.po_rem==(int64_t)(numerator%NANOSECONDS_PER_SECOND)'),
    'future-anchor-rewind': ('!s->po_active || deadline_ns < s->po_last_ns', '!s->po_active', b's.po_last_ns==last'),
    'start-advances-CIV': ('            } else {\n                fetch_bd(s, r);\n                r->sr &= ~SR_DCH;', '            } else {\n                advance_bd(r);\n                fetch_bd(s, r);\n                r->sr &= ~SR_DCH;', b'r->civ==0 && r->picb==1 && r->piv==0'),
    'empty-IRQ-unpublished': ('            update_sr(s, r, new_sr);\n            /* No source time', '            r->sr = new_sr;\n            /* No source time', b's.dev.irq && (r->sr&SR_LVBCI)'),
    'linear-list': ('r->civ = r->civ == r->lvi ? 0 : (r->civ + 1) % 32;', 'r->civ = (r->civ + 1) % 32;', b'r->civ==0 && r->picb==1'),
    'ignored-CIV': ('r->civ = val % 32;', 'r->civ = r->civ;', b'r->civ==(civ+1)%32 && !r->bd_valid'),
    'old-PIV-byte': ('        val = r->civ;\n        break;\n    case PI_CR:', '        val = r->piv;\n        break;\n    case PI_CR:', b'nabm_read(&s,base+10,1)==civ'),
    'old-PIV-dword': ('return r->picb | (r->civ << 16)', 'return r->picb | (r->piv << 16)', b'((nabm_read(&s,base+8,4)>>16)&255)==civ'),
    'empty-bound-overrun': ('if (++empty_descriptors >= 32)', 'if (++empty_descriptors >= 34)', b'as.reads-before<=32'),
    'skip-empty-delay': ('if (++empty_descriptors >= 32)', 'if (++empty_descriptors >= 1)', b's.dev.irq && (r->sr&SR_LVBCI)'),
    'invalid-descriptor-data': ('memset(b, 0, sizeof(b));', '(void)b;', b'as.reads-before<=32 && s.so_credit==credit'),
    'missing-spdif-clock': ('so_set_active(s, on);', '(void)on;', b'so.armed && !po.armed'),
    'shared-pcm-credit': ('index == SO_INDEX ? so_take(s, temp) : po_take(s, temp)', 'po_take(s, temp)', b'position(&s,SO_INDEX)-begin==192000'),
    'legacy-clock': ('if (version < 3) {', 'if (version < 0) {', b's.so_active && s.so_credit==SO_CAP_BYTES'),
    'odd-descriptor-stall': ('got -= got % SO_DMA_UNIT_BYTES;', 'got -= got % SO_FRAME_BYTES;', b'(r->sr&(SR_BCIS|SR_LVBCI|SR_DCH|SR_CELV))==(SR_BCIS|SR_LVBCI)'),
    'reserved-status': ('r->sr &= SR_VALID_MASK;', '(void)r->sr;', b'r->sr == (3u |'),
    'status-update-reserved-bits': ('r->sr = new_sr & SR_VALID_MASK;', 'r->sr = new_sr;', b'r->sr == 0x1f'),
    'mmio-list-alignment': ('r->bdbar = val & ~7u;', 'r->bdbar = val & ~3u;', b'nabm_read(&s, base, 4) == (value & 0xfffffff8u)'),
    'restored-list-alignment': ('r->bdbar &= ~7u;', 'r->bdbar &= ~3u;', b'r->bdbar == 0x1000'),
    'prefetched-descriptor-discarded': ('r->bdbar &= ~7u;', 'r->bdbar &= ~7u; r->bd_valid = 0;', b'legacy->piv==2 && legacy->bd_valid==1 && s.dev.irq_calls==irq_calls'),
    'restored-irq-republished': ('r->bdbar &= ~7u;\n            r->sr &= SR_VALID_MASK;', 'r->bdbar &= ~7u;\n            update_sr(s, r, r->sr);', b'legacy->piv==2 && legacy->bd_valid==1 && s.dev.irq_calls==irq_calls'),
}
with tempfile.TemporaryDirectory(prefix='aci-playback-') as temporary:
    path = Path(temporary)
    for name in ('production', *mutations):
        test = code
        if name in mutations:
            old, new, marker = mutations[name]; assert test.count(old) == 1; test = test.replace(old, new, 1)
        c = path / 'test.c'; exe = path / 'test.exe'; c.write_text(test)
        subprocess.run(compiler + flags + [str(c), '-o', str(exe)], check=True)
        result = subprocess.run(runner + [str(exe)], capture_output=True, timeout=30)
        if name == 'production':
            sys.stdout.buffer.write(result.stdout)
            if result.returncode: sys.stderr.buffer.write(result.stderr)
            result.check_returncode()
        else:
            assert (result.returncode and b'ACI playback:' in result.stderr and
                    marker.replace(b' ', b'') in result.stderr.replace(b' ', b'')), (name, result.stderr)
            print('Negative control rejected:', name)
