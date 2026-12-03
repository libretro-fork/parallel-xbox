# DOA3 DOATEC lab floor mist

The verified USA resource-kind 35 bank owns 195 descriptors at 0x8A5890, stride 0x24: XYZ floats at +0/+4/+8, stored velocities at +C/+10/+14, opacity at +18, sine phase u16 at +1C and contact/fade countdown s32 at +20. The current graphics pointer 892C74 must identify bank 0/1 (47EB90/F590), whose loader WORD 36AFF8[bank] is 35. Admission does not depend on the active fighting area. The source loader/constructor bank calculation, ordinary phase 1/modes 0/1 tuple, normal auxiliary/pause state and SDK Present owner are bound.

## Causal ownership

The December 3 slot 34 UV-scroll and 16-frame flipbook controls were negative: their original clock stayed constant under lab flag 479CD0=1, and all 120 GPU frames were identical. They are not labeled as this fog.

Suppressing only the 195-quad near/far draw CALLs 11568D and 1156DE removed the floor mist in 119/120 exact GPU captures. At callback 92, 602428 pixels changed by more than 8 levels across the lower screen (mean 39.71/255); fighters, lightning and background remained. Every common non-target CPU field matched across 120 rows. The incoming private control differs only at those two CALLs. Its observer did not expose per-row target opcodes, so this is not a per-callback code-byte claim.

## Narrow native recurrence

Original 1152E0 adds authored Z velocity, computes sine Y, advances phase by 0x160 and updates discrete contact-fade/opacity each draw. The retained 5-byte splice at 1152EB runs this complete 195-record recurrence at native 60 opportunities (one per two 120 draws; two per three 90). The unrelated 1139BA light/RNG update remains before the gate and executes every original draw.

Original 1156F5 first marks nearby fog countdowns 110, then emits unrelated foot dust and consumes RNG. The second 5-byte splice at 115705 skips only its 195-record marking loop on intervening draws and resumes at 11574A. The complete original dust/RNG remainder is retained, not gated with the mist.

Both original sorted near/far render batches remain every selected draw. Fog world poses are native 60 Hz samples; this is not interpolated 120 Hz simulation. No render is skipped, velocity domain changed or new mutable phase/history allocated. Existing saved descriptor values continue from their current native units; past accelerated progress is not rewound. Other phases/replay modes remain original and unqualified by this ordinary-phase recipe.

The 699-byte immutable owner consists of 83 variable RET-padding packets (689 bytes) and two 5-byte splices. Complete native/owned source forms, all 16-byte predecessor spans, both source slices and unchanged renderer/caller/constructor source are validated before planning. Its complete epoch participates in coherent native preparation and can share a transaction with other independent code epochs, retaining all bodies through OFF/load. The ordinary 8191-byte adoption workspace/index ceiling is unchanged.

## CPU qualification

`libretro/tests/test-doa3-fog.py` runs 18000 actual scattered i386 opportunity/stack/remainder controls without game resources. Optional `DOA3_XBE` and `DOA3_RAM` enable original USA source and independently frozen 128 MiB physical RAM (CR3 F000). The source/profile mutation suite passes 5461 controls under Linux ASan/UBSan and ARM64. All 127 original source/padding/predecessor spans match the actual frozen 34 input. An admission control preserves the actual guard tuple while varying only the verified Present phase.

All 7020 descriptor bytes match the original native recurrence at every opportunity across OFF/90/120, six entry phases and 30 seconds, including sine wrap, Z reset, opacity, 110-tick contact fade and renderer data. FPS/load continuation, invalid owners, source-restored retained returns and the exact native paused caller window are covered. Both original batch caller paths execute on every high draw in the CPU harness.

The unrelated light and dust/RNG sections are counted at their original entry/continuation boundaries in this isolated owner proof. The latter is not claimed to have been fully replayed in the CPU fixture. No global RNG-stream parity across all high-rate effects is claimed. Physical candidate gameplay/lifecycle evidence belongs to aggregate qualification; these checks do not certify cold-play recovery or physical scanout performance.


## Observed whole-core clock continuation

The same candidate-e core `72721e03711` (DLL SHA256 `e6fb012dc5c3641aad6c2cde01092e295ca8c64b2cec7f017b2f4208d517d007`) was observed from unchanged frozen state34 in `candidatee34-{off,90,120}-s1-a`. The eight-second captures contain480/720/960 frontend rows. All three started at phase28316 and made479 observed phase advances, ending at phase316 after the original16-bit wrap. The corresponding Present deltas were479/716/953, while the final guest rates were60/90/120. The update site's final opcode was original`BE` at OFF and owned`E8` at90/120.

This confirms the admitted high-rate core retained the native fog phase clock over the sampled interval; it does not certify every195-record value, rendered-image equivalence, a frontend save/reload round trip or physical display performance. Complete recurrence/renderer-data equivalence remains the separate CPU result above. The private read-only analysis is retained as `doa3-fog-native-summary.json`.
