# DOA3 timing-domain adoption checkpoint

Status: frontend checkpoint wiring and isolated transaction/validator tests
are in progress. Combined runtime and retained wait-helper qualification are
still required before delivery. The frontend no longer invokes independent
per-frame code/data setters.

The candidate retail frame boundary is the main-loop call at 0xA0736, after
its game tasks and before Present. A pending domain change must retain its old
clock and data units until that boundary. Halted CPUs and sampled EIP exclusion
lists do not prove that preempted guest frames hold no old-unit values.

The host checkpoint uses an existing breakpoint-list slow path only while
armed. A caller-owned zero-initialized node has no allocation on re-arm. An exact
PC hit returns EXCP_INTERRUPT, preserving the guest exception/debugger path.
GDB breakpoints remain at the front of the list. BP_ANY deliberately excludes
the private host owner. Explicit removal or remove-all clears the host node's
flags without freeing its storage. The owner must cancel it across reset,
unload, title replacement and saved-state load.

The frame owner must validate the retail executable, page root, main-thread
contract and task boundary at the hit. It must replan and preflight all related
code/data changes before the first write, using no retained guest pointers or
plans across guest execution. New owner discovery can require adoption even
without an option change. Round-fiber countdown locals retain native units;
the existing guarded sleep planner remains their distinct owner.

Preserve the already scheduled old-domain vblank deadline, adopting the new
interval after it. Do not execute extra guest time or reset the grid to the
host's arbitrary observation time. A save while pending contains the coherent
old guest image; after load, reconstruct the request and discard pending host
pointers. No shader performance or physical display qualification follows from
these CPU checks.


The cadence subsection now writes version 2. Its fields are unchanged, but
frontend and guest grids can independently use OFF/native, 60, 90 or 120 while
adoption is pending. Version 1 retains its original validation constraint and
remains readable. An old version-1 extended reader rejects version 2 explicitly;
legacy streams without a cadence subsection retain byte-identical writes.
The real QEMUFile/VMState fixture covers all 16 grid combinations, phase
remainders, old-reader refusal and version-1 extended compatibility.


The frontend fixture executes its production cancellation, selection, probe,
adoption and cadence-publication helpers with controlled planner outcomes.
It covers wrong-PC/context hits, changing requests while pending, load
cancellation, newly linked owners, CLEAN native/special-speed policy, late
refusal and legacy-domain recovery. Negative controls reject observation-time
adoption and resetting the retained vblank deadline. The frame-clock fixture
checks each exact rational deadline, including its fractional remainder,
across all callback and guest-grid transitions.
## Production validator

`xemu_doa3_checkpoint_valid()` is read-only and requires BQL ownership. Its
public `XEMU_DOA3_CHECKPOINT_PC` is0xA0736. It verifies32-bit protected paging,
root0xF000, flat code, exact PC and the seven-byte retail call/back-edge seam.
A halted CPU, a nearby PC, an SDK Present call alone or a saved solver PC does
not qualify. It does not execute instructions, change clocks or retain a guest
pointer. Immutable code proof is cached only until reset/load/title invalidation;
the live main-fiber contract and retail checkpoint seam are checked every call.

The supported CRT calls0xA0740 at0x16518D. That routine initializes the game,
then calls the non-returning frame loop0xA06D0 at0xA0745. Thus at0xA0736 the
active stack contains returns0xA074A and0x165192. The loop completes all18
eligible script tasks through0x9E67B, then its frame-end work, before the
unconditional Present wrapper call. Scheduler completion sets taskindex
0x5E5C4C to-1 and leaves its ping-pong state0x5E5C50 in0/1.

The main-thread proof also uses the exact retail XDK fiber ABI. Initialization
0x9E606 calls ConvertThreadToFiber(0), whose0x16502E implementation returns
TLScontext+8 into0x5E5C48. SwitchToFiber0x164FEF reads FS:[4], the signed
TLSindex at0xB228C8, and TLSslot->context. It saves/restores context+4 as the
current fiber. The validator requires that current fiber equal both the global
main fiber and context+8. It verifies main-fiber data0, and its saved stackbase
against the current thread at FS:[0x28]+0x1C. Active ESP must lie below that
stackbase. Negative static TLS indices are legal: original saved-state evidence
has index-9. All additions, alignments and ordinary-RAM reads are bounded.
A different task stack, different thread TLS, damaged caller or different root
refuses adoption. This is not a generic kernel-stack unwinder.

Movie playback does not bypass this loop.9DF60 sets its active flag and returns;
9E1F0 performs one update and returns. Its81F31 caller returns at81F5C. The
CF48D/CF4B5 loop explicitly yields1 atCF4AD through9E562. The18-task dispatcher
therefore returns during playback, allowing0xA0736 at movie entry, playback and
exit. Character-select, battle and native title tasks use the same unconditional
frame-loop tail. Other SDK Present sites are initialization/buffer-finalization
and do not independently satisfy this validator.

Cached source proof first uses the existing native/owned canonical guards for
command/parser, camera, follow, shared blend, cloth, hair, reticle, crowd, gust,
Ice Cave water and ambient owners. It then verifies153 page-bounded fingerprint spans
covering the retail loop/CRT/fiber switch and completed writer bodies. Only exact
fields already accepted by their source owner are canonicalized in full-body
hashes. No original executable or asset payload is embedded. The read adapter
splits every request at guest pages and never dispatches DMA/MMIO reads.

The input parser/live-domain writer CFG contains no fiber-yield edge. Reticle
phase load/divide/store is call-free; RNG/TLS setup precedes phase loads.
Spring/Ice Cave water/cloth live math calls pure vector/constraint helpers and returns
before frame-end. Camera script/curve periods live in guarded RAM objects.
Known intro ESI, KO RAM and winner EBP countdowns intentionally retain native
units while their task sleeps are handled by a separate owner. Title and
unqualified script paths retain native cadence. No blanket conversion of
unknown fiber-stack words is authorized by this checkpoint.

The public fixture compiles the actual wrapper and page-bounded RAM reader,
checks PC/root/caller/TLS/fiber/identity/read/device/cache faults, and verifies
architectural CPU state is unchanged. The optional original-USA fixture rejects
306 immutable-provenance mutations and accepts supported native/high code
canonicalization. GCC, Clang nonrecovering ASan/UBSan and emulated ARM64 pass.
Physical checkpoint-hit coverage and the combined transaction remain separate
qualification gates; this validator alone does not make old per-frame writes safe.


An integrated private build at 9d12007cefba restored slot 25, adopted OFF,
then adopted a live 120 FPS request at the completed main-fiber checkpoint.
The observed global tuple remained native through callback 152 and became
120 at callback 153. A separate save at callback 152 contains cadence
subsection version 2 with frontend 120 and guest OFF/native 0. A fresh process
loads that mixed-grid save and completes adoption. All 1,940 sampled game
fields match uninterrupted execution at 79 common Present counters. This
qualifies that idle practice checkpoint and pending-load path, not every
scene, moving owner, renderer performance or physical display cadence.


Timing readiness is evaluated by the current transaction probe, not retained
from the once-per-second title poll. A genuine nonunit-speed scene may remain
native, but returning to an eligible normal tuple requests adoption immediately
at the next safe game boundary. Executable identity remains independently
validated; an unknown or refused tuple does not acquire high timing.
### Guest-owned battle waits

The three battle script calls at `79519`, `7170F` and `71CB2` retain their
five-byte CALL instruction and native return addresses. At an adopted high
rate they call an owned argument selector, which preserves all GPRs/EFLAGS
and tail-jumps to the original `9E562` yield entry. The selector only changes
its own argument from one render turn to two. The intro ESI, KO `4A04DC` and
winner EBP countdowns remain in their native units; no counter on a suspended
fiber stack is converted.

The selector requires the matching caller/phase, battle state, fractional
flag, exact 90/120 timestep and a positive native countdown in 1..300. At
120 it extends odd call-time Present phases; at 90 it extends phase two
modulo three. These are the call-time equivalents of the former post-Present
host decision. Counts one and two remain covered, so the last two sleeps do
not silently shorten before Get Ready/KO exits. Zero, unknown callers,
nonbattle states, unusual counts and native/special timestep tuples pass the
original argument through unchanged. Physical whole-phase timing and the
announcer tail still need the combined gameplay qualification; these source
checks alone do not claim perfect real-time scene duration.

`Doa3WaitPlan` is a pure, stack-local adoption plan. The aggregate must first
validate `doa3_wait_supported`, reserve every mapping/alias and then include
all proposed code/data intents in its single transaction. Helper padding is
immutable after installation and retained OFF, allowing a saved PC or return
inside an owned helper to finish. Only the original rel32 call operands are
restored. Every caller byte is canonicalized independently for shared source
fingerprints; unknown/mixed helper profiles are refused.

A native adoption may normalize a recognized suspended task's outstanding
sleep from two turns to one **at the verified completed-frame checkpoint**.
The saved argument two, a complete owned hook or the older coherent private
high-rate dash marker must establish its provenance. That one-time data
write is part of the aggregate transaction, never a per-frame host scheduler
write. `xemu_doa3_plan_round_wait` now reports eligibility with a zero legacy
delay output; the legacy FPS writer rejects every nonzero delay.

The public freestanding i386 execution test runs the actual 34 owned helper
blocks and three actual CALLs across 63,504 caller/rate/flag/state/phase/count/
Present/argument/timestep combinations, including counts zero, one and two.
It checks registers, flags, stack, original return PCs and resumption through
an owned yield-entry ABI stub. It does not redistribute or execute the
proprietary SDK body. Incorrect modulo phase, lost register restoration and
an exclusion of the final counts are independently rejected controls.
Portable C tests cover retained-helper OFF plans and suspended frame
recognition; the optional original-XBE test checks native/high/OFF source
ownership and 544 individual helper/RET byte corruptions.


### Instruction capacity follows the adopted guest grid

The fixed native instruction budget was insufficient for some original game
update jobs to finish before a 120 Hz guest vblank. The adopted 90 Hz guest
grid now receives 1.5 times native instruction capacity; 120 Hz receives twice
native capacity. This is derived from the **owned guest grid**, not the frontend
callback rate. Native title/movie/special-speed intervals retain the historical
native budget even while the frontend continues at 90/120 callbacks.

`icount_to_ns` retains the exact historical 1977/1000 conversion. Only a newly
executed instruction interval is charged at 659/500 ns (90) or 1977/2000 ns
(120). The accounting owner adds the difference from the fixed conversion to
the existing `qemu_icount_bias`, stores the new total count and publishes once
after both fields are coherent. Differences of floors at old/new total counts
retain fractional phase across arbitrary accounting chunks. A stopped,
fully accounted setter selects only the future policy and cannot jump time.
The inverse slice budget uses the matching ceiling conversion. Idle/device
intervals, guest TSC frequency, frontend deadlines and audio clocks do not change.

No VMState fields, versions or wire bytes are added. Existing count plus bias
reconstruct the same historical timestamp during device post-load regardless
of the current policy. Frame post-load restores the derived policy from its
saved guest grid before execution; legacy grid recovery similarly selects the
inferred owned domain before resuming. Fresh machine/reset paths choose native.

Production accounting tests cover phase/chunk equivalence, native bit identity,
mode switches without time jumps, inverse budgets, saved fixed-count/bias
restoration and snapshot publication. Lost historical compensation, a setter
that changes time and a native inverse budget at high rate are rejected controls.
Actual VMState stream tests also verify policy restoration from each independent
guest grid. Gameplay/render performance remains subject to physical qualification;
this CPU capacity change does not qualify the existing BAD cold-renderer baseline.
