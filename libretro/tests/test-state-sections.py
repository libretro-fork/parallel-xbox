#!/usr/bin/env python3
"""The sections of a savestate: their names, order, versions and sizes.

    test-state-sections.py STATE

A player's savestates outlive the core that made them: a section that goes,
moves or changes its size makes every older state unloadable. STATE is one
the core saved (the harness's --state-out). The list is the machine's as it
was when QEMU's PC parts were still in the core; a section that is meant to
change needs a version, and a load of the old one.
"""
import re
import struct
import sys

PAD = [('pci.0:02.0/1.%d%s' % (port, part), 0, 1, size)
       for port in (3, 4, 1, 2)
       for part, size in (('/usb-hub', 61), ('.1/usb-xbox-gamepad', 29))]

# name, instance, version, bytes. A tuple of bytes: the least, with the parts
# that are only there at times (a transfer under way) on top; a set: each
# of these sizes (the x87's last operation is only there when it had one).
SECTIONS = [
    ('apic', 0, 3, 181),
    ('timer', 0, 2, 58),
    ('cpu_common', 0, 1, (8,)),
    ('cpu', 0, 12, {1347, 1385}),
    ('kvm-tpr-opt', 0, 1, 144),
    ('PCIHost', 0, 1, 4),
    ('PCIBUS', 0, 1, 52),
    ('pci.0:00.0/xbox-pci', 0, 0, 276),
    ('pci.0:01.0/xbox-lpc', 0, 1, 306),
    ('pci.0:01.1/xbox-smbus', 0, 1, 276),
    ('i2c_bus', 0, 1, 1),
    ('pci.0:1e.0/PCIDevice', 0, 2, 276),
    ('PCIBUS', 1, 1, 4),
    ('i8259', 0, 1, 16),
    ('i8259', 1, 1, 16),
    ('mc146818rtc', 0, 4, (373,)),
    ('i8254', 0, 3, 108),
    ('dma', 0, 1, 75),
    ('dma', 1, 1, 75),
    ('pcspk', 0, 1, 2),
    ('pci.0:09.0/ide', 0, 3, (430,)),
    ('smbus-cx25871', 0, 1, 300),
    ('pci.0:03.0/ohci', 0, 1, (8639,)),
    ('pci.0:02.0/ohci', 0, 1, (8639,)),
    ('pci.0:04.0/nvnet', 0, 2, 1328),
    ('pci.0:05.0/mcpx-apu', 0, 1, (1457304,)),
    ('pci.0:06.0/mcpx-aci', 0, 3, 819),
    ('pci.0:1e.0:00.0/nv2a', 0, 6, 118576),
    ('smbus-storage', 0, 1, 303),
    ('pci.0:02.0/1/usb-hub', 0, 1, 61),
    ('lpc47m157', 0, 1, 3138),
    ('globalstate', 0, 1, 104),
    ('libretro-frame', 0, 1, (16,)),
] + PAD


def sections(d):
    """every section after RAM's: a start (4, id, name, instance, version)
    right behind the footer (0x7e, id) of the one before"""
    ram = d.index(b'\x03ram\0\0\0\0\0\0\0\x04')
    last, pos, out = d[ram - 4:ram], ram + 12, []
    start = rb'\x7e%s\x04(\0\0..)(.)'
    while True:
        for m in re.compile(start % re.escape(last), re.S).finditer(d, pos):
            end = m.end() + m.group(2)[0]
            name = d[m.end():end]
            if re.fullmatch(rb'[\x21-\x7e]+', name):
                break
        else:
            break
        if out:
            out[-1][3] = m.start() - pos
        instance, version = struct.unpack('>II', d[end:end + 8])
        out.append([name.decode(), instance, version, None])
        last, pos = m.group(1), end + 8
    if out:
        out[-1][3] = d.index(b'\x7e' + last, pos) - pos
    return out


def fits(size, want):
    if isinstance(want, tuple):
        return size >= want[0]
    return size in want if isinstance(want, set) else size == want


def main():
    got = sections(open(sys.argv[1], 'rb').read())
    bad = []
    for i in range(max(len(got), len(SECTIONS))):
        g = tuple(got[i]) if i < len(got) else None
        w = SECTIONS[i] if i < len(SECTIONS) else None
        if g is None or w is None or g[:3] != w[:3] or not fits(g[3], w[3]):
            bad.append('section %d: %s, expected %s' % (i, g, w))
    if bad:
        sys.exit('\n'.join(bad))
    print('ok: %d sections, as older states have them' % len(got))


main()
