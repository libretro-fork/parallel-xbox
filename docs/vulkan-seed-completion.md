# Delayed final Vulkan seed completions

## Observed publication gap, 2026-12-02

A private direct-QPC capture of `2e6d7531bed` separated actual native API
creation from SPIR-V emission and matched exact 2,360-byte module keys. The
cold cohort had 174 records; persistent-app inputs produced 298, including
124 worker emission events. Both had zero overflow or unfinished events. All
16 synchronous fragment misses were during boot/menus before Stage selection;
the captured controlled-then-idle fight had none. This is intrusive attribution,
not clean latency qualification, full active combat or evidence of recovery.

A separate validated active-combat episode reached eligibility at callback
3472, began attack input at 3640 and reduced the opponent's health from 240 to
200 at 3744. No traced operation overlapped callbacks 3472 through 7183,
including twelve callbacks longer than 33 milliseconds. Those active stalls
need attribution outside these creation scopes; menu results do not explain
them. Vendor-private driver cache remained uncontrolled in these captures.

All 16 persistent-input misses matched an emitted worker key. Fifteen worker
emits completed before the draw's failed ready take, but worker completion alone
does not prove publication/adoption. The final input array was released as soon
as its states were queued. `vk_seed_step` then returned before draining later
results, while the shader-object binding route bypassed the ordinary phase
query that normally drains. The LRU assigned the requested hash before
initialization, so that assignment is not the mismatch. Emission counts alone
cannot exclude pressure: worker memo hits also publish. The verified local seed
(`430ccd2ed65aa911ede70bd2bf97283c1ef38f6dad3d29ba3cb319e8acb85658`)
contains 67 states. Its original/canonical-sibling pairs can publish at most
134 states times three modules, or 402 records, below the 768 ready slots.
The 33-byte title tag has no matching embedded dictionary entry. This bound
covers that seed alone; unrelated submissions and prior occupancy were not
captured. The delayed-final service control independently reproduces the gap.

## Bounded word completion service

The exhausted-input branch continues accepting word completions. A shared
word-only helper retains each queue-owned `ShaderSource` in the existing ready
table and marks the state adopted before its exact-key take transfers that
reference to the final consumer. Render-owned outstanding-state count zero
returns without touching the queue. No new buffer, key/schema, shader text,
native-cache reserve, worker, wait or compilation call is introduced. Existing
native prewarm service remains in its original wrapper; late completion service
cannot invoke it again merely because no input array remains.

The existing SPSC source reference owns the immutable words through completion
publication, ready storage and exact-key adoption. The consumer transfers that
reference into its final owner; the final consumer releases it. Seed input-array
release does not release those independent source references. Queue eviction,
native owner retirement and teardown order keep their existing behavior.

## Executable controls

`python3 libretro/tests/test-seed-completion.py CHECKOUT [CC]` imports production
seed service, word drain, ready publication and exact owner-transfer functions.
Its actual SPSC transport passes native ASan/UBSan and emulated AArch64 UBSan:
eight delayed final batches, a split final state, 258 exact owners, colliding
digests, canceled/disabled worker and bounded idle. Six exact-marker faults
cover the parent gate, lost publication/state phase, premature source release,
unintended native prewarm and idle queue polling. Input submission is modeled;
existing real-queue drain, pre-module worker and seed-lifetime contracts retain
those separate checks. No GPU is loaded by these fixtures.

Set `SEED_COMPLETION_CFLAGS` and `SEED_COMPLETION_RUNNER` to select static
AArch64 UBSan under `qemu-aarch64`. Shader CI runs both native and architecture
contracts. Historical replay requires both introduced fixtures and runtime
implementation; relocated implementations, partial fixtures or deleted
introduced coverage cannot silently become a passing historical skip.

## Remaining gates

This can avoid repeated SPIR-V emission, not the dominant native creation.
Across the 16 persistent menu misses, nonoverlapping child intervals measured
333.1 microseconds of synchronous emission and 15,596.3 microseconds of native
shader creation. Enclosing and child intervals must never be added together.
An exact candidate comparison and shader CI against parent plus verified LKG
remain required. Correct classic fallback remains available. Enabled-renderer
performance remains FAILED and cold-first-play remains BAD/open.
