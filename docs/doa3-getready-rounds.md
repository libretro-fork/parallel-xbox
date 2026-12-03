# Later-round Get Ready camera ownership

The mode4 dispatcher selects `33840` through `39C34[4]`. Its selector-zero
update owns duration at camera `+7FC` and elapsed at `+800`. It does not read
the preceding mode3 script pointer at `+73C`. The complete mode4 update,
initializer and dispatch text were already pinned; the dispatcher table entry
is now pinned too.

Fresh admission uses battle state1, phase0, the selected active mode4 camera,
clear alternate/init flags, selector zero, and bounded duration/elapsed. It no
longer depends on an unrelated script address. Unsupported selector or flag
states retain native cadence. Existing sixth-tick producers, retained helpers,
save format and write budget are unchanged.

The private `slot12-roundlife-38-120-01` trace exposes the missed owner. Its
first entrance retains script `24F6E4` and adopts duration360 at callback97.
The later entrance retains `24FA7C`, with otherwise identical eligibility
fields, but the old predicate leaves duration60 while guest cadence returns
to120. Its camera therefore expires after sixty high-rate updates. This is
distinct from the separately identified full-camera-reset ownership hazard;
that hazard did not occur in this trace.

Portable planner controls vary the unused script field, including an unreadable
field, and verify identical ownership. Original-source mutation controls cover
the dispatch table as well as the update text. ASan/UBSan planner/source tests
pass3,091 controls with the private original executable. Physical candidate
qualification is pending.

## Full camera reset handoff

The original allocator `2AD70` zeroes the whole camera, including both clock
fields, while the retained ownership marker lives separately. A zeroed owned
camera reaching mode4's minimum-duration repair could acquire native duration1
and owned elapsed3 at120, which the subsequent owner plan correctly refuses.
This local source hazard was reproduced independently; it did not occur in the
later-round trace above.

A separate immutable reset helper now replays the six-byte store at `2AD85`
after the full zero. For an exactly owned camera it establishes duration6 and
elapsed remains zero; unowned cameras retain the original zero default. The
helper first checks the marker magic before using the old camera-index lookup,
so native preinstallation cannot execute an uninstalled old helper. The full
reset and common initializer are pinned with page-bounded source fingerprints.
The old mode4 helper payload remains unchanged for suspended saved PCs.

The reset epoch is preinstalled at native cadence in a91-byte transaction.
Subsequent first camera adoption retains its existing305-byte ceiling; reset
plans then emit no writes. Legacy owned clocks loaded with FPS disabled also
receive the reset epoch before resuming. Both epochs remain installed through
OFF, and mixed helper/caller profiles are refused. The existing aggregate
scene budget and index size are unchanged.

Validation:4,312 ASan/UBSan original-source/planner controls; portable ARM64
planner controls;10,080 freestanding x86 counter/producer/reset contexts and
four deliberately incorrect helpers rejected. An independent private replay
of25 actual full-zero/store contexts preserves every GPR, EFLAGS and stack
position; only the owned default duration changes. The complete original reset
also returns with duration6/elapsed0. Aggregate native preparation, legacy
loads, mapping/alias faults and final-overlay source guards pass on three real
RAM fixtures with the final source fingerprints. Fresh-process continuous
runs reach five intact KOs at90 and four at120. Those traces do not establish
that this full-reset hazard caused the intermittent KO report; full producer
semantics are established separately by the source-execution controls.
