# SPDX-License-Identifier: GPL-2.0-or-later
"""Puts a console game into the shader dictionary, by its title ID.

    python3 seed-title.py data/shader_seeds.bin 54430001 <seed file...>

The seed files are ones the core wrote while the game was played
(system/parallel-xbox/shader_seeds), on Vulkan or Direct3D: their shader
states are the generators', the same on each. The entry replaces the one the
title has; the others stay byte for byte.

Direct3D 12's files also have pipeline states, which go by the bytes of the
shaders they were made with: a change to what spv-dxil.c or the generators
write leaves them unused, and the entry is worth making again.
"""
import struct, sys, zlib

DICT, SEED = 0x44445358, 0x44455358
VK_STATES, D3D_STATES, D3D12_PIPELINES = 3, 5, 6  # pgraph/seed.h

dictionary, title = sys.argv[1], int(sys.argv[2], 16)
name = b'title:%08x' % title
states, size = [], None
pipelines, pipeline_size = [], None
for path in sys.argv[3:]:
    raw = open(path, 'rb').read()
    magic, version, sections, _ = struct.unpack_from('<4I', raw)
    assert (magic, version) == (SEED, 1), path + ': not a seed file'
    at = 16
    for _ in range(sections):
        kind, item, count, _ = struct.unpack_from('<4I', raw, at)
        at += 16
        if kind in (VK_STATES, D3D_STATES) and count:
            assert size in (None, item), path + ': of another build'
            size = item
            states += [raw[at + i * item:at + (i + 1) * item]
                       for i in range(count)]
        elif kind == D3D12_PIPELINES and count:
            assert pipeline_size in (None, item), path + ': of another build'
            pipeline_size = item
            pipelines += [raw[at + i * item:at + (i + 1) * item]
                          for i in range(count)]
        at += item * count
states = list(dict.fromkeys(states))
pipelines = list(dict.fromkeys(pipelines))
assert states, 'no shader states'
raw = struct.pack('<8I', SEED, 1, 2 if pipelines else 1, 0,
                  VK_STATES, size, len(states), 0)
raw += b''.join(states)
if pipelines:
    raw += struct.pack('<4I', D3D12_PIPELINES, pipeline_size,
                       len(pipelines), 0) + b''.join(pipelines)

data = open(dictionary, 'rb').read()
magic, version, games = struct.unpack_from('<III', data)
assert (magic, version) == (DICT, 1), 'not a seed dictionary'
offset = 12 + games * 40
entries = []
for i in range(games):
    game, raw_len, z_len = struct.unpack_from('<32sII', data, 12 + i * 40)
    if game.rstrip(b'\0') != name:
        entries.append((game, raw_len, data[offset:offset + z_len]))
    offset += z_len
entries.append((name.ljust(32, b'\0'), len(raw), zlib.compress(raw, 9)))
with open(dictionary, 'wb') as out:
    out.write(struct.pack('<III', magic, version, len(entries)))
    for game, raw_len, z in entries:
        out.write(struct.pack('<32sII', game, raw_len, len(z)))
    for _, _, z in entries:
        out.write(z)
print('%s: %d states, %d Direct3D 12 pipeline states, %d bytes' %
      (name.decode(), len(states), len(pipelines), len(entries[-1][2])))
