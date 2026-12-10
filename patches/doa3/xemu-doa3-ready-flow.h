/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_DOA3_READY_FLOW_H
#define XEMU_DOA3_READY_FLOW_H
#include <stdbool.h>
#include <stdint.h>
/* Exact original-USA producer/control-flow provenance, NOT a pixel-black
 * assertion or a standalone runtime admission. Caller must additionally
 * validate the live early74CEE/77C30 or late7E532/77EE9 loading/task frame,
 * current source and genuine native upper-motion allocation.
 * No GetReady/winner code is changed or bypassed. All original consumed
 * bytes are guarded; unrelated public RET/JMP-padding owners are excluded.
 * 77A30..77FE7: stop tasks5..14, queue/join loading, resume and phase0 tail.
 * 79C50..79CBD +79CC0..79CDB: phase dispatcher and its seven-entry table.
 * 79CE0..79D10: main dispatcher loop. 7E510..7E537: loading wait/yield.
 * 9E4D3..9E78B: task suspend/resume, yield and scheduler frame machinery.
 * 80200..80526: task17 loader dispatcher, including ORIGINAL CALL80203.
 * 80203 is a startup SOURCE guard, not a FastIO-owned write site.
 * 80527..80743: active sprite-group scan/read/postprocess/clear loop.
 * 80B50..80BC3 +80BD0..80C2C: exact group1 producer/wrapper, excluding padding.
 * 748D0..74D14: distinct early-loading74CEE wait, outer77C30 atSP+76.
 * Glass-owned748C8/8 lies before the consumed function.
 * 164FEF..16517C: native fiber context transport/creation support.
 * Exclusions:79CBE..BF alignment,79CDC..DF padding; radial77FE8/6,
 * hair7E538/8 and contact79D72/13 lie outside consumed spans. */
typedef bool (*Doa3ReadyFlowRead)(void*,uint32_t,void*,unsigned);
static const struct {uint32_t address,bytes;uint64_t hash;} doa3_ready_flow_spans[]={
 {0x77a30,128,UINT64_C(0x505c15636ada0fd8)},
 {0x77ab0,128,UINT64_C(0xd1d78328eeb81147)},
 {0x77b30,128,UINT64_C(0x4c83281895a5a0e4)},
 {0x77bb0,128,UINT64_C(0x22c7dbceeaf0b1d9)},
 {0x77c30,128,UINT64_C(0xe781a5ec6d0cc26d)},
 {0x77cb0,128,UINT64_C(0xb9ec5c52bc1b781c)},
 {0x77d30,128,UINT64_C(0x1103e5c2c69c8f4f)},
 {0x77db0,128,UINT64_C(0xf34d03d90f140b18)},
 {0x77e30,128,UINT64_C(0x7d0c9c5be31fb8ae)},
 {0x77eb0,128,UINT64_C(0xfaa99c57177fc1d2)},
 {0x77f30,128,UINT64_C(0x382f5c829b1a01b2)},
 {0x77fb0,56,UINT64_C(0x37c0cd3ff9d59e95)},
 {0x79c50,110,UINT64_C(0x9ddb463c7920a050)},
 {0x79cc0,28,UINT64_C(0x2a403b9f546032ac)},
 {0x79ce0,49,UINT64_C(0x59ebe324e3ce341f)},
 {0x7e510,40,UINT64_C(0xfc1fee93b1a3f6ee)},
 {0x9e4d3,128,UINT64_C(0x2a6b944061054130)},
 {0x9e553,128,UINT64_C(0xad796bf76417e54f)},
 {0x9e5d3,128,UINT64_C(0x901ca95a05723dac)},
 {0x9e653,128,UINT64_C(0x89f140633e67cb20)},
 {0x9e6d3,128,UINT64_C(0xdf0688a62d674e90)},
 {0x9e753,57,UINT64_C(0xb0ae73e4e864027a)},
 {0x164fef,128,UINT64_C(0xde627c92ad217a1c)},
 {0x16506f,128,UINT64_C(0xc22e959a9c145daa)},
 {0x1650ef,128,UINT64_C(0x5f2df435ec1c34ea)},
 {0x16516f,14,UINT64_C(0xaee48b5da6600479)},
 {0x80200,128,UINT64_C(0x01f4061d55d75080)},
 {0x80280,128,UINT64_C(0x7f026e3fea0767ea)},
 {0x80300,128,UINT64_C(0x924af213c4b5cc8f)},
 {0x80380,128,UINT64_C(0x97457082ea5959b8)},
 {0x80400,128,UINT64_C(0x7970f2a794f23984)},
 {0x80480,128,UINT64_C(0x1d94159c368a4f54)},
 {0x80500,39,UINT64_C(0x4b081f0dde1ed65c)},
 {0x80527,128,UINT64_C(0xe1cf3e93d0ec3df5)},
 {0x805a7,128,UINT64_C(0x5c0fe59a7ab44041)},
 {0x80627,128,UINT64_C(0x2445a840555b432b)},
 {0x806a7,128,UINT64_C(0x90be9f4ae00c915e)},
 {0x80727,29,UINT64_C(0xbc3ab7b580ed8983)},
 {0x80b50,116,UINT64_C(0xfd3153f1d5ffc872)},
 {0x80bd0,93,UINT64_C(0x22dce1cce29b1db0)},
 {0x748d0,128,UINT64_C(0x581bdfbaa2d3022f)},
 {0x74950,128,UINT64_C(0x626b6630d44ab2a0)},
 {0x749d0,128,UINT64_C(0x13df052e7f0a5855)},
 {0x74a50,128,UINT64_C(0x7264f756ae89ef1d)},
 {0x74ad0,128,UINT64_C(0xa51082f3ce7c2912)},
 {0x74b50,128,UINT64_C(0xeffd26f9dfe30351)},
 {0x74bd0,128,UINT64_C(0x83ab63893804aa8c)},
 {0x74c50,128,UINT64_C(0xf953f338f089476a)},
 {0x74cd0,69,UINT64_C(0xb0a0b9bd10d3ceef)},
};
static inline bool doa3_ready_flow_attest(Doa3ReadyFlowRead read,void*opaque)
{
 if(!read)return false;
 for(unsigned i=0;i<sizeof(doa3_ready_flow_spans)/sizeof(*doa3_ready_flow_spans);i++){
  uint8_t bytes[128]={0};uint64_t hash=UINT64_C(14695981039346656037);
  uint32_t a=doa3_ready_flow_spans[i].address;unsigned n=doa3_ready_flow_spans[i].bytes;
  if(!n||n>sizeof(bytes)||a>UINT32_MAX-(n-1)||!read(opaque,a,bytes,n))return false;
  for(unsigned j=0;j<n;j++)hash=(hash^bytes[j])*UINT64_C(1099511628211);
  if(hash!=doa3_ready_flow_spans[i].hash)return false;
 }
 return true;
}
#endif
