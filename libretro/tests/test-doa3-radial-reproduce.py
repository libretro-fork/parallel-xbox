#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Rebuild the readable assembly and verify every relocated packet byte.

Uses GNU ELF binutils; no game assets or disassembler Python dependency.
Layout addresses are immutable reservations verified separately against XBE.
"""
import json,os,re,shlex,struct,subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[2]
layout=json.loads((root/'libretro/patches/doa3-radial-layout.json').read_text())
mapping={int(a,0):int(b,0)for a,b in layout['instruction_mapping'].items()}
h=(root / 'patches/doa3/xemu-doa3-radial-code.h').read_text();packets={}
for a,n,b in re.findall(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',h.split('doa3_radial_helpers[] = {')[1].split('};')[0]):
 a=int(a,16);b=bytes(int(v,16)for v in b.split(','));assert len(b)==int(n)
 for i,v in enumerate(b):assert a+i not in packets;packets[a+i]=v
covered=set()
def check(a,b):
 for i,v in enumerate(b):assert packets.get(a+i)==v,(hex(a+i),packets.get(a+i),v);covered.add(a+i)
def target(a):return mapping.get(a,a)
with tempfile.TemporaryDirectory()as d:
 d=Path(d);o=d/'code.o';e=d/'code.elf'
 subprocess.run(shlex.split(os.environ.get('AS','as'))+['--32',str(root/'libretro/patches/doa3-radial-guest.S'),'-o',str(o)],check=True)
 subprocess.run(shlex.split(os.environ.get('LD','ld'))+['-m','elf_i386','-Ttext',hex(layout['original_base']),'--section-start=.rodata='+hex(layout['rodata_base']),'-e','radial_curve',str(o),'-o',str(e)],check=True)
 elf=e.read_bytes();shoff=struct.unpack_from('<I',elf,32)[0];shsize,shn,shstr=struct.unpack_from('<HHH',elf,46)
 sections=[struct.unpack_from('<10I',elf,shoff+i*shsize)for i in range(shn)];strings=elf[sections[shstr][4]:sections[shstr][4]+sections[shstr][5]]
 names={strings[s[0]:strings.index(0,s[0])].decode():s for s in sections}
 text=names['.text'];start,end=text[3],text[3]+text[5]
 ro=names['.rodata'];rbase=ro[3];rdata=elf[ro[4]:ro[4]+ro[5]]
 for i,v in enumerate(rdata):check(mapping[rbase+i],bytes([v]))
 dump=subprocess.check_output(shlex.split(os.environ.get('OBJDUMP','objdump'))+['-d','-w','-M','intel',str(e)],text=True)
 rows=[]
 for line in dump.splitlines():
  m=re.match(r'\s*([0-9a-f]+):\s+((?:[0-9a-f]{2}\s+)+)\s*(\S+)',line)
  if m:
   a=int(m[1],16)
   if start<=a<end:rows.append((a,bytes.fromhex(m[2]),m[3]))
 assert sum(len(b)for a,b,mn in rows)==text[5]
 for a,b,mn in rows:
  if a not in mapping:continue # Unreachable assembler padding is not installed.
  dest=mapping[a];n=len(b);out=bytearray(b)
  if b[0]in(0xe8,0xe9):out=b[:1]+struct.pack('<i',target(a+n+struct.unpack('<i',b[1:])[0])-dest-5)
  elif b[0]==0xeb:out=b'\xe9'+struct.pack('<i',target(a+n+struct.unpack('<b',b[1:])[0])-dest-5)
  elif len(b)==2 and 0x70<=b[0]<=0x7f:out=bytes([0x0f,b[0]+16])+struct.pack('<i',target(a+2+struct.unpack('<b',b[1:])[0])-dest-6)
  elif len(b)==6 and b[0]==0x0f and 0x80<=b[1]<=0x8f:out=b[:2]+struct.pack('<i',target(a+6+struct.unpack('<i',b[2:])[0])-dest-6)
  else:
   for k in range(len(b)-3):
    value=struct.unpack_from('<I',b,k)[0]
    if value in mapping:struct.pack_into('<I',out,k,mapping[value])
  check(dest,out)
  if mn not in ('ret','jmp','ud2') and mapping.get(a+n)!=dest+len(out):
   assert a+n in mapping;check(dest+len(out),b'\xe9'+struct.pack('<i',mapping[a+n]-dest-len(out)-5))
 assert covered==set(packets),('unverified packet bytes',len(set(packets)-covered))
print('PASS: every installed radial instruction, continuation jump and constant reproduces from assembly')
