# DOA3 native file completion

Fast I/O has a separate, bounded completion path for 35 source-table-qualified
fighter-sprite archive entries and two character-data BIN entries in the original
USA build. Sprites comprise 18 kind0 entries of 6 or 8 KiB and 17 kind1 entries
of 68 KiB. It requires 128 MiB System Memory,
the supported kernel owner already initialized, and the exact verified loading
worker and file-object state. It is not a general file-read replacement or a
resident HUD/texture cache. OFF and unsupported requests keep native behavior.

The original file open, read, kernel completion and guest buffers remain in
use. Once the full requested data has completed, the adapter can invoke the
original middle completion routine (`16BB00`) before the upper status getter
returns (`169BD4`). The guest routine performs its own metadata publication;
the host does not synthesize a read result or copy an asset payload. The upper
completion, object release and final loading yield still execute natively.
Get Ready, winner, voices, animation and scene cadence are outside this scope.

Admission checks the exact source-table row, size/offset, caller and worker,
non-streaming terminal state, completed byte counts, absent progress callback,
other file owners, source fingerprints and current canonical RAM mappings.
The call, return and temporary stack restoration each use fresh ownership and
alias checks. Only numeric receipts survive guest execution. Debug/exception
contexts and unsupported state fall back before entry; a damaged owned
continuation fails closed. An entry refusal before the first callee instruction
can restore the original caller without executing the completion routine.
The original selector tables, live archive descriptor and character/kind/index
to output-pointer/destination binding are rechecked at the read boundary.
The profile set is closed; other entries do not become eligible by size alone.

Initial admission declines the x86 Resume Flag (RF). If RF alone appears at
the verified pre-entry boundary, the adapter revalidates the full entry proof,
restores its temporary stack and returns to the native caller without running
the callee. This is a conservative fallback, not permission to enter with RF.
After the native callee has run, the return path validates its postconditions
and preserves the live RF value rather than copying the old value backward.
Other control/debug guards remain enforced.

The temporary call blocks save/load until its native continuation is restored.
Both the frontend command gate and the lower save/load entry points refuse
while this call is pending, before serialization or restore mutation begins.
Reset, stop and restore abandonment invalidate the host token; a stale callback
cannot restore registers or stack bytes into a replacement continuation.
Current lazy-FPU ownership and pending interrupts are preserved. No new RAM
reservation, asset cache, persistent state schema or host completion signal is
introduced. This path is independent of the existing main-motion RAW/CHD
transport described in [motion loading ownership](doa3-ready-motion.md).

## Character-data completion

Only `kasumi.bin` (asset 292, 77,824 requested bytes) and `koryu.bin`
(asset 612, 75,776 requested bytes) are added. These are the game's original
sector-rounded reads, selected by category zero at `7E8C0` and caller `8062C`.
They use a separate binding contract from the sprite descriptors. At READ entry
the actual ESI, full ID, duplicate arguments and native bank pointer must match.
During the wait, `7E860` reuses the first twelve entry-stack bytes; later checks
use only the surviving caller, original arguments and bank word, together with
the live native handle/object receipt and fresh item/table bindings. The saved
request tuple does not authorize a call on the loading task's stack.

Before native entry and again on return, the adapter proves the current owned
allocation recipe, four native lower-memory PFN runs and the entire 96 KiB BIN
slice's canonical mappings and aliases. It reads no BIN payload to establish
this evidence and allocates no new asset storage. Only the missing tail map
segments are appended to the existing requested-range proof. The 128-segment
bound stays fixed; contexts that exceed it use the native path before entry.
The original `7DD40` in-place resource fixup and all later publication remain
native. The postcondition oracle admits only the two additional exact lengths.

An initial private attempt used an overly strict entry-stack recheck and
recorded zero new calls; it is fallback evidence, not an optimization positive.
The corrected RAW diagnostic recorded one native entry and successful return
for each BIN. A separate plain build passed a Direct next-opponent transition
and save, fresh Vulkan and OpenGL restores with zero RAM bytes differing, and
a requested-recompiler transition. An OFF diagnostic recorded zero BIN calls.
These are private restored-checkpoint functional checks, with diagnostic
health-fixture ancestry, not fresh-boot combat, full audio/video or timing
qualification. Positive CHD BIN coverage remains unqualified.

The added portable binder and owner suites retain all 35 sprite controls and
exercise corrupted frames, source/ID/bank bindings, native PFNs, all BIN mapping
pages, byte aliases, bounded-proof exhaustion, unchanged refusal outputs and
compiled omission mutants with GCC and Clang sanitizers. The owner composition
fixture names its existing kernel/recipe seams; a separate private saved-state
fixture also exercises the unmodified kernel and allocation helpers. CPU
contracts do not replace reference-hardware first-play qualification.

## Evidence and limits

The first production integration failed terminal context validation and is not
a passing result. After the RF correction, RAW loading transitions passed with
Direct x86 and the requested recompiler path, as did a fresh-process Direct
restore/resave.

The final plain release passed four functional cases: a Direct RAW next-opponent
transition, fresh-process restore/resave of that endpoint, a requested-recompiler
RAW next-opponent transition, and a native CHD-fixture transition. Every case
returned successfully with confirmed checkpoint load and endpoint save. No
health fixture was active in these four cases. Readback was enabled, so none
qualifies performance. CHD action targets were not traced: its result is smoke
coverage only, not a positive result for the expanded completion family.

A separate diagnostic overlay of the corrected Direct path observed two
dispatches: ID295 conservatively declined on RF and completed through its
native fallback; ID89 entered and returned from the original completion
routine. There were no terminal failures or ordinary rollback events. Both
original reads, submissions, closes and final yields remained present. These
diagnostic counts do not instrument the release build or establish latency.
The requested recompiler diagnostic also passed load/save and the transition,
but both dispatches declined on RF: zero native entries/returns and zero
terminal failures/ordinary rollbacks. This is native-fallback coverage, not a
positive native-call result for that CPU path.

For the expanded profile set, a RAW diagnostic transition observed four original
reads/submissions/closes/final yields and four dispatches. IDs89 and97 entered
and returned from the native routine; IDs295 and615 declined on RF. A separate
fresh-boot RAW run observed twelve original read/submission/close/yield groups,
with four dispatches: the new 6 KiB ID449 completed a native call, while IDs92,
154 and85 declined on RF. Neither run reported terminal failures or ordinary
rollbacks. The fresh run reached the next opponents' battle and saved its
endpoint with the private health fixture active: navigation/loading evidence
only. This does not constitute 35 live native-call positives.

A fresh-boot release run, without loading a checkpoint, reached the first Tag
fight and then the next opponents' battle and saved its endpoint. The private
easy-opponent health fixture was active, so this qualifies navigation/loading
functionality only, not native combat, accuracy or performance. An earlier
canceled navigation attempt that omitted the initial Start input is excluded.

The private native CHD fixture also loaded and saved, but contained neither target read:
that is smoke coverage, not positive CHD completion coverage. A cross-medium
checkpoint was rejected and is not counted as a pass. Broader natural-gameplay,
multi-transition and positive CHD target coverage remain open.

The five pure guard suites exercise object chains, terminal conditions,
memory/alias ownership, return validation and postconditions without game
assets. A sixth suite extracts the actual runtime adapter with explicit proof,
memory-transport and VM-exit seams; it is separate from native execution evidence.
A seventh suite checks all 35 table-derived profiles and their exact bindings
against asset-free reference metadata. Static profile qualification is separate
from the specific live actions and fallbacks above.
Loading latency, callback tails, cold-first-play recovery and FPS remain
unqualified. No broad loading or gameplay speedup is claimed.
