# SPDX-License-Identifier: GPL-2.0-or-later
"""Check 96 callbacks of the 48 kHz ACI_PAYLOAD ROM using its RAM readbacks."""
import argparse
from decimal import Decimal, localcontext
from pathlib import Path
import re
import struct
import wave


def verify(wav, log, analog):
    reports = log.read_text(errors="replace")
    registers = {
        int(addr, 16): int(value, 16)
        for addr, value in re.findall(r"peek_0x([\da-f]+)=0x([\da-f]+)", reports)
    }
    assert "cadence_errors=0" in reports
    assert [registers[k] for k in (0x300008, 0x30000c, 0x300018)] == [0, 96000, 96000]
    # Reset values for this ROM and each of its six single-register writes.
    changes = [(0x0400, 0x0808), (0x0400, 0x0800), (0x8400, 0x0800),
               (0, 0x0800), (0, 0x8800), (0, 0x0808)]
    edges = [0]
    written_values = (0x0400, 0x0800, 0x8400, 0, 0x8800, 0x0808)
    for i, written in enumerate(written_values):
        addr = 0x310000 + i * 12
        pos = registers[addr]
        assert pos == registers[addr + 4] and pos % 2 == 0
        assert registers[addr + 8] == written
        assert pos // 2 > edges[-1]
        edges.append(pos // 2)
    with wave.open(str(wav)) as f:
        assert (f.getframerate(), f.getnchannels(), f.getsampwidth()) == (48000, 2, 2)
        samples = list(struct.iter_unpack("<hh", f.readframes(f.getnframes())))
    assert len(samples) == 76876
    assert samples[:64] == [(0, 0)] * 64
    # LVI closes the ring. Playback continues into the first descriptor.
    edges.append(len(samples) - 64)
    with localcontext() as ctx:
        ctx.prec = 60
        for start, end, (master, pcm) in zip(edges, edges[1:], [(0, 0x0808)] + changes):
            gains = []
            for shift in (8, 0):
                steps = 8 - ((master >> shift) & 63) - ((pcm >> shift) & 31)
                gain = 0 if (master | pcm) & 0x8000 else Decimal(10) ** (Decimal(3) * steps / 40)
                gains.append(gain if analog else 1)
            for i in range(start, end):
                left = ((i % 2400 * 73 + 1234 + 32768) % 65536) - 32768
                expected = tuple(max(-32768, min(32767, int(v * gain)))
                                 for v, gain in zip((left, -1 - left), gains))
                assert samples[i + 64] == expected, (i, samples[i + 64], expected)
    print("Verified 76,876 frontend stereo frames and six guest mixer transitions.")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", choices=("ac97_pcm", "ac97_analog"))
    ap.add_argument("wav", type=Path)
    ap.add_argument("log", type=Path)
    args = ap.parse_args()
    verify(args.wav, args.log, args.source == "ac97_analog")
