# DSP WAIT/STOP compatibility

The retained C and native JIT engines now retire WAIT and STOP once, charge ten
cycles, advance PC normally and park before any younger instruction. Architectural
power state is separate from the MCPX C4 frame-complete/host halt flag.

WAIT wakes for a pending enabled architectural interrupt whose IPL is3 or at
least the SR mask, including equality. STOP requires external DSP reset. Source
frame ticks, C5 status changes and clearing the host halt flag do not wake either
state. Idle budgets are discarded, and run-until-halt exits power parking without
reporting a guest C4 completion. The scheduler can query dsp_is_parked separately.

## Donor and intentional differences

The semantic reference is xemu PR3047 at
1fb20c27f1d76f4d018fbacca98852e5b4d7d7a5 and its DSP dependency
aab3649fc452daf03da8b5e36fdc0c308d874101. The donor wrapper synthesizes a host halt
after a power park. This fork instead ends both engine run loops on power directly,
preserving the C4 distinction required by its frame service.

The pinned donor strands an IRQ queued before WAIT: retirement removes the
pending bit into entry pipeline stage5, then the dispatcher waits for a new pending
bit forever. The parent reproduced this through the pinned release C FFI
(work/donor-wait-edge.c). This adaptation deliberately differs: accepting entry
clears WAIT, and an accepted entry restored in WAIT can resume its pipeline. STOP
does not consume pending IRQs. Tests cover both before- and after-WAIT delivery.

The donor restores power as RUN independently of its saved host halt. This fork
makes an explicit compatibility choice: an optional version1 power subsection
preserves new parked saves and backend switches. The unchanged base-v1 stream
defaults power to RUN before loading, even over a live parked destination. Host
halt and interrupt entry fields remain independent. Invalid power bytes are
rejected. New parked saves require an updated core; ordinary/default save bytes
remain unchanged.

## Validation

- 196 focused cases on x86-64 and emulated AArch64: C/native JIT, GP/EP, interrupt
  masks, STOP reset, accepted entry, actual VMState/QEMUFile streams, legacy loads,
  backend switches and frame/C4 separation. Nine required faults reject at their
  exact expected checks. x86-64 passes ASan+UBSan; ARM64 passes UBSan.
- Existing native suite:13,613,281 instruction boundaries, zero interpreter calls.
  Cold/REP oracles now expect ten-cycle parking instead of the old no-op behavior;
  warm-cache tests explicitly distinguish parked iterations from IRQ-woken WAIT.
- Existing execution migration and GP timer suites pass, including192 real stream
  roundtrips,16 old-stream loads,16 firmware restores and unchanged baseline bytes.
- MinGW production APU/interpreter/JIT objects compile. The parent also built the
  whole Windows core and ran real GP WAIT/STOP ROMs on both engines: the candidate
  stays before the younger marker over24 callbacks while the published engines
  run past it. Four fresh-process cross-engine restores retain power bytes1/2,
  exact RAM and terminal audio (outputs/dsp-power-whole-restores.json).

A separate private frame-latch integration validates WAIT wake followed by a blind
pre-C4 C5 ACK preserving an owed start. It does not settle the independent first
START/bootstrap polling compatibility rule. This patch changes no frame-latch
policy, peripheral IRQ wiring, audio cadence or renderer behavior, and makes no
claim of complete DSP hardware clock/power fidelity.
