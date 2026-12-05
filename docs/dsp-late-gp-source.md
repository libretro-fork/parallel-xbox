# Late GP work: source time, input banks and EP ring visibility

This investigation adds executable evidence without changing the scheduler.
The current model gives the GP 88875 clocks at each 32-sample source tick,
flips the GP input bank and fills it before GP service, then services the EP.
The EP receives START once per eight source ticks. Host shader/DSP compilation
duration does not consume guest source time or cause a wall-time cutoff here.

## Why the donor catch-up is not copied

Donor `3f6bf322aa1` describes a real encoder symptom: stale final GP slices in
the half-ring consumed by an EP kick. It added counted starts and a bounded
late-finish pass before VP input fill. Counted starts and continuation are
already present. The donor also has host-wall/budget reasons to end service
before firmware completion. Its latest `d8afb73db3a` flips the input bank in
`mcpx_apu_dsp_frame_begin`, before its later catch-up pass, despite the old
comment saying that pass retains the previous bank. Bank identity and late
completion therefore cannot be inferred from that comment alone.

The fork already offers a full source-time allowance without the donor's
host-wall cutoff. Earlier sixteen-pass GP sine failures were traced to doubled
ALU/NOP clock charges, not proof that extra source time was required. The
published clock corrections make that unchanged sixteen-pass firmware fit in
74956 clocks; twenty passes still need 93688. A workload genuinely exceeding
the source interval must not be made timely by silently granting additional
clocks, delaying an EP source kick or retaining VP input without hardware
qualification of those event semantics.

## Actual GP-to-EP executable

`test-dsp-late-gp-source.py` extracts the production `dsp_run_gp` and
`dsp_run_ep` stage functions and links both real engines, peripheral callbacks,
DMA converters and QEMUFile/VMState. Only the surrounding device/monitor shell
and scatter-gather memory transport are replaced: the two cores share a bounded
RAM ring through synchronous production DMA callbacks. This is a sequential
stage test, not a worker-thread or physical hardware qualification.

The generated GP firmware polls/ACKs START, reads a unique input-bank tag,
performs a bounded NOP workload, reads the remaining slice samples, writes its
32-word slice through real circular scratch DMA and completes through C4.
A real EP program polls/ACKs its kick, loads the previous eight-slice half-ring
through DMA, emits the exact block through a FIFO node and completes through C4.
The fixture compares the FIFO payload to the ring at the EP's actual read and
tracks which GP completion last wrote each ring slot. The two DMA directions,
complete descriptor chains and the selected-bank aliases are not mocked.

At 32 source ticks, all four GP/EP engine combinations agree:

| Workload | GP slices | EP blocks | Mixed-tick input slices | Stale EP slices | GP retired clocks |
| --- | ---: | ---: | ---: | ---: | ---: |
| 16 groups of 4095 NOPs | 32 | 4 | 0 | 0 | 2108218 |
| 24 groups of 4095 NOPs | 28 | 4 | 28 | 3 | 2844000 |

These workload labels describe the generated NOP program, not the historical
sine ROM's MAC passes. The overloaded case consumes exactly 32*88875 clocks
including any retained negative instruction debt. Its stale data is observable
in a real EP read; it is not inferred solely from an input-bank change or an
unhalted flag. The normal case asserts each word's exact source tag and remains
unmixed and complete. Eight fresh switched-engine GP/EP continuations saved
at tick 13 retain the same ring bytes, FIFO bytes, counts and subsequent
source-time conservation through tick 32. The fixture restores shared RAM and
FIFO storage separately alongside the two actual DSP streams, matching their
role as external guest memory rather than adding a DSP snapshot field.

Five negative controls must fail: doubled GP source credit, an early EP kick,
missing current VP input, and the old NOP clock in either engine. They prevent
a superficially clean ring from being credited to fabricated source time or
an incorrect producer/consumer cadence.

## Instruction deadlines at the input-bank boundary

The 22-pass workload uses 21 groups of 4095 NOPs and a final group of
2560. A GP sample read then falls close enough to an input-bank change
to distinguish instruction retirement from block retirement. The original
JIT and interpreter retired the same 2,844,000 clocks but differed on 66
of 4096 FIFO bytes. The interpreter saw 31 mixed-tick slices and the JIT
saw 27.

For a straight-line block, translation records the number of cycles before
its final instruction starts. Every entrance, including a direct chain from
a cached block, tests the remaining budget against that prefix. If the
final instruction cannot start within the current offer, dispatch retires
one instruction using the existing native single-instruction cache and
rechecks the resulting PC and budget. The last instruction that starts
within an offer may still finish across the boundary, as in the interpreter.
REP bodies retain their existing per-repeat accounting.

The regression compares the four GP/EP engine combinations against the
interpreter's complete FIFO output. It also checks the count of mixed-tick
slices, EP blocks, and the stream after restoring at tick 13 with switched
engines. Disabling the block-entry check is an injected failure.

## Qualification boundary

This records the current deterministic model and distinguishes a real overload
from the earlier clock-accounting bug. It does not establish how silicon
exposes input banks or ring data during an intentionally oversubscribed DSP
program. A hardware discriminator must stamp the GP ring and observe its EP
read around the same source tick, with timer-calibrated guest work crossing the
boundary; changing bank retention or service phase needs that evidence.
The test also does not qualify concurrent worker arbitration, frontend monitor
publication, decoded optical audio or title playback quality. Their existing
ownership paths are unchanged. No scheduler fix is claimed or introduced.
