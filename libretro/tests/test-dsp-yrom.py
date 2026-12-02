# SPDX-License-Identifier: GPL-2.0-or-later
"""Check capture identity and independently derive identified ROM sections.

No missing coefficient is synthesized. The original captured array remains
the source for the sections whose complete construction is not established.
"""
from pathlib import Path
import hashlib
import json
import math
import re
import struct
import sys

header = Path(sys.argv[1]).resolve() / "hw/xbox/mcpx/apu/dsp/ep_yrom.h"
source = header.read_text()
body = source[source.index("static const uint32_t ep_yrom") :]
body = body[body.index("{") + 1 : body.index("};")]
body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
rom = [int(value, 16) for value in re.findall(r"0x[0-9a-fA-F]+", body)]
assert len(rom) == 2048
results = []


def verify(name, address, data):
    differences = [
        {
            "address": hex(address + index),
            "captured": hex(rom[address - 0x800 + index]),
            "derived": hex(value),
        }
        for index, value in enumerate(data)
        if value != rom[address - 0x800 + index]
    ]
    results.append(
        dict(
            name=name,
            base=hex(address),
            words=len(data),
            matches=len(data) - len(differences),
            differences=differences,
        )
    )


def q23(value):
    rounded = int(math.floor(value * (1 << 23) + 0.5))
    return max(-(1 << 23), min((1 << 23) - 1, rounded)) & 0xFFFFFF


def crc_forward(value):
    value <<= 8
    for _ in range(8):
        value = (
            (value << 1) ^ 0x8005 if value & 0x8000 else value << 1
        ) & 65535
    return value


def crc_reverse(value):
    for _ in range(8):
        value = ((value ^ 0x8005) >> 1) | 0x8000 if value & 1 else value >> 1
    return value


def i0(value):
    """Modified Bessel I0, evaluated until the sum stops changing materially."""
    term = total = 1.0
    for index in range(1, 100):
        term *= value * value / (4 * index * index)
        total += term
        if term < total * 1e-17:
            break
    return total


verify("CRC16 MSB polynomial8005", 0xD12, [crc_forward(n) for n in range(256)])
verify("CRC16 inverse byte step", 0xE12, [crc_reverse(n) for n in range(256)])
verify(
    "MDCT512 planar negative cos/sin",
    0x9B2,
    [
        q23(function(2 * math.pi * (8 * n + 1) / 4096))
        for function in (lambda x: -math.cos(x), lambda x: -math.sin(x))
        for n in range(128)
    ],
)
verify(
    "MDCT256 planar negative cos/sin",
    0xAB2,
    [
        q23(function(2 * math.pi * (8 * n + 1) / 2048))
        for function in (lambda x: -math.cos(x), lambda x: -math.sin(x))
        for n in range(64)
    ],
)
verify(
    "FFT128 five-bit reversed twiddles",
    0xF52,
    [
        q23(function(2 * math.pi * int(f"{n:05b}"[::-1], 2) / 128))
        for n in range(32)
        for function in (lambda x: -math.cos(x), math.sin)
    ],
)
verify(
    "A52 log-add formula",
    0xB32,
    [
        int(10 * math.log10(1 + 10 ** (-0.09375 * n / 10)) * 128 / 6)
        for n in range(210)
    ],
)
verify("Exponent strategy groups", 0xF12, [0, 1, 2, 4])
verify("A52 full-band channel count", 0xFC2, [2, 1, 2, 3, 3, 4, 4, 5])
verify("Trailing zero region", 0xFCA, [0] * (0x1000 - 0xFCA))

# The half-window is a cumulative normalized Kaiser window, alpha 5.
kaiser = [
    i0(5 * math.pi * math.sqrt(max(0.0, 1 - ((n - 128) / 128) ** 2)))
    for n in range(257)
]
total = sum(kaiser)
accumulator = 0.0
window = []
for value in kaiser[:256]:
    accumulator += value
    window.append(q23(math.sqrt(accumulator / total)))
verify("KBD512 alpha5 first half", 0x8B2, window)

report = dict(
    capture_source_commit="684bd93011d842abecfce2bcf902acb76f25cd7a",
    capture_sha256_le32=hashlib.sha256(struct.pack("<2048I", *rom)).hexdigest(),
    captured_words=2048,
    independently_derived_words=sum(result["words"] for result in results),
    results=results,
    qualification=(
        "Formula agreement verifies identified data sections, not independent "
        "silicon provenance; remaining coefficients are capture facts, "
        "not fabricated/generated values."
    ),
)
assert report["capture_sha256_le32"] == (
    "9f2cb3fdbb541a80f4b2b49de094949c88b4edcd4305d3c764ff0de2a852a414"
)
assert all(not result["differences"] for result in results[:-1])
assert results[-1]["differences"] == [
    {"address": "0x91d", "captured": "0x4150e9", "derived": "0x4150ea"}
]
if len(sys.argv) > 2:
    Path(sys.argv[2]).write_text(json.dumps(report, indent=2))
print(
    "EP Y ROM:2048 capture words,1491 independent formula matches,"
    "one known rounding difference;556 words retain capture provenance PASS"
)
