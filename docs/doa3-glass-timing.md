# DOA3 DOATEC glass-shard timing

This USA executable recipe covers the 1000-record pool at 0x897D88, stride 0x38, in DOATEC HK stage 0x35. It does not claim ownership of the large broken floor slabs or the separate 88-piece debris pool.

## Visible owner and source

The frozen December 3 slot 35 contains 1000 live records, with remaining lifetimes 438..442. The original source 110A20 applies position += velocity, authored gravity, integer rotation, floor bounce at Y=-63.5, RNG-based post-bounce settling, and lifetime decrement once per draw. Rendering 110BE4 batches these records separately. A private control suppressed only its final batched draw 110CBA, preserving all matrix/material setup and simulation. Exact OFF images changed 410/322/134 pixels at callbacks 62/92/122 (330/252/112 pixels differed by more than 8 levels), then became identical at 151. This identifies small visible shards; the large slabs remained. Hiding the separate 88-piece pool changed no pixels in those four selected frames. Across all 120 captured frames it caused tiny differences in 11 frames (at most 12 pixels above 8 levels), so that separate recurrence is not certified by this 1000-pool recipe.

## Native recurrence with high-rate publication

The retained wrapper replaces the single 6-byte FLD at 110A80. At 90 FPS it runs the original complete recurrence on two of every three verified Present opportunities; at 120 it runs one of every two. Every counter, position, velocity, angle, bounce flag and RNG operation keeps its original native units. The original batch renderer remains on every draw.

Physics positions are native 60 Hz samples. This is not interpolation or a claim that shard poses change every 120 Hz frame. The fix preserves the authored discrete collision and lifetime behavior rather than scaling penetration depth, bounce randomness or integer counters independently.

The frame 289 cinematic handler remains before the gate, so its one-time VY*=0.4 event cannot be lost on an intervening high-rate draw. On a held opportunity the helper loads the original floor operand and enters the original balanced epilogue. Native/OFF, pause, replay modes above 1, non-battle phases and unsupported tuples retain original execution. No new mutable phase/history or data conversion is introduced. Existing saved positions that already advanced too quickly are continued, not rewound.

All 82 immutable RET-padding packets (700 bytes), their full 16-byte predecessors, the native/owned six-/five-byte splices, full update/render/birth/reset source, paused caller, original RNG conversion/LCG, constants and Present producer are validated before planning. The complete711-byte owner participates in coherent native preparation and can share a transaction with other independent code epochs; bodies remain retained across OFF/load and source-caller restoration. It does not enlarge the ordinary adoption byte-index reservation.

## CPU qualification

`libretro/tests/test-doa3-glass.py` runs 18000 scattered i386 opportunity/epilogue controls without game resources. Optional `DOA3_XBE` and `DOA3_RAM` enable original-source checks and full-callee execution with independently frozen physical RAM (CR3 F000). The source/profile mutation suite passes 3981 controls under Linux ASan/UBSan and ARM64. Direct frozen 35 RAM checks matched all 128 source/padding/predecessor spans.

The full original recurrence matches all 56000 pool bytes and RNG state at every native opportunity across OFF/90/120, six entry phases and 14 seconds. This covers both the supplied live records and a genuine call to the original 110CDD newborn initializer, including birth delays, first/second floor contacts, settling, angles and lifetime expiry. The original batch publisher runs every high draw. Controls also execute the exact original paused caller window, the frame 289 event on a held draw, stage reset 1147B5 and subsequent FPS changes without field rebasing.

These are per-owner CPU/source results. Physical gameplay and lifecycle evidence belongs to aggregate qualification; this does not certify every stage effect, whole-game RNG parity, renderer cold-play recovery or physical scanout performance.

The actual frozen 35 tuple also uses recording mode 1. Its admission control retains every actual guard field and changes only the verified Present phase, confirming the held recurrence path is reached. Source 114D57 restores stage replay state only for mode 3; its complete body is bound. Admission remains limited to phase 1 and recording modes 0/1. Other transition/replay controller cadences are unchanged and unqualified by this owner.

## Shared lower-floor continuation

The lower 3C factory 1094B0 also calls the same 1000-record updater through 108DB0. Admission therefore derives the current shared palette bank from 892C74 (47EB90 or 47F590) and requires its loader resource-kind WORD 36AFF8[bank] to be 35. The kind 35 loader branch and constructor's bank calculation are fingerprinted. This remains valid when active area changes from upper 35 to lower 3C; it does not whitelist an unrelated active stage.

The lower-floor continuation also has a separate 180-native-tick fade/reset counter 892C7C. Its single MOV at 108DC8 is retained: on a held high-rate opportunity, a positive bounded counter is returned one higher so the original following decrement stores the same native value. Advancing opportunities retain the original decrement, zero crossing, reveal and 1147B5 pool reset. Zero, negative and out-of-bound counters stay original. CPU controls execute the full original lower continuation at OFF/90/120 across all six entry phases, comparing every pool byte, RNG, cinematic state and fade counter, including the final reset. Both banks and invalid owners are covered.

## Consumed RNG source boundaries

The RNG guard binds all five bytes of the integer entry at 159D10 (an unconditional tail jump to 18EE60) and all 22 bytes of the float wrapper at 159D20..159D35. The eleven intervening NOP bytes 159D15..159D1F cannot be reached by fallthrough from the integer entry: the target returns directly to its caller. The float entry begins after those bytes and returns at 159D35. The actual LCG body, TLS lookup and conversion constant remain separately pinned. No consumed instruction is omitted or canonicalized.

A conservative whole-XBE decoded-control scan found no call/jump target into the eleven bytes, and no raw32-bit absolute reference to any byte in that interval. The checked private USA XBE SHA256 is e523dd15d0765899a43a1824c023e0219d129e9a8b41e8213e4e645755d2bfa3; the retained audit is doa3-rng-padding-source-audit.json. Component tests mutate every consumed source byte and require refusal, while mutations of these unowned padding bytes remain accepted in native and owned epochs. Original-callee fixtures replace all eleven bytes with INT3 traps before their complete RNG executions, so an accidental entry/fallthrough fails the test.

A separate radial owner may use that unreachable padding only under its own complete helper/caller/predecessor profile. Releasing it from this RNG source hash does not validate unknown radial code: aggregate final-image validation must still accept that complete independent owner. Guest payloads, timing policy, data domains and installation byte ceilings are unchanged.
