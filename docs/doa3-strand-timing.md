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

These checks establish the sampled solver and costume. The moving-body Snow14 sample below supplements this check; lifecycle
qualification continues with the combined core. They establish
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
Broader costume and combined-core lifecycle qualification remains outstanding.

## Moving Snow14 ponytail sample

The genuine Snow14 save renders P2 Kasumi through model bank3, loaded from
player byte+3 by the original renderer. Bank1 is a stale costume and is not an
oracle for this fighter. Live bank3 has26 strand records; ponytail records8,
9 and10 have identical static parameters to the identified slot19 costume.
The private observer checks player character/costume/bank, cached model
identity, strand topology/coefficients, node pointers and the complete source
binding path before binding and on every sample. Changed ownership refuses
the capture rather than following stale node pointers.

The original save naturally moves the body and ponytail anchor. In two-second
cohorts, native/90/120 have120/180/240 distinct sampled anchor matrices. Sampled
node states have120/121/120 distinct values, consistent with native solver
cadence while bone transforms advance every draw.

A separate private control on the exact same parent implements cadence with
a64-bit rational clock: multiply the counter by60, apply the90Hz phase offset,
divide by rate, and compare the remainder. Production uses modulo3/parity.
The control retains the original solver/mesh and is not a production byteclone.
Its emitted instructions pass12336 endpoint/register/stack cases against an
independent adjacent-rational-floor oracle, including32-bit counter boundaries;
wrong pause, phase and native-flag controls fail.

All172 observed fields, including the moving bone1 matrix, ponytail record
words, and first/last node words, match that reference exactly at all180 common
90Hz Presents and all240 common120Hz Presents. P2 position/action/controller
fields also match. Neither cohort needs initialization or draw-boundary
exclusions. This qualifies the sampled moving ponytail costume and cadence;
it does not establish exact whole-game physics, Kasumi's separate type5
clothing response, or load/reset/ownership lifecycle parity. These intrusive
captures are not a performance or physical-scanout measurement.

## Strand code ownership across transitions

The complete executable owner accepts three forms: original conditional branch
with all original padding, original branch with all retained helper bodies
(after OFF), or the owned call with all helper bodies. Mixed helper sets and a
call targeting original padding are refused. No helper bytes change on OFF,
so suspended helper PCs and return addresses remain valid. Load/reset clears
the host validation keys and any pending checkpoint; a fresh complete owner
must validate before adoption. The original model dispatcher binds each draw's
live model bank; the cadence helpers retain no actor or node pointer.

The public asset-free test-doa3-hair-profile.py covers all256 helper/caller
combinations plus corruption and read refusal, with read-only checks432cases
in total. Missing mixed-profile and dangling-call checks fail independent
negative controls. Original Snow14 and whole-core OFF/90/120 RAM also pass the
actual source and owner guards. Changing a diagnostic observer's bound costume
or node pointer is an expected observer refusal, not evidence that production
failed to follow a legitimate new owner. The sampled OFF/save/load transition below supplements this source check.

The actual Snow14 transition cohort requests OFF at callback152 and observes
the native60Hz tuple at callback154. A save taken after adoption is restored
fresh with OFF selected. All172 fields match exactly at all120 common Presents
51279..51398 between the continuing and restored trajectories, without an
initialization or sampling exclusion. Every observed row is valid and the
restored trajectory remains60Hz. Both saved RAM images contain the original
six-byte conditional branch and all seven retained production helper bodies,
byte for byte; the complete source/profile guard accepts both images.
This establishes the sampled120-to-OFF/save-to-OFF continuation, not every
load/reset or costume-change path. Changed owner identities remain expected
diagnostic refusals, distinct from production's model-bank following.
