#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Reassemble owned mode4 wrappers without retail executable bytes.

Classifier: exactly five camera array members and their owned mask bits.
Counter: EDX=elapsed+(sixth-native increment-1) before the unchanged INC.
Producer: store six times ECX and restore every input register.
Both wrappers preserve flags, stack and all x87 state.
"""
import json,re,struct
from pathlib import Path
root=Path(__file__).resolve().parents[2]
caves=[472145, 476225, 476561, 485825, 486017, 503425, 506161, 509793, 511873, 512449, 517009, 521649, 523009, 531857, 534385, 542145, 542961, 558449, 558753, 569777, 571425, 576097, 576449, 581057, 592849]
marker=caves.pop(0);ins=[];labels={}
def L(n):labels[n]=len(ins)
def O(h):ins.append(bytes.fromhex(h))
def B(h,n):ins.append((bytes.fromhex(h),n))
L('classify');O('2d c0 29 3c 00');B('0f82','false');O('31 d2');O('b9 c0 0c 00 00');O('f7 f1');O('85 d2');B('0f85','false');O('83 f8 04');B('0f87','false');O('0f a3 05'+struct.pack('<I',marker).hex());O('0f92c0');O('0fb6c0');O('c3')
L('false');O('31c0');O('c3')
L('counter');O('9c5051');O('89e8');B('e8','classify');O('85c0');B('0f84','original');O('8b9500080000');O('803d5cd52f005a');B('0f84','rate90');O('803d5cd52f0078');B('0f84','rate120');O('83c205');B('e9','counterret')
L('rate90');O('83c203');B('e9','counterret')
L('rate120');O('83c202');B('e9','counterret')
L('original');O('8b9500080000')
L('counterret');O('59589dc3')
L('producer');O('9c60');B('e8','classify');O('85c0');B('0f84','produceroriginal');O('8b44241c');O('8b4c2418');O('85c9');B('0f8f','positive');O('b901000000');L('positive');O('6bc906');O('8988fc070000');O('619dc3')
L('produceroriginal');O('619d');O('8988fc070000');O('c3')
def terminal(t):return isinstance(t,bytes)and t.endswith(b'\xc3') or isinstance(t,tuple)and t[0]==b'\xe9'
N=len(ins);best={N:(0,0,[])}
for i in range(N-1,-1,-1):
 options=[];size=0
 for j in range(i,N):
  t=ins[j];size+=len(t)if isinstance(t,bytes)else len(t[0])+4
  if size>15:break
  extra=0 if terminal(t)else 5
  if size+extra>15:continue
  cost,count,tail=best[j+1];options.append((extra+cost,1+count,[(list(range(i,j+1)),size)]+tail))
 best[i]=min(options,key=lambda x:x[:2])
groups=best[0][2];addresses={}
for g,(indices,size)in enumerate(groups):
 offset=0
 for i in indices:
  addresses[i]=caves[g]+offset;t=ins[i];offset+=len(t)if isinstance(t,bytes)else len(t[0])+4
labels={n:addresses[i]for n,i in labels.items()};helpers=[]
for g,(indices,size)in enumerate(groups):
 a=caves[g];buf=bytearray()
 for i in indices:
  t=ins[i]
  if isinstance(t,tuple):b,target=t;t=b+struct.pack('<i',labels[target]-addresses[i]-len(b)-4)
  buf+=t
 last=ins[indices[-1]]
 if g+1<len(groups) and not (isinstance(last,bytes)and last.endswith(b'\xc3') or isinstance(last,tuple)and last[0]==b'\xe9'):buf+=b'\xe9'+struct.pack('<i',caves[g+1]-a-len(buf)-5)
 assert len(buf)<=15;helpers.append((a,buf.hex()))
calls=[(a,(b'\x2e\xe8'+struct.pack('<i',labels[t]-a-6)).hex())for a,t in [(0x33a12,'counter'),(0x33eff,'counter'),(0x2484f,'producer')]]
report={'marker':marker,'entry':labels,'helpers':helpers,'calls':calls,'reserved_bytes':15*len(helpers)+4,'actual_plan_bound':max(sum(len(bytes.fromhex(h))for _,h in helpers)+18+4+8,18+4+5*8)}

h=(root / 'patches/doa3/xemu-doa3-mode4-code.h').read_text()
blocks=re.findall(r'\{(0x[0-9a-f]+), (\d+), \{([^}]+)\}\}',h.split('doa3_mode4_helpers[] = {')[1].split('\n};')[0])
actual=[(int(a,16),bytes(int(v,16)for v in data.split(',')).hex())for a,n,data in blocks]
assert actual==helpers,'Owned packet assembler differs from production'
assert int(re.search(r'DOA3_MODE4_MARKER UINT32_C\((0x[0-9a-f]+)\)',h)[1],16)==marker
assert int(re.search(r'DOA3_MODE4_BYTES (\d+)',h)[1])==report['actual_plan_bound']==305
assert int(re.search(r'DOA3_MODE4_RETAINED_BYTES (\d+)',h)[1])==18+4+5*8==62
for a,b in calls:
 assert ('0x%x'%a)in h and ', '.join('0x%02x'%v for v in bytes.fromhex(b))in h
print('PASS all24 mode4 packets, three CALL targets and exact byte ceiling reproduce')
