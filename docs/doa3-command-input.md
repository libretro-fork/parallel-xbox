# DOA 3 command input timing

The verified USA parser measures command histories in guest vblank ticks.
Its original PAL conversion multiplies authored byte timeouts by 5/6 whenever
fractional animation is enabled. The unlocked-FPS option also enables that
animation path, so native 6/10-tick input windows became 5/8 ticks at 120 FPS.
The earlier patch changed only two plain dash recipes.

The shared timeout, history-skip, action-age bound, action-buffer and minimum-hold
helpers now convert authored durations to
90/120 samples per second. Their instruction lengths and branch targets stay
fixed. Original recipe operands 16 replace the earlier 29/38 operands, and a
coherent set of parser operands identifies the new timing state. Earlier
saves remain recognized. Disabling restores the original parser operands.
A full normalized fingerprint covers the original helper regions, and all
code mappings are reserved before the stopped-CPU transaction writes them.
Normal RAM code stores invalidate translated blocks.

A private execution test used the actual USA parser and Lei Fang's loaded
Soan recipe from slot 25. The native parser accepted a 2-tick forward tap,
a neutral gap of 1 through 8 ticks, another 2-tick forward and a punch edge.
At matched real time the previous 90 FPS code rejected gaps 4 through 8, and
the previous 120 FPS code rejected gaps 3 through 8. The corrected parser
accepted 1 through 8 at every rate and rejected 9/10 at every rate.
A phase-aware envelope then checked 1,152 combinations of first-tap duration,
release gap and forward-to-punch delay with both 90 FPS rounding phases.
Every native acceptance and rejection matched at 90/120.
The ordinary timing tests also cover mode transitions, earlier recipe-only
saves, ownership recovery and malformed/read-failure refusal.

Physical game runs using the first two helper changes completed the same five
exercise entries in slot 25 at OFF,90 and 120. Inputs used equal real-time spacing.

| Exercise | OFF completion (seconds) | 90 | 120 |
| --- | ---: | ---: | ---: |
| Soan 66P |0.6667|0.6556|0.6500|
| Sofu-Kanji 64P |2.6500|2.6444|2.6417|
| Shichi-Sun-Ko 46P |4.6500|4.6444|4.6333|
| Choshitsu-Hotsui P+KP |6.8333|6.8222|6.8500|
| Tessa 22K |15.1500|15.1444|15.1417|

Time is measured from the first controlled post-load callback using the guest
cadence. Each entry's own exercise-completion byte changed to 1. The preceding
120 FPS baseline failed Soan with the same input movie.

Private execution tests of the original action-age predicate accepted the same
10-through 20-tick window after correction at all three rates. Before correction
the effective windows were 5 through 11 at 90, and 4 through 8 at 120. Both original
minimum-hold predicates required 30 native ticks after correction. The previous
90/120 paths accepted 17/13 ticks. All seven original arithmetic sites were
also executed for every byte operand 0 through 255.

The helper correction distinguishes minimum and maximum durations at 90 FPS.
A minimum rounds down and a maximum rounds up. Private execution of the
original lower/upper age and both hold predicates passed 7,724 phase-aware
boundary cases. The public CPU fixture independently checks 928,256 native
boundary cases against the emitted arithmetic operands.

Twenty-five fixed action-age operands also retain their native real-time
boundaries. Original guest-code evaluation passed 2,102 cases across their
comparisons and both 90 FPS sample phases. The three-/five-tick events still
fire once, with at most one selected-rate sample of timing quantization.
The counter itself remains monotonic at each guest draw, preserving existing
initial-frame and event semantics.

Physical acceptance after the remaining helper sites, phase-aware rounding
and fixed gates, plus the wider dynamic command timing audit, remain pending.

The skip helper and both hold predicates retain scaled durations in their
existing 16-bit parser fields. Private end-to-end execution checked all authored
byte operands 0 through 255, including the 510-tick result at 120. It passed
8,150 hold boundary cases and 1,024 skip cases across original PAL 50, native 60,
90 and 120. Caller EAX contained deliberately stale upper bytes during these
checks. The native skip branch retains its original byte-to-word conversion.
Hold temporaries use the existing four-byte argument slot. Each changed
instruction retains its length. The four-byte skip stub in original RET
padding remains inertly installed after OFF until the executable reloads,
allowing any suspended helper return to finish safely.

This change establishes no shader/PSO cold-play recovery or performance claim.

## Prepared action timing

A contact control exposed a separate recovery regression. The same guard
reaction lasted 14 callbacks at native 60 FPS (0.2333 seconds), nine at 90
(0.1000 seconds) and seven at 120 (0.0583 seconds). Its prepared recovery
field was 13, nine and seven respectively. The original producer multiplied
these integer vblank durations by the fractional animation step.

The high-rate producer now uses an owned exact 1.5/2.0 multiplier. Dividing by
the stored 2/3 step loses half-rounding ties in x87, so exact multiplication
preserves the intended 90 FPS integer results. Its original 0/1 reaction
classes are retained through a scaled-one comparison. The startup lead and
special recovery duration use the same selected-rate units. The monotonic
age limit scales to 1499/1998 so the observed authored 600-tick timings can
complete. The original native/PAL instructions are restored on OFF.

A bounded converter stub clamps oversized values to 0xFFFF. This preserves
the authored 0xFFFF sentinel and prevents wrapping, while unsupported large
finite words make no native-time equivalence claim. The actual loaded Lei
action table's apparent 476 records had a maximum first duration of 600 and
no words above 32767. Private execution tested all 65536 authored word values
for all five fields at all three rates, including zero and sentinel values.
The original reaction producer passed 79332 typed branch cases.

The multiplier and clamp stubs remain inertly installed after OFF for any
suspended guest read/return. Qualification is provisional. Matched real-game
checks and runtime cadence switches remain pending.

Live table20 action caches now migrate before cadence changes. The planner
checks the current action, cached action owner, resource-table bounds and
all three existing duration fields against the authored record. It converts
elapsed draw time, preserving a changed phase for the guest to reload itself.
The observed legacy120 guard cache7/remaining5 becomes26/remaining24, exactly
matching a fresh corrected capture at the same callback. Descriptor actions
and idle stale caches retain their own state. Unsupported finite records above
600 and unknown cache encodings refuse live migration.

A complete earlier word-parser profile is recognized and upgraded atomically;
partially mixed profiles are refused. On real cadence changes, native input
history durations convert using cumulative elapsed boundaries, preserving all
held/edge bits and the cursor. Original999 saturation markers remain markers;
scalar action ages preserve0/1 initial events and the scaled cap. Unit checks
cover130 live cache cases, six history envelopes and ownership/read failures.
The actual old/new guard snapshots additionally exercised the production planner.
Pending nonzero shared reaction-initializer counters have not been independently
qualified by these guard captures; both captured sets were zero.


## Overlapping button chords

The original all-edge predicate combines neighboring input entries for a
one-tick grace window. Three exact-duration tests made a one-native-tick
P then K overlap fail at120 when represented by two history ticks. The
high-rate predicate accepts only nonempty durations1..2, including its
remaining-duration edge alignment; zero and older entries stay excluded.
The default parser lookback and custom ring-derived lookbacks are unchanged.

Private original P+K bytecode replay over sustained timelines accepted
native staggers0/1 and rejected2, while both90/120 accepted0/1/2 and rejected
3/4 in both seeded phases.3,003 exact x86 predicate cases covered durations
0..1000 and preserved the original register values and empty-entry exclusion.
The separate actual-game sustained-overlap matrix remains pending. Earlier
metadata-only saves have their own complete recognized upgrade profile.


## Native blend delays

Fractional pose sampling uses the original PAL flag, which also entered a
separate5/6 blend-delay conversion. The blend updater already advances its
countdown using the fractional frame step, so applying that PAL conversion
first shortens the native delay. High-rate code now takes the existing native
branch at the four verified conversion gates; genuine PAL keeps its original
instructions.612 exact original-x86 branch cases preserve authored counters
across17 actor groups and nine delay values. Actual-game attack-duration and
input-window comparisons remain pending, as do event-frame rounding and
script frame-override jumps in the generic animation controller.


Retained command helpers are limited to individually verified RET/NOP gaps.
An independent production guard requires every original retained-helper byte
to be0x90; opcode normalization cannot admit live getter instructions as
helper space. Chord hooks replace exactly one original instruction with one
new instruction of the same length: a short jump, a five-byte call and a
CS-prefixed six-byte jump. Their original successor instructions remain intact
for suspended saved PCs, and helper fragments stay installed after OFF.
Private checks execute3,003 exact predicate cases and verify all seven NOP
owners, whole instruction lengths and balanced helper stack behavior.


## Scoped attack controller events

The ordinary controller rounded fractional event frames with PAL startup and
recovery biases, and copied scripted next-frame overrides as whole frames.
At120 this advanced a punch from10 directly to11 and dispatched its terminal
event at pose24.5. The high-rate helpers now preserve fractional next-frame
progress and native integer event boundaries for verified battle actors only:
scene1, player0/1, attack group2/3, and unit actor, animation and controller
speed factors. Other groups, guards, menus and nonunit speeds retain the
original event and override behavior. Authored larger frame jumps stay exact.

Both hooks replace an existing five-byte FTOL call with a five-byte call;
retained helper fragments tail-call the original converter and return to the
unchanged original successor. No blend-bias operand is owned here; the joint
blend owner must qualify its unit-speed fractional countdown separately.
Private original-x86 execution covered3,645 scope combinations and20,952
controller-segment cases, including exact negative controls. Native60 code
stays unchanged. Actual-game recovery and exercise acceptance still require
the matched real-time input matrix and the joint blend owner.

The scoped-controller RET/NOP allocation is recorded below. Every original
byte in the full gap is checked; only the indicated helper bytes are written.

| Helper start | Written bytes | Original NOP gap |
| --- | ---: | ---: |
| `0x64ab3` | 8 | 13 |
| `0x64b31` | 11 | 15 |
| `0x64c52` | 12 | 14 |
| `0x64ca2` | 11 | 14 |
| `0x64cc1` | 15 | 15 |
| `0x64ec3` | 8 | 13 |
| `0x64ef3` | 11 | 13 |
| `0x65033` | 11 | 13 |
| `0x65083` | 11 | 13 |
| `0x65292` | 14 | 14 |
| `0x654f3` | 11 | 13 |
| `0x65611` | 11 | 15 |
| `0x66c01` | 12 | 15 |
| `0x671e2` | 11 | 14 |
| `0x672e3` | 9 | 13 |
| `0x68033` | 4 | 13 |
| `0x68931` | 10 | 15 |
| `0x69092` | 13 | 14 |
| `0x69342` | 13 | 14 |
| `0x693d2` | 11 | 14 |
| `0x69432` | 11 | 14 |
| `0x6a322` | 11 | 14 |
| `0x6bab3` | 11 | 13 |
| `0x6c2d1` | 8 | 15 |
| `0x6d222` | 10 | 14 |
| `0x6d403` | 13 | 13 |
| `0x6d551` | 11 | 15 |
| `0x6d991` | 11 | 15 |
| `0x6d9e3` | 11 | 13 |
| `0x6db21` | 11 | 15 |


## Non-yielding input identity

Live-domain input locals are confined to the1269C..12C1D writer interval
and parser frames. That interval calls11000 twice,21110,AA8E0->A70E0 and
A70E0. The parser audit follows all57 opcode-dispatch destinations and their
pure transitive callees. It has no unresolved indirect edge or path to the
actual fiber-yield routines9E552/9E562/9E560/9E595/9E67B/9E747. The larger
parent12490 contains unrelated AI and yield paths, so the claim is deliberately
limited to these live-domain regions. Suspended round-fiber native wait locals
belong to a separate cadence owner.

The implementation pins4,906 reachable/writer instructions and three dispatch
tables with172 bounded canonical fingerprints in `patches/doa3/xemu-doa3-command-pure.inc`.
Owned immediates and instruction substitutions normalize to original bytes;
changed branches, callees or dispatch targets refuse the patch. Successful
immutable image validation uses the core's existing load/reset cache, with
no per-frame CFG walk. Private checks mutate24,664 guard cases. These guards
support a verified frame-checkpoint adoption policy; a halted kernel-idle PC
alone does not prove that the game has no suspended live-domain locals.

The surrounding1EAA0/1EB10/1EB90 wrappers and1F590/1FA90 move scans also
carry input lookback values, so their two7-entry tables and pure callees are
included. They contain no unresolved or scheduler-yield edge. This protects
lookback locals outside the innermost parser as well.

All command identity metadata is split at guest RAM pages. Canonicalization
uses byte intersections, so an owned field remains correct across split
fingerprints. The public fixture checks page bounds; the private original
image and all three parser modes pass a reader that rejects cross-page reads.

Live-cache ownership follows the original consumer's group2/3/16 restriction.
Locomotion and idle can retain a matching action ID with stale cache fields;
those fields are not live and do not refuse cadence or acquire new units.
Their action ages and input history still convert on actual rate changes.


## Outer move-scan windows

The outer move scans also selected PAL lookback caps:10 instead of native12
ticks, or6 instead of7 for the two special action classes. High modes now
use18/24 and11/14 ticks. Their six-tick history guard uses9/12. The native
scanner seed and its matching equality sentinel stay at2 at every rate;
current-tick index corrections remain single samples. The two outer adjacent
edge predicates accept only nonempty1..2 high ticks, with complete original
register/flag contracts and five/six-byte call replacements.

Default parser deferral preserves the native one-tick real-time chord grace
using two high ticks. Its three stack stores stay one four-byte instruction;
asset category1 and custom ring-derived lookbacks are unchanged. Complete
sustained timelines accept native staggers0/1 and high0/1/2, reject native2
and high3/4, and retain tighter overlapping inputs. The prior physical120
control accepted all stock delayed P-to-K cases2..20 but committed P before
a staggered K; the final physical matrix must establish the corrected chord.
Private execution covers492 outer budget cases and2,002 nonempty edge-gate
cases, plus six complete original scanner-to-parser P+K timelines. The
complete timeline consumes the scanner-produced coordinate; scaling its
seed/sentinel to3/4 is a negative control that loses the native edge timing
at90 FPS and entirely misses the edge at120 FPS. Instruction boundaries
are checked independently.


## Inclusive held-input counts

The held-direction/button predicates start their ring count at one on the
first pressed sample. Their minimum therefore uses
`max(0, floor((n - 1) * rate / 60) + 1)`, while lower action-age bounds retain
their separate elapsed-tick conversion. The original signed LEA/multiply
sequence implements this with biases-3 at90 and-1 at120; zero and one retain
their meanings. Complete historical zero-bias parser profiles still upgrade.

Private original-x86 direction-plus-button timelines cover9,180 accepted and
rejected native boundaries over all byte operands and both sample phases.
The prior formula mismatched1,274 of those cases. The public emitted-code
check independently decodes signed displacement and retains all928,256 phase
boundary checks. No action-age one-shot event is changed.


## Input domains during scene reset

A complete recognized parser profile owns history and age units even when a
scene reset has already restored the global display byte to60. Legacy
native-parser saves use their selected90/120 display domain. When both
parser and display are native, a retained dash key alone is insufficient:
the existing desired-step/reset or retained-round-timer tuple must prove the
old domain. Conflicting high parser/display rates refuse adoption.

Live attack caches must match one complete three-field encoding: authored
native totals, scaled totals, or the recognized legacy inverse totals.
Matching individual fields from different encodings is refused. Countdown
elapsed time uses the independently proven parser/history clock, retaining
signed expired countdowns rather than discarding their elapsed interval.
Groups that do not consume these caches remain outside cache migration.

Checks cover both reset copyback phases at90/120, stale-key and conflicting
rate refusal, mixed cache formats, and expired countdowns. The actual supplied
slot3 retains legacy120 history (target60/90 requires36 history/age writes;
target120 requires none), while slot8 retains native history (target60 no
writes, target90/120 each36). These are RAM-plan checks, not gameplay proof.


## Coupled edge-query epoch

Default two-high-tick recipe deferral also requires the original idle
prefilter and button-mask queries to use that epoch. Otherwise1EC00 tests
an edge at duration2, then its wrapper looks back2 ticks and misses it; the
prefilter never dispatches that edge again. The actual failed120 capture
contained all170 intended patch words and correct coordinate constants,
so installing the coordinate correction alone did not repair this failure.

The high-only6-byte entry hook at1B3C0 maps exactly the input word1 to2.
Queries0 and2..65535 remain unchanged, including outer ring coordinates.
The original prologue, flags, registers and stack are preserved. Source
inspection found29 direct calls, all in the guarded input graph. The only
dynamic outer coordinate is bounded before dispatch and cannot equal1.
Native/PAL restores the original entry; no global mutable rate byte decides
the hook's units during scene reset.

The shared1B4D0 mask fold also recognizes adjacent nonempty durations1/2.
Its original4-byte comparison remains intact; its2-byte branch enters
retained helpers that select exactly1 or2 before the original successors.
Zero retains the original nonmerge path, even in an adversarial negative
query fixture. No category/table index is scaled.

| Retained helper | Bytes | Contract |
| --- | ---: | --- |
|59B61 |15 | Preserve flags; map query word1 to2 |
|5AB86 |8 | Restore flags and original ECX prologue |
|1B498 |8 | Shared mask duration1/2 discrimination |
|1B51C |4 | Original merge/nonmerge successors |

Every helper owns a verified original RET followed by a complete NOP span.
The5AB86 allocation has10 NOP bytes; its guard includes the RET and all10,
including the two unused trailing NOPs. All are call-free and retained after
restoring callers. Sixty-eight suspended helper instruction PCs resume
exactly after both caller instructions are restored. Checks execute all
65536 query words with exact GPR/flags/stack preservation,48 shared-mask
controls including negative queries, and60 complete original idle-entry
P/K/P+K/Soan/chord-gap/empty timelines at native/90/120 in both polling
phases. Removing only the common query hook reproduces complete P/K/P+K
recognition failure at high rates. Physical acceptance envelopes remain a
required qualification after this CPU proof.


## Outer query-caller provenance

The shared query epoch's scope now pins the original outer callers as well
as the parser/writer graph. Complete consumer bodies1EC00..1F58F and
1FD60..20D14 include their category/predicate dispatch targets and byte-index
maps. The added earlier1B4A0/1C020/1C530 paths and their callees are included
in the source traversal. All29 direct1B3C0 caller instructions are covered.
The complete traversal resolves119 direct targets and every reachable
indirect dispatch, with no scheduler/fiber-yield target reached. Its8573
instructions and28766 instruction bytes, plus dispatch data and consumer
provenance, produce311 merged guards of at most128 bytes, split at pages.
These are cached identity checks; no per-frame CFG traversal is introduced.
The full FPS suite independently mutates38839 guarded bytes.

This scope does not claim cadence qualification: the first actual120
boundary matrix after restoring idle recognition still lost stock commands
when guest Presents fell below the nominal callback rate. That trace is a
failed acceptance cohort, and requires a separate emulated instruction-clock
investigation rather than further widening parser windows.


## Distinct active-input epochs

Two original active-category prefilters compare the edge at native lookback1
with the absence of an edge at lookback2. After mapping1 to2, leaving the
second query at2 collapses both epochs and rejects every active cancel.
Only the typed elapsed-time operands20426 and20722 now map native2 to3/4.
Outer scanner coordinate2 and its equality sentinels remain2. Category
indices remain unchanged. The resolved caller graph contains no other
fixed2/3 temporal query producer; direct1C09F/1C0CA/1C0EE all initialize1.

Executing both complete original prefilters covers108 cases across rates,
empty/nonempty histories and edge ages. They admit the expected native
edge at duration2 or high edge at duration3 exactly once. Negative controls
leaving the second epoch collapsed reject it. This CPU proof does not
replace the pending physical recovery-combo acceptance matrix.


##120 Hz report-phase grace

The actual4ms USB report path can deliver a host16.7ms P/K spacing as three
120 Hz history samples. All four phase-probe cases were stock P+K chords
at60 Hz but became separate P/K attacks at120 Hz with two-tick deferral.
The physical33.3ms controls remained separate commands at both rates.

Only120 Hz now uses a three-sample edge-query/recipe grace. The13 owned
word recipes change the three default stack immediates, the exact1-query
mapping, and the bounded chord/mask predicates to nonempty1..3. Coordinates,
category indices and authored general timeouts remain unchanged.90 Hz keeps
its previous recipe. Native restores original callers and retains complete
helpers from the old active rate. Whole old two-sample and new three-sample
high profiles are recognized; mixed profiles are refused.

The active-category second epoch is5 at120, with first epoch3. Native
query1 dispatches at held count2;120 query3 dispatches at count4. Native
query2's preceding one-tick-record exclusion requires120 query5: query4
would spuriously admit the two-tick representation of that previous record.
Eight complete previous-record controls demonstrate this counterexample.
The90 second epoch remains3 in this change.

CPU checks cover72 complete idle P/K/P+K/Soan/chord/empty timelines,
65584 exact query/mask controls,108 complete active-category prefilters,
and66 suspended helper instruction PCs after original caller restoration.
At120, observed three-sample chords are accepted and gaps4..6 are refused;
zero remains excluded. Physical USB-phase/fine-window/gameplay qualification
is required before these CPU results establish the final input envelope.


##90 Hz report-phase grace

The four-phase90 Hz probe also exposed a stock16.7ms chord delivered as
three guest samples: three cases were P+K but one became separate attacks.
The33.3ms controls were delivered as four samples and remained nonchords.
The bounded three-sample edge recipes therefore also apply at90 Hz.

The90 active-category second epoch checks both4 and5 through the original
1B4A0 predicate. A native preceding one-tick record occupies either1 or2
90 Hz samples; querying only4 would miss the latter edge, and querying only5
would miss the former. OR'ing those two original predicate results preserves
both phase exclusions while records representing native2+ remain excluded
from that rejection. Only the two5-byte CALL sites20427/20723 use this thunk.
At120 they remain the original1B4A0 call with the single query5.

The retained90 thunk uses verified RET+NOP allocations50E21/15,51F31/15,
and506F8/8. It makes two bounded non-yielding original calls, returns the
low16-bit pressed mask, preserves callee-saved registers and balances the
stack. Its only two callers immediately discard arithmetic flags and use
the low mask. Additional stack use is bounded to8 bytes beyond the former
call path. No new input record or category is synthesized.

Checks cover220 complete dual-epoch phase controls and actual thunk
register/result/stack cases,77 suspended thunk instruction PCs after caller
and common-query hook restoration, and72 complete idle timelines across
native/90/120. The full FPS guard suite mutates38880 bytes. Physical90 USB,
recovery-boundary and exercise qualification remains required.


## Active input owns its action generation

A buffered kick at the end of P's recovery exposed a duplicate single-edge
command: the game began K141, then queued KK287 from that same physical K
press. The one-shot native pre-dispatch capture at120B1 contained K141 with
cached action owner0 and the previous P's prepared reaction record. At the
120B6 return,287 was selected and stored as pending. Exact RAM, registers,
materialized flags and x87 control/state reproduce both writes in Unicorn.
End-of-callback snapshots had already advanced the metadata producer and
could not reproduce that intermediate state by themselves.

Only the active attack first-edge call at20419 now requires its cached owner
to match the current action. The verified switch routes groups2/3/14 here;
group14 and descriptor actions>=4000 retain the original path. Group13's
20715 predicate is unchanged. This is a generation check, with no age gate
and no input-history write. Existing original predicates run unchanged for
a valid owner. Its caller's high-rate argument is explicitly3, so suspended
helpers can finish after the caller and common query hook are restored.

The retained helper owns RET+NOP spans526D1/15,527A1/15,50763/13,501E6/10,
and52C11/15. All instruction boundaries and callee-saved registers are
preserved, and tail jumps add no stack footprint beyond the former call.
Bounded page-split fingerprints also pin the per-player binding job and
121B0 owner snapshot producer. Native, old two-sample, and older three-sample
code epochs are recognized before atomic adoption of the217-word39-gate
layout.

The captured native negative control selects and queues287. The candidate
from exactly the same pre-dispatch image selects nothing and leaves pending
empty, with all other tracked fields unchanged. Two hundred owner/player/
descriptor/group14 and retained-PC controls pass; the full FPS suite mutates
39598 bytes. Fresh-game input-envelope and exercise runs are still required
before this establishes a gameplay fix.
