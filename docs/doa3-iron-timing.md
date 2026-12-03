# DOA3 Iron Hell stage timing

This guarded USA executable recipe addresses the two pistons, their sound 4000 and camera-shake events, and the 51 authored light-fade channels in stage 0x3B (TAG : IRON HELL). It does not change the already dt-scaled beam/texture controller 129980, physical stage-hit detection, or unrelated randomized blink controllers.

## Source and clock ownership

The per-draw stage function 12C9F0 calls piston update/render 12A2A0 and 51-channel update 12A7F0. The piston counters 8EAFAC/8EAFB0 increment modulo 230, and each light clock 39CED8+i*44 increments modulo its four authored durations. Both originally advance once per draw. Frozen slot 32 corroborated this: at the same two-second observation the piston phase advanced 122, 181 and 240 steps at OFF, 90 and 120 respectively; the first light clock advanced by the same amounts modulo 540. Beam phases 39C644/39C648 already advance by 2FD558 and are untouched.

The retained code keeps all these counters in original native-frame units. Existing verified SDK Present counter 1C3360 selects one opportunity per two 120 draws or two opportunities per three 90 draws. The original source handles native counter wraps and all event comparisons. Sound phase 15 and shake phases 91/100 fire only on an advancing opportunity, so holding a native counter cannot retrigger them. No new mutable phase or history is allocated, and changing FPS requires no counter rebase.

Each piston renders the original 230-entry height table at current+fraction using linear interpolation. Light rendering 12C060 still executes its original piecewise fade/cosine calculations every draw, with the fractional native time added to its original FILD clock input. Fractions at 120 are 0 or 1/2; at 90 they are 2/3, 1/3, 0 for Present residues 0, 1, 2. The surrounding native draw, geometry and material code remains in place.

Runtime guards require battle phase 1, stage 3B, no auxiliary area, recording modes 0/1, the owned fractional FPS/dt tuple and expected SDK device owner. Other paths execute original instructions. Native/OFF and paused behavior stay original. Absolute clock phase at adoption is tied to the existing Present owner; no historical phase is fabricated.

## Retained code and adoption

The component has 165 immutable variable-size RET-padding packets (1354 bytes) and eight exact-boundary source splices (43 bytes). Its complete1397-byte epoch participates in coherent native preparation and can share a transaction with other independent code epochs; steady adoption needs no additional byte-index reservation. Complete source, all padding predecessors and each native/owned splice form are validated before planning. Mixed helper epochs refuse. Bodies remain retained when source callers are restored, to keep suspended helper returns valid.

The piston height wrapper consumes the following 7-byte FADD and unconditionally advances its saved return by 7, including after OFF restores the caller. The light renderer entry wrapper similarly consumes its following 3-byte FILD without changing that instruction boundary. Its loop wrapper replaces a complete 6-byte branch and preserves the original loop flags and exit stack.

## CPU qualification

`libretro/tests/test-doa3-iron.py` runs 18000 actual scattered i386 opportunity controls without game resources. With `DOA3_XBE` pointing to the tester's USA executable, it also runs source/profile/refusal mutations and original full-callee execution. Optional `DOA3_RAM` supplies an independently frozen 128 MiB physical RAM image (CR3 F000) for real stage data; game bytes are only placed in a temporary private fixture.

Original versus retained OFF piston state and all 51 clocks match bit-for-bit after 1000 draws. Repeated original-callee execution at OFF/90/120, six entry phases and 20 seconds covers the 230-step piston period, native light wraps, phase 15 sound calls, and 91/100 shake calls. Piston heights agree with independent LUT interpolation within 2e-5. The full original light renderer agrees within 2e-5 with an independent float-clock source intervention through 550 native phases, across all rate phases and 51 channels. Controls also cover non-owned tuples, pause, replay, counter zero, restored native callers and the retained height helper's consumed-instruction return.

These are CPU/source correctness results. Physical gameplay, audible cadence and image/lifecycle qualification must accompany aggregate integration. They do not establish renderer cold-play recovery or physical scanout performance.

## Admission correction and scope

The actual frozen 32 guard tuple has 47E727=1. The first private prototype incorrectly admitted only 0, so its physical replay fell back to the original per-draw clocks and is rejected as a timing fix. Source 12C440 restores/backtracks stage history only for mode 3; modes 0/1 bypass that path. The corrected owner admits 0/1 and binds that history-controller source. CPU fixture creation now imports every mapped RAM page, and an admission control preserves every actual guard byte while varying only the verified Present phase to a held opportunity. This would fail against the rejected prototype.

The full repeated recurrence controls now use the actual recording mode 1. Other modes and non-battle phases keep original execution; their controller cadence is not claimed fixed by this recipe. In particular KO/replay behavior must not be inferred from ordinary-phase native-opportunity parity.

## Current resource-bank binding

Admission follows the executing owner's bank rather than the active fighting area. The cached Iron world-stage pointer 8EC220 must equal the original 868860 object; its current bank byte 8688F4 must be 0/1 and the loader's WORD resource-kind marker 36AFF8[bank] must be 3B. The source bank binder DE340, loader marker store, factory row/trampolines and cached-pointer writer are fingerprinted. A private control changes active area to the other loaded stage while retaining the genuine current Iron resource owner; native opportunities remain admitted. Wrong cached pointers, bank values or resource kinds fall back unchanged.
