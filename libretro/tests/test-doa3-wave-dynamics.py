#!/usr/bin/env python3
"""Bound the experimental wave integrator's modal period and damping error."""
from pathlib import Path
import math
import re
import struct
text=(Path(__file__).parents[2] / 'patches/doa3/xemu-doa3-wave.h').read_text()
block=text.split('doa3_wave_coefficients[3][3] = {',1)[1].split('};',1)[0]
words=[int(x,16) for x in re.findall(r'0x[0-9a-f]+',block)]
assert len(words)==9
rows=[[struct.unpack('<f',struct.pack('<I',w))[0] for w in words[i:i+3]] for i in range(0,9,3)]
def mode(coeff,rate,eigen):
    b,c,a=coeff
    cosine=(1+b+a+c*eigen)/(2*math.sqrt(b))
    assert -1<cosine<1
    return rate*math.acos(cosine),-rate*math.log(math.sqrt(b))
maximum_period=maximum_damping=0
for sample in range(4097):
    eigen=-12*sample/4096
    native_frequency,native_damping=mode(rows[0],60,eigen)
    for index,rate in [(1,90),(2,120)]:
        frequency,damping=mode(rows[index],rate,eigen)
        period=abs(native_frequency/frequency-1)
        decay=abs(damping/native_damping-1)
        maximum_period=max(maximum_period,period)
        maximum_damping=max(maximum_damping,decay)
        assert period<0.0025,('period',rate,eigen,period)
        assert decay<0.0001,('damping',rate,eigen,decay)
        # Independent old-behavior negative control: a full native step on
        # every90/120 turn violates the same period limit by a wide margin.
        faulty,_=mode(rows[0],rate,eigen)
        assert abs(native_frequency/faulty-1)>0.3
print(f'PASS8194 wave modes: max period error={maximum_period:.8%}; damping error={maximum_damping:.8%};8194 fast-step controls rejected')
