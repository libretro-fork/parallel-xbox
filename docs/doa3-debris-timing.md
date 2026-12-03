# DOATEC 88-piece debris timing

This USA recipe addresses the separate 42/22/24-record debris pools at 8853D0, 889108 and 8859B8, stride 0x24. It does not change the already corrected 1000-shard batch, the large floor geometry, or the other fracture pools. Hiding only original 111E5C changed 11/120 matched OFF images, at most 12 pixels above 8 levels, in the supplied December 3 state35. The positive owner is small distant debris; the large broken slabs remained. New controls hiding 1119DB and 111496 produced byte-identical images in all 120 frames, so those functions are not assigned ownership of the visible large slabs.

## Native recurrence and every-draw publication

Original 111D1B first requires break mode 892C4E==3. It advances every live record once per draw: XYZ plus velocity, both integer angles, X/Z damping, authored Y gravity and an integer lifetime. Newborn 111B44 initializes lifetime 3605; the source's native delay and terminal behavior are preserved. No timestep was applied in that original recurrence.

A single five-byte MOV at 111D3E becomes a retained CALL. The hook is after the original mode check, two saved registers and two live x87 constants. On advancing opportunities it executes the original MOV ESI,3600 and resumes the unchanged loop. On held opportunities it discards only its own return and jumps to 111E55, whose original two x87 pops and two register pops balance the same frame. The original 111E5C renderer remains called on every draw; physics samples remain native 60 Hz, without interpolation.

Admission uses the current resource-kind 35 bank, not the active fighting area: 892C74 must identify bank 47EB90/F590 and WORD 36AFF8[bank] must be 35. Ordinary phase 1, recording modes 0/1, unpaused/nonauxiliary state, the complete owned 90/120 FPS/timestep tuple and verified SDK Present owner are required. Other tuples take the original instructions. Native/OFF, original pause dispatch and other break modes remain unchanged. No mutable phase, velocity conversion or rewind of an already accelerated save is introduced.

The immutable installation is 590 bytes: 69 variable RET-padding packets totaling 585 bytes plus one five-byte hook. Complete native/owned profiles, every 16-byte predecessor, original initializer/update/renderer/reset/caller, bank loader and Present source are checked before planning. Mixed epochs refuse. The entire body remains retained through OFF and source-caller restoration for saved PCs. It is intended for serial coherent native installation within the existing 8191-byte aggregate workspace; no workspace increase is required.

## Verification

The asset-free i386 fixture executes 18000 actual scattered opportunity/stack/x87 contexts. With the tester's private original XBE and frozen 35 RAM, all 113 source/padding/predecessor spans match. The exact frozen admission tuple is retained while only Present phase changes to a held opportunity. Source, helper, predecessor, failed-read and mixed-profile controls pass 5459 cases under ASan/UBSan and ARM64.

Repeated execution compares all 3168 record bytes against the complete original native recurrence at every opportunity across OFF/90/120, six entry phases and 70 seconds. Both the supplied live records and a genuine call to 111B44 are covered, including delay, damping, gravity, angles and expiry. The birth fixture retains the original LCG and float conversion, replacing only its TLS lookup with private writable storage. The complete original renderer executes every selected draw with graphics API calls stubbed; this is CPU publication-path evidence, not physical GPU output.

Additional controls cover mixed FPS/OFF continuation in existing native units, the exact original paused caller window, non-break modes, original stage reset and native-caller restoration while a PC is inside the retained helper. No whole-game RNG equality, actual candidate rendered-image equivalence, frontend save/reload round trip, cold-play recovery or hardware performance is claimed by these component tests.

## Consumed RNG source boundaries

The RNG guard binds all five bytes of the integer entry at 159D10 (an unconditional tail jump to 18EE60) and all 22 bytes of the float wrapper at 159D20..159D35. The eleven intervening NOP bytes 159D15..159D1F cannot be reached by fallthrough from the integer entry: the target returns directly to its caller. The float entry begins after those bytes and returns at 159D35. The actual LCG body, TLS lookup and conversion constant remain separately pinned. No consumed instruction is omitted or canonicalized.

A conservative whole-XBE decoded-control scan found no call/jump target into the eleven bytes, and no raw32-bit absolute reference to any byte in that interval. The checked private USA XBE SHA256 is e523dd15d0765899a43a1824c023e0219d129e9a8b41e8213e4e645755d2bfa3; the retained audit is doa3-rng-padding-source-audit.json. Component tests mutate every consumed source byte and require refusal, while mutations of these unowned padding bytes remain accepted in native and owned epochs. Original-callee fixtures replace all eleven bytes with INT3 traps before their complete RNG executions, so an accidental entry/fallthrough fails the test.

A separate radial owner may use that unreachable padding only under its own complete helper/caller/predecessor profile. Releasing it from this RNG source hash does not validate unknown radial code: aggregate final-image validation must still accept that complete independent owner. Guest payloads, timing policy, data domains and installation byte ceilings are unchanged.
