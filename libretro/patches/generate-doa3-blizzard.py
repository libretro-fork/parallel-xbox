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
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
header_path = root / "patches/doa3/xemu-doa3-blizzard-code.h"
header = header_path.read_text()
helpers = []
for m in re.finditer(r"\{\s*(0x[0-9a-f]+),\s*(\d+),\s*\{([^}]+)\}\s*\}", header):
    data = bytes(int(v.strip(),16) for v in m[3].split(",") if v.strip())
    assert len(data) == int(m[2])
    helpers.append((int(m[1],16), data))
assert len(helpers) > 40
assert sum(len(b) for _,b in helpers)+18 == int(re.search(r"DOA3_BLIZZARD_BYTES\s*=\s*(\d+)", (root / "patches/doa3/xemu-doa3-blizzard.h").read_text())[1])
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
prefix_match = re.search(r"doa3_blizzard_prefixes\[\]\[16\] = \{(.*?)\};", header, re.S)
assert prefix_match
prefixes=[bytes(int(v,16) for v in re.findall(r"0x[0-9a-f]+", row)) for row in re.findall(r"\{([^}]+)\}",prefix_match[1])]
assert len(prefixes)==len(helpers)
for (address,_),expected in zip(helpers,prefixes):assert original(address-16,16)==expected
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
    subprocess.run(shlex.split(args.cc) + ["-m32", "-Os", "-ffreestanding", "-fno-pic", "-fno-pie", "-fno-stack-protector", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables", "-fno-jump-tables", "-mno-sse", "-mfpmath=387", "-c", Path(__file__).with_name("doa3-blizzard-guest.c").as_posix(), "-o", obj.as_posix()], check=True)
    subprocess.run(shlex.split(args.ld) + ["-m", "elf_i386", "-Ttext", "0x30000000", "--section-start", ".rodata=0x02010000", "-e", "blizzard_x", obj.as_posix(), "-o", executable.as_posix()], check=True)
    elf = executable.read_bytes()
shoff = struct.unpack_from("<I",elf,32)[0]
shsize,shn,shstr = struct.unpack_from("<HHH",elf,46)
sh = [struct.unpack_from("<10I",elf,shoff+i*shsize) for i in range(shn)]
names = elf[sh[shstr][4]:sh[shstr][4]+sh[shstr][5]]
name = lambda o: names[o:names.index(0,o)].decode()
sections = {name(s[0]):s for s in sh}
text = sections[".text"]
base, rbase = text[3], 0
code, rdata = elf[text[4]:text[4]+text[5]], b""
assert ".rodata" not in sections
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
mapping = {805306368: 1592852, 805306369: 1592853, 805306374: 1595316, 805306376: 1595318, 805306379: 1595321, 805306381: 1602404, 805306383: 1602884, 805306385: 1670676, 805306391: 1768020, 805306394: 1773908, 805306396: 1792068, 805306398: 1792070, 805306402: 1809300, 805306405: 1809303, 805306406: 1809304, 805306408: 1050213, 805306411: 1071381, 805306413: 1077397, 805306415: 1077399, 805306419: 1082965, 805306422: 1082968, 805306425: 1088229, 805306427: 1090133, 805306429: 1092293, 805306434: 1092298, 805306436: 1092677, 805306441: 1092682, 805306443: 1094965, 805306448: 1094970, 805306449: 1094971, 805306450: 1095349, 805306451: 1095350, 805306452: 1095351, 805306456: 1096997, 805306458: 1098229, 805306460: 1144901, 805306465: 1144949, 805306470: 1144997, 805306472: 1145045, 805306476: 1148981, 805306478: 1149125, 805306482: 1155397, 805306487: 1170341, 805306491: 1171557, 805306496: 1174613, 805306500: 1174617, 805306502: 1175749, 805306504: 1194981, 805306510: 1196229, 805306512: 1196277, 805306515: 1196373, 805306517: 1197797, 805306520: 1198101, 805306522: 1207317, 805306526: 1213589, 805306530: 1219477, 805306533: 1219480, 805306535: 1261061, 805306541: 1265125, 805306547: 1272229, 805306552: 1274213, 805306554: 1278245, 805306556: 1278247, 805306558: 1285989, 805306560: 1285991, 805306562: 1292613, 805306566: 1292617, 805306568: 1327941, 805306569: 1327942, 805306570: 1327943, 805306574: 1327947, 805306577: 1328053, 805306582: 1392661, 805306584: 1392663, 805306591: 1393029, 805306596: 1399013, 805306598: 1399015, 805306605: 1408933, 805306610: 1409989, 805306612: 1409991}
blocks=[];data=[]
for (address,_),capacity in zip(helpers,capacities):
    items=[i for i in instructions if i.address in mapping and address<=mapping[i.address]<address+capacity]
    assert items
    blocks.append((address,capacity,items))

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
    if items[-1].mnemonic not in ("ret","jmp","ud2"):
        assert k+1<len(blocks)
        out+=b"\xe9"+struct.pack("<i",blocks[k+1][0]-(address+len(out)+5))
    assert len(out)<=capacity
    result.append((address,bytes(out)))
result += data
assert result == helpers, "helper changed: a new ownership/compatibility audit is required"
print("Blizzard helper reproduced exactly in all existing owned spans")
