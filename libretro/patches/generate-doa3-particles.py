#!/usr/bin/env python3
"""Reproduce the owned i386 helper inside its existing audited padding spans.

Requires native GCC/ld with i386 support, Capstone, and a private original XBE.
No code allocation is inferred here: any compiler/size/reservation change
requires a fresh ownership, save-compatibility and execution audit.
"""
import argparse
from pathlib import Path
import re
import shlex
import struct
import subprocess
import tempfile
from capstone import Cs, CS_ARCH_X86, CS_MODE_32, CS_GRP_JUMP, CS_GRP_CALL
from capstone.x86 import X86_OP_IMM, X86_OP_MEM

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--xbe", required=True, type=Path)
parser.add_argument("--cc", default="gcc")
parser.add_argument("--ld", default="ld")
parser.add_argument("--write", action="store_true", help="requires compatibility audit before delivery")
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
header_path = root / "patches/doa3/xemu-doa3-particles.h"
header = header_path.read_text()
helpers = []
for m in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}", header):
    data = bytes(int(v.strip(),16) for v in m[3].split(",") if v.strip())
    assert len(data) == int(m[2])
    helpers.append((int(m[1],16), data))
assert len(helpers) > 100
assert sum(len(b) for _,b in helpers)+20 == int(re.search(r"DOA3_PARTICLE_BYTES = (\d+)", header)[1])
image = args.xbe.read_bytes()
u32 = lambda offset: struct.unpack_from("<I", image, offset)[0]
sections = []
for i in range(u32(0x11c)):
    h = u32(0x120) - u32(0x104) + i * 56
    sections.append((u32(h+4), u32(h+12), u32(h+16)))
def original(address, size):
    for va, raw, n in sections:
        if va <= address and address + size <= va + n:
            return image[raw+address-va:raw+address-va+size]
    raise ValueError(hex(address))
prefix_match = re.search(r"doa3_particle_predecessors\[\] = \{(.*?)\};", header, re.S)
assert prefix_match
prefix_hashes = [int(value,16) for value in re.findall(r"UINT64_C\((0x[0-9a-f]+)\)", prefix_match[1])]
assert len(prefix_hashes) == len(helpers)
def fingerprint(data):
    value = 14695981039346656037
    for byte in data: value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return value
for (address, _), expected in zip(helpers, prefix_hashes):
    assert fingerprint(original(address-16,16)) == expected
capacities = []
for address, owned in helpers:
    assert original(address-1,1) == b"\xc3"
    n = 0
    while n < 15 and original(address+n,1) == b"\x90": n += 1
    assert n >= len(owned)
    capacities.append(n)
with tempfile.TemporaryDirectory(prefix="doa3-particle-generation-") as temporary:
    temporary = Path(temporary)
    obj, executable = temporary / "guest.o", temporary / "guest.elf"
    subprocess.run(shlex.split(args.cc) + ["-m32", "-Os", "-ffreestanding", "-fno-pic", "-fno-pie", "-fno-stack-protector", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables", "-fomit-frame-pointer", "-mpreferred-stack-boundary=2", "-mincoming-stack-boundary=2", "-mno-sse", "-mfpmath=387", "-c", Path(__file__).with_name("doa3-particles-guest.c").as_posix(), "-o", obj.as_posix()], check=True)
    subprocess.run(shlex.split(args.ld) + ["-m", "elf_i386", "-Ttext", "0x02000000", "--section-start", ".rodata=0x02010000", "-e", "particle_step", obj.as_posix(), "-o", executable.as_posix()], check=True)
    elf = executable.read_bytes()
shoff = struct.unpack_from("<I",elf,32)[0]
shsize,shn,shstr = struct.unpack_from("<HHH",elf,46)
sh = [struct.unpack_from("<10I",elf,shoff+i*shsize) for i in range(shn)]
names = elf[sh[shstr][4]:sh[shstr][4]+sh[shstr][5]]
name = lambda o: names[o:names.index(0,o)].decode()
sections = {name(s[0]):s for s in sh}
text, ro = sections[".text"], sections[".rodata"]
base, rbase = text[3], ro[3]
code, rdata = elf[text[4]:text[4]+text[5]], elf[ro[4]:ro[4]+ro[5]]
symbols = {}
for section in sh:
    if section[1] != 2: continue
    strings = sh[section[6]]
    strings = elf[strings[4]:strings[4]+strings[5]]
    for off in range(section[4],section[4]+section[5],section[9]):
        n,v,size,info,other,idx = struct.unpack_from("<IIIBBH",elf,off)
        if n: symbols[strings[n:strings.index(0,n)].decode()] = v
md = Cs(CS_ARCH_X86,CS_MODE_32)
md.detail = True
instructions = list(md.disasm(code,base))
assert sum(i.size for i in instructions) == len(code)
def encoded_size(i):
    if len(i.bytes)==2 and 0x70<=i.bytes[0]<=0x7f: return 6
    if i.bytes[0]==0xeb: return 5
    return i.size
# The final two owned spans are the existing two float constants. A new
# constant or a larger/new helper requires a new audit rather than new gaps.
assert len(rdata)==8 and all(len(data)==4 for _,data in helpers[-2:])
mapping, blocks, data = {}, [], []
for i,(address,_) in enumerate(helpers[-2:]):
    piece = rdata[4*i:4*i+4]
    data.append((address,piece))
    for b in range(4): mapping[rbase+4*i+b] = address+b
position = 0
for (address,_),capacity in zip(helpers[:-2],capacities[:-2]):
    items, length = [], 0
    while position<len(instructions) and length+encoded_size(instructions[position])<=capacity-5:
        ins=instructions[position]
        items.append(ins)
        mapping[ins.address]=address+length
        length+=encoded_size(ins)
        position+=1
    assert items, "compiler changed an audited instruction/gap boundary"
    blocks.append((address,capacity,items))
assert position==len(instructions), "compiler output exceeds existing audited allocation"
def mapped(value):
    if base<=value<base+len(code) or rbase<=value<rbase+len(rdata):
        assert value in mapping
        return mapping[value]
    return value
result = []
for k,(address,capacity,items) in enumerate(blocks):
    out = bytearray()
    for ins in items:
        target = mapping[ins.address]
        b = bytearray(ins.bytes)
        if ins.group(CS_GRP_JUMP) or ins.group(CS_GRP_CALL):
            if len(ins.operands)==1 and ins.operands[0].type==X86_OP_IMM:
                dest=mapped(ins.operands[0].imm)
                if len(b)==2 and 0x70<=b[0]<=0x7f:
                    b=bytearray([15,b[0]+16])+struct.pack("<i",dest-target-6)
                elif b[0]==0xeb: b=bytearray([0xe9])+struct.pack("<i",dest-target-5)
                elif b[0] in (0xe8,0xe9): b=bytearray([b[0]])+struct.pack("<i",dest-target-5)
                elif len(b)==6 and b[0]==15 and 0x80<=b[1]<=0x8f:
                    b=b[:2]+struct.pack("<i",dest-target-6)
                else: raise ValueError((ins.mnemonic,ins.op_str))
        else:
            for operand in ins.operands:
                if operand.type==X86_OP_MEM and operand.mem.disp in mapping:
                    assert ins.disp_size==4
                    b[ins.disp_offset:ins.disp_offset+4]=struct.pack("<I",mapped(operand.mem.disp))
                if operand.type==X86_OP_IMM and operand.imm in mapping:
                    assert ins.imm_size==4
                    b[ins.imm_offset:ins.imm_offset+4]=struct.pack("<I",mapped(operand.imm))
        assert len(b)==encoded_size(ins)
        out+=b
    if k+1<len(blocks): out+=b"\xe9"+struct.pack("<i",blocks[k+1][0]-(address+len(out)+5))
    else: out+=b"\x0f\x0b"
    assert len(out)<=capacity
    result.append((address,bytes(out)))
result += data
if not args.write:
    assert result==helpers, "generated helper changed; audit before --write"
    print("Particle helper reproduced exactly in all existing owned spans")
else:
    rows = "\n".join("    {0x%x, %d, {%s}}," % (a,len(b),", ".join("0x%02x"%v for v in b)) for a,b in result)
    header = re.sub(r"(doa3_particle_helpers\[\] = \{).*?(\n\};)", lambda m:m[1]+"\n"+rows+m[2], header, count=1, flags=re.S)
    entries = {name:mapped(symbols[name]) for name in ("particle_step","particle_launch","particle_history")}
    target_for = {0xf766d:"particle_history",0xf7674:"particle_history",0xf767c:"particle_history",0xf7686:"particle_step",0xde0e9:"particle_launch"}
    def caller(m):
        address=int(m[1],16)
        if address not in target_for:return m[0]
        replacement=(entries[target_for[address]]-address-4)&0xffffffff
        return "{0x%x, %s, 0x%08x}"%(address,m[2],replacement)
    header = re.sub(r"\{\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+),\s*(0x[0-9a-f]+)\s*\}",caller,header)
    header_path.write_text(header)
    print("Updated existing reservations only; rerun compatibility, provenance, execution and gameplay checks")
