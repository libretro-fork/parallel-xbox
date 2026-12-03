#!/usr/bin/env python3
"""Reproduce the retained winner wait in its fixed audited original RET/NOP spans.

Requires Capstone and a native GNU i386 assembler/linker/binutils. --xbe verifies
original ownership; source/data files from a game are never distributed.
"""
import argparse,sys,re,json,struct,tempfile,subprocess,os,shlex
from pathlib import Path
from capstone import *
from capstone.x86 import *
a=argparse.ArgumentParser();a.add_argument('--xbe',required=True,type=Path)
a.add_argument('--cc',default='gcc');a.add_argument('--ld',default='ld');a.add_argument('--objcopy',default='objcopy');a.add_argument('--nm',default='nm');args=a.parse_args()
R=Path(__file__).resolve().parents[2]
x=args.xbe.read_bytes();u=lambda o:struct.unpack_from('<I',x,o)[0];secs=[]
for j in range(u(0x11c)):
 h=u(0x120)-u(0x104)+j*56;secs.append((u(h+4),u(h+12),u(h+16)))
def xv(a,n):
 for va,raw,sz in secs:
  if va<=a and a+n<=va+sz:return x[raw+a-va:raw+a-va+n]
 raise ValueError(hex(a))
with tempfile.TemporaryDirectory(prefix='doa3-winner-') as td:
 td=Path(td);o=td/'guest.o';e=td/'guest.exe';b=td/'guest.bin'
 subprocess.run(shlex.split(args.cc)+['-m32','-c',str(Path(__file__).with_name('doa3-winner-wait-guest.S')),'-o',str(o)],check=True)
 subprocess.run(shlex.split(args.ld)+['-m','i386pe' if os.name=='nt' else 'elf_i386','-Ttext','0x30000000']+(['--image-base','0'] if os.name=='nt' else [])+['--entry','winner_wait','-o',str(e),str(o)],check=True)
 subprocess.run(shlex.split(args.objcopy)+['-O','binary','-j','.text',str(e),str(b)],check=True)
 symbols={q[2]:int(q[0],16) for line in subprocess.check_output(shlex.split(args.nm)+[str(e)],text=True).splitlines() if len(q:=line.split())==3}
 code=b.read_bytes()[:symbols['fallback']+7-symbols['winner_wait']]
md=Cs(CS_ARCH_X86,CS_MODE_32);md.detail=True;ins=list(md.disasm(code,0x30000000));assert sum(i.size for i in ins)==len(code)
def size(i):
 if len(i.bytes)==2 and 0x70<=i.bytes[0]<=0x7f:return 6
 if i.bytes[0]==0xeb:return 5
 return i.size
mp={805306368: 284321, 805306369: 284322, 805306370: 284323, 805306378: 284817, 805306384: 286625, 805306389: 296657, 805306395: 301137, 805306402: 302817, 805306408: 303377, 805306415: 318193, 805306421: 323473, 805306428: 326849, 805306434: 326855, 805306437: 350657, 805306442: 456609, 805306448: 633553, 805306455: 633560, 805306458: 643729, 805306460: 643735, 805306463: 649569, 805306469: 651425, 805306479: 652689, 805306485: 652785, 805306490: 652790, 805306492: 655057, 805306497: 655062, 805306499: 655064, 805306502: 673489, 805306508: 673495, 805306510: 683761, 805306520: 686865, 805306526: 688353, 805306533: 689025, 805306539: 689031, 805306540: 689032, 805306541: 689033, 805306543: 690801, 805306548: 690806, 805306552: 690810, 805306553: 697281, 805306554: 697282, 805306561: 699153, 805306564: 699156, 805306566: 759697, 805306569: 759700, 805306571: 759745, 805306578: 765649, 805306580: 767937, 805306587: 788337, 805306589: 788343, 805306593: 806129, 805306596: 806132, 805306598: 835057, 805306600: 835059, 805306602: 839777, 805306607: 839782, 805306609: 851153, 805306611: 852625, 805306618: 861297, 805306620: 861303, 805306622: 873489, 805306627: 873494, 805306631: 883041, 805306633: 883043, 805306635: 890017, 805306642: 890081, 805306644: 890087, 805306646: 904977, 805306651: 904982, 805306655: 910129, 805306657: 910131, 805306659: 910137, 805306660: 910138, 805306661: 922177, 805306663: 922179, 805306668: 929553, 805306672: 929557, 805306673: 929558, 805306674: 929559, 805306675: 929560, 805306676: 929561, 805306677: 929562, 805306678: 929563}
alloc=[(284321, 15), (284817, 11), (286625, 10), (296657, 11), (301137, 12), (302817, 11), (303377, 12), (318193, 11), (323473, 12), (326849, 14), (350657, 10), (456609, 11), (633553, 15), (643729, 14), (649569, 11), (651425, 15), (652689, 11), (652785, 12), (655057, 15), (673489, 11), (683761, 15), (686865, 11), (688353, 12), (689025, 15), (690801, 15), (697281, 13), (699153, 14), (759697, 14), (759745, 12), (765649, 11), (767937, 12), (788337, 15), (806129, 14), (835057, 13), (839777, 12), (851153, 11), (852625, 12), (861297, 13), (873489, 14), (883041, 13), (890017, 12), (890081, 13), (904977, 14), (910129, 15), (922177, 12), (929553, 15)]
blocks=[]
for a,n in alloc:
 items=[(i,mp[i.address]) for i in ins if i.address in mp and a<=mp[i.address]<a+n]
 assert items;blocks.append((a,n,items))
out=[]
for k,(a,n,items) in enumerate(blocks):
 b=bytearray()
 for i,p in items:
  v=bytearray(i.bytes)
  if (i.group(CS_GRP_JUMP) or i.group(CS_GRP_CALL)) and i.operands[0].type==X86_OP_IMM:
   t=i.operands[0].imm;t=mp.get(t,t)
   if len(v)==2 and 0x70<=v[0]<=0x7f:v=bytearray([15,v[0]+16])+struct.pack('<i',t-p-6)
   elif v[0]==0xeb:v=bytearray([0xe9])+struct.pack('<i',t-p-5)
   elif v[0] in [0xe8,0xe9]:v=v[:1]+struct.pack('<i',t-p-5)
   elif len(v)==6 and v[0]==15:v=v[:2]+struct.pack('<i',t-p-6)
   else:raise ValueError(i.mnemonic)
  assert len(v)==size(i);b+=v
 if items[-1][0].mnemonic not in ['jmp','ret']:b+=b'\xe9'+struct.pack('<i',blocks[k+1][0]-(a+len(b)+5))
 assert len(b)==n;out.append((a,bytes(b)))
header=(R / 'patches/doa3/xemu-doa3-winner-code.h').read_text()
expected=[(int(m[1],16),bytes(int(v,16) for v in m[3].split(',') if v)) for m in re.finditer(r'\{(0x[0-9a-f]+),(\d+),\{([^}]+)\}\}',header)]
assert out==expected
actual_resumes={mp[i.address]+5 for i in ins if i.mnemonic=='call' and i.operands[0].imm==0x9e562}
declared_resumes={int(v,16) for v in re.findall(r'DOA3_WINNER_RESUME[12]=(0x[0-9a-f]+)',header)}
assert actual_resumes==declared_resumes, 'saved CALL return must include any fragment tail JMP'

hashes=[int(v,16) for v in re.findall(r'UINT64_C\((0x[0-9a-f]+)\)',header)]
for j,(a,b) in enumerate(out):
 assert xv(a-1,1)==b'\xc3' and xv(a,len(b))==b'\x90'*len(b)
 h=14695981039346656037
 for v in xv(a-16,16):h=((h^v)*1099511628211)&((1<<64)-1)
 assert h==hashes[j]
assert sum(len(b) for _,b in out)+4==590
print('PASS reproduced315 logicalB,586 scatteredB/46retainedpackets, originalownershipandallprefixhashes')
