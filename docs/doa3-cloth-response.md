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
