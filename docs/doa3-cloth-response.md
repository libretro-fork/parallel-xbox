# Verified Hitomi gi response

The USA high-rate patch adjusts only the two verified 43-node type-5 gi
attachments on Hitomi (character 14). The solver/dispatcher code is checked by
fingerprint before title support is accepted. Attachment roles are bone 6/mesh
12 and bone 12/mesh 27. Both immutable rest-pose anchor arrays must match their
fingerprints before any response write. No game asset bytes are included.

Each descriptor has five response coefficients. Native restores use the exact
original float bit patterns, including the original truncated representations.
90/120 values preserve the tested linear two-root response under fractional
steps. They are precomputed constants, with an independent Python numerical
oracle in the fixture. This is a response correction, not an exact resampling
of collision, random forcing, wind, or the full nonlinear solver.

## Ownership and restoration

Under BQL, before guest execution, inspect only the two reachable player-to-model bindings. The model bank comes
from player byte +3, independently of the player index; both character and
costume bytes must match its cached model identity. Only banks 0..3 are valid.
The binding/dispatcher instructions are fingerprinted before adoption. Follow
the selected bank's actor table.
Do not retain dynamic pointers or write an unlinked cached allocation. Exactly
two records, both expected attachment identities, known coherent coefficient
rows and non-overlapping descriptors/node buffers are required. Unknown
costumes, unknown coefficients and malformed owners are left unchanged.

One external DSP ownership guard covers the complete plan/apply operation;
every RAM borrow notifies the existing ownership coordinator.
All descriptor reads follow ordinary RAM page-by-page, including anchor hash
chunks crossing page boundaries. MMIO, ROM and device RAM are refused. Preflight
all writes before changing any coefficient; reject a coefficient span crossing
a guest page. Physical aliases are deduplicated and partial aliases refused.
At most four 20-byte spans are dirtied. No allocation, persistent host pointer,
new queue, thread or migration field is introduced.

Steady-state scans read at most 284 bytes when both actors have candidate gi
owners. Long geometry arrays are hashed only when a response change is needed.
The supported-title scan continues in OFF mode: a cached high-rate garment
restores its original response when it becomes reachable again. Costume swaps
never cause writes through stale pointers. An owner first created during guest
execution is inspected at the next frontend boundary. Unlinked allocations
remain untouched until linked again. Old readers do not implement this cleanup;
restoring a high-rate state requires the updated core for OFF normalization.

## Validation and limits

The public fixture extracts the production planner, RAM-only reader and apply
wrapper. It exercises rate transitions, native restoration, shared virtual and
physical owners, write-map failure without partial updates, unreadable geometry,
unknown tuples, delayed relinking and cross-page RAM/MMIO refusal. Its ordinary
positive ownership cases substitute only immutable private-asset identity; the
actual hash implementation is retained and independently refusal-tested. The
optional private slot9 raw state exercises real code and geometry fingerprints
and exact 90/120/OFF restoration without redistributing asset bytes.

Fifteen injected faults must fail, including missing DSP ownership/notifications, wrong coefficient rounding, missing
OFF restoration, missing geometry identity, repeated steady geometry hashing,
missing title validation, missing page splitting, short write maps, cross-page coefficient writes and duplicate
shared-owner publication. Native sanitizer and ARM runs, plus whole-core slot9
replays, are recorded with the delivered validation evidence. Full cloth motion
is not claimed bit-identical to native, and renderer cold-play remains regressed.

The sealed whole-core slot9 cohort on the wave-corrected 385 base matched its
synthetic-response controls at all 180 OFF, 270 90-FPS and 360 120-FPS callbacks:
all 160 tracked cloth node words were exact, and complete water contour files
were byte-identical. These are deterministic response-equivalence controls;
they do not establish native-rate motion equivalence or a renderer performance
improvement. The in-process OFF control restores the native row at callback 154. Fresh
high-rate-to-OFF restores show the native row from the first observed callback;
same-rate restores retain the high-rate row. All 120 restored node observations
match the post-save trajectory; 119 align at the same stage counter and one
shows a sampling-epoch lag, also observed in the water restore control.

The Snow14 audit exposed why model banks must not be inferred from player
indices: visible P2 Kasumi uses bank3, while bank1 retains a stale, uninitialized
costume. Its live 26-record strand table has ponytail records8/9/10 with the
same static parameters as the previously identified slot19 costume. This
identity check does not qualify moving Snow ponytail motion or Kasumi's
separate type5 clothing. The response patch remains limited to the verified
Hitomi gi geometry.

The model-bank binding fixture covers both players selecting each of the four
verified banks, exact high/OFF response restoration, and untouched retired
bank descriptors. Invalid bank bytes and mismatched cached character/costume
identities refuse the complete plan before stores. Private original-slot9 and
post-init Snow14 RAM pass the added binding source fingerprints; all575 single
byte changes across those six instruction spans are refused. Snow14 has no
matching Hitomi gi and produces no response writes at60/90/120.


## Whole type-5 native simulation clock

New immutable source/call ownership covers the full original type-5 solver
`42A90..42D16`. Its six-byte `JLE` at `42AF4` becomes one six-byte CS-prefixed
CALL. The retained gate preserves all GPRs, flags, stack and x87 state. The
original zero-node branch still goes to `42CDF`. At90 FPS the original nonlinear
integration runs on two of each three draw opportunities; at120 it runs on even
opportunities. Native60 and nonfractional modes take the original integration.
The original pause branch is before the hook and is unchanged. The original
matrix setup and `42CDF` mesh publication tail execute on every unpaused draw.
This provides native60 simulation, not90/120 simulation or interpolation.

The complete original recurrence includes all descriptor coefficients, spatial
wind/random-history sampling and native collision. It is not replaced with the
older linear two-root response approximation. Installation must follow a whole
native cleanup transaction; when the new caller is owned, the existing
model-bank/geometry-bound gi planner receives nativefps0. That restores existing
legacy high-rate gi coefficients and prevents applying both corrections. The
new owner writes code only, never descriptor/node/anchor data; existing gi RAM
mapping, alias and geometry controls remain unchanged.

All helper packets and their preceding16 bytes are verified, and mixed or
partially installed epochs refuse. Native caller with a complete retained
helper set remains recognized for suspended saved PCs. Helpers stay immutable
through OFF and later high-rate adoption. The completed-frame checkpoint
canonicalizes the hook only after validating this complete profile, so an
installation cannot silently invalidate future adoption checkpoints. Exact
installation is190 bytes and uses the existing bounded workspace.

The asset-free execution fixture exercises12,336 native/zero/rate/phase/GPR/
flags/x87/stack cases, including counter0 and32-bit boundary values. Wrong90-rate
and wrong-counter mutants must fail. Optional private RAM checks cover the full
solver/helper source guards, OFF/rate transitions, retained/native callers,
corruptions and real gi coefficient restoration. A private repeated-original-
solver study covers all22 live type-5 records in the eight December3 saves
(32/33/34/35/37/38/40/42), including32/40/42/60/109-node records. Across44 record/
rate cases, controlled moving anchors and pause/unpause, all64 bytes of every
node match the original native recurrence after every draw. Every native game
callee and the original mesh publisher execute; no physics stub is used. This
is source/CPU evidence, not whole-core visual or frame-time qualification.


### Consumed caller cadence guards

The type5 source profile also pins the complete consumed bodies of the alternate
paused pass (`47B30..47BB1`), the temporary paused redraw (`48020..48077`), and the
one-yield model task (`48140..4815A`). The latter calls the ordinary two-player
model update once per world-task dispatch. These bind the integration hook to
the same world-loop cadence as the already-guarded SDK Present counter. They
include both pause restoration branches and end at consumed return/jump
instructions, leaving adjacent RET/NOP allocation padding outside the guard.

All nine supplied private RAM inputs match these bytes, as do the current
owned profiles. No new canonicalization, helper, guest instruction, data write,
index capacity or cadence policy is introduced. Every byte in these caller
spans is independently mutation/refusal-tested alongside the original solver.
The phase2 slot38 observations advance the Present counter once per four
frontend callbacks and cover all required90/120 counter residues; this is a
cadence/source determination, not a physical cloth interpolation claim.
