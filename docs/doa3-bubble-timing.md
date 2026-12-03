# DOATEC tank bubble timing

This USA recipe covers the six ten-record bubble emitters at 890BEC + group*0x1A4, record stride 0x28. It is separate from the extra tank character and the 195-quad floor mist. Suppressing only point draw CALL 115262, while preserving vertex filling and render state, changed 74/120 matched OFF images in December 3 state33, at most 30 pixels above 8 levels. The changed white bubble cluster is at the far-left tank edge. All sampled non-target CPU fields matched; this identifies those small sprites, not the floor mist or other effects. The observer did not include new per-row target opcodes or RNG state.

## Exact native recurrence

Original 114F0D attempts a birth for each emitter, then advances all live particles once per draw. Birth 114EA1 selects a free record and uses an authored 120 + RNG%120 lifetime. XYZ adds velocity; velocity adds acceleration; every fourth lifetime invokes the original randomized acceleration controller 114DFC. Gating only movement would leave accelerated births, randomness, sprite phases and expiry, so the complete native recurrence runs together.

A single five-byte MOV at 114F18 becomes a retained CALL. The hook runs after the original frame and saved-register setup and before any bubble RNG or record mutation. On a native opportunity it restores the original MOV EDI,890BE0 and resumes at 114F1D. A held opportunity enters the original balanced epilogue 114FC9. The original 114FCE point renderer remains on every draw; bubble physics remains native 60 Hz samples without interpolation.

## Shared immutable owner and lifecycle

The adapter explicitly calls the complete retained debris_phase owner at 0xC8E59. That function does not test the debris break mode 892C4E. It checks the current kind 35 resource bank, ordinary phase 1, recording modes 0/1, pause/auxiliary state, owned FPS/timestep and verified SDK Present owner. Intact-lab break mode 0 is exercised in the CPU tests. Unsupported and native/OFF tuples execute the original recurrence.

The bubble profile accepts wholly native source before dependency installation. Preparing remains false until the complete debris body is retained, allowing that independent owner to install first. An installed bubble body with a missing or partial debris callee refuses. A retained complete callee remains accepted when its own original caller has been restored. No mutable phase, host per-frame data writes or counter conversion is introduced.

The 89-byte adapter consists of 11 RET-padding packets totaling 84 bytes plus its five-byte caller. It uses no new data allocation or larger adoption workspace. A CMOV chooses a retained native/held tail by replacing only the helper's own saved return; POPAD/POPFD and RET preserve GPRs, flags and x87 state. Source boundaries and the original 114F1D resume PC remain intact. The original whole frame and both tail routes are exercised with a source-restored caller and retained PC.

## Verification and limits

The source/profile test checks all-native acceptance, deferred dependency installation, every own-source/helper/predecessor mutation, failed reads, complete dependency-body mutations, missing callee, retained native callers and OFF. ASan/UBSan and ARM64 are used. The asset-free i386 fixture executes 18000 actual scattered opportunity/stack contexts through the real shared phase, including break mode 0.

With the tester's private original XBE and frozen 33 RAM, repeated execution compares all 2400 record bytes and the original LCG state at every native opportunity across OFF/90/120, six entry phases and 20 seconds. Both saved records and newly emptied pools are covered, so genuine birth selection, acceleration, randomized controller calls, lifetimes and recycling execute. The original LCG and float conversion are retained; only TLS lookup is redirected to private writable fixture storage. Original 114FCE vertex filling and point-draw publication execute every selected draw with graphics APIs isolated at their native argument-cleanup boundaries.

Mixed FPS/OFF continuation, the exact original paused caller window, and source restoration with a PC inside the retained helper pass. Existing already accelerated saves continue in their current native-unit state; prior progress is not rewound. These are owner-specific CPU results, not whole-game RNG equality, actual candidate image equivalence, a frontend save/reload round trip, physical scanout or performance qualification.

## Consumed RNG source boundaries

The RNG guard binds all five bytes of the integer entry at 159D10 (an unconditional tail jump to 18EE60) and all 22 bytes of the float wrapper at 159D20..159D35. The eleven intervening NOP bytes 159D15..159D1F cannot be reached by fallthrough from the integer entry: the target returns directly to its caller. The float entry begins after those bytes and returns at 159D35. The actual LCG body, TLS lookup and conversion constant remain separately pinned. No consumed instruction is omitted or canonicalized.

A conservative whole-XBE decoded-control scan found no call/jump target into the eleven bytes, and no raw32-bit absolute reference to any byte in that interval. The checked private USA XBE SHA256 is e523dd15d0765899a43a1824c023e0219d129e9a8b41e8213e4e645755d2bfa3; the retained audit is doa3-rng-padding-source-audit.json. Component tests mutate every consumed source byte and require refusal, while mutations of these unowned padding bytes remain accepted in native and owned epochs. Original-callee fixtures replace all eleven bytes with INT3 traps before their complete RNG executions, so an accidental entry/fallthrough fails the test.

A separate radial owner may use that unreachable padding only under its own complete helper/caller/predecessor profile. Releasing it from this RNG source hash does not validate unknown radial code: aggregate final-image validation must still accept that complete independent owner. Guest payloads, timing policy, data domains and installation byte ceilings are unchanged.
