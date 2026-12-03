# Strand physics timing

The original USA type-1 strand solver updates velocity, gravity, wind and
segment constraints once per draw. At higher rendering rates those steps
change the physical response. The patch schedules this solver on native
60 Hz ticks using the game's existing Present counter. Its original mesh
generation still runs on every draw and attaches the strands to the current
bone pose. This retains native physics timing with high-rate rendering.

The original paused branch and all general-purpose registers retain their
behavior. Seven immutable helper fragments occupy verified padding after
RET instructions. A six-byte call retains the original instruction boundary.
OFF restores the original conditional branch. Helper bodies stay installed
until the executable reloads so suspended return addresses remain valid.

The counter owner is the verified SDK device at 0x1c0800, with its counter at
offset 0x2b60. The producer, strand solver, render path and RET boundaries
are fingerprinted. Every write is reserved as writable ordinary RAM before
the first executable store. Ordinary code writes invalidate translated code.
Failure declines high-rate timing, and reset/load clears only the host cache.

Private instruction execution checks the exact helper bytes over 6,144
counter, rate and pause cases, retaining registers and stack layout. Runtime
probes in unchanged slot 19 confirm 180 strand updates over approximately
three seconds at both 90 and 120 FPS. The native control matches all sampled
original hair and player fields bit for bit. A separate length intervention
identifies records 8, 9 and 10 as Kasumi's visible ponytail.

These checks establish the sampled solver and costume. Moving-body and
lifecycle qualification continues with the combined core. They establish
neither whole-game physics equivalence nor shader cold-play recovery.

The public `python3 libretro/tests/test-doa3-hair-execution.py` check executes
all seven production helper blocks and the production CS CALL operand with
project-owned solver/draw endpoint stubs. It checks 6,144 combinations of
60/90/120 FPS, native flag, paused state and Present counter, including every
general register and the guest stack pointer. Three instruction/fixture
negative controls must fail. It needs a Linux i386 execution environment and
a compiler accepting `-m32`; it links no libc or game code. On other Linux
architectures, set `HAIR_EXEC_CC` to an i386 cross compiler and
`HAIR_EXEC_RUNNER=qemu-i386`. The existing C mapping/sanitizer and ARM64 tests
remain separate; this instruction test does not qualify whole-game physics.


A separate production-DLL comparison restored the untouched slot 19 against
an independently prepared solver-gate control on the parent core. At 120 FPS,
all 1,940 sampled game fields (including 202 strand fields) match exactly for
360 callback rows. At 90 FPS, all 202 strand fields match at 268 common Present
counters. The 90 FPS callbacks are not identical: one capture repeats two
Present values, so callback-index comparison is not an equivalence oracle.
These are intrusive restored-state diagnostics, not pacing measurements.
Moving-body and combined-core lifecycle qualification remains outstanding.
