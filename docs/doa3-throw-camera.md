# General battle scripted-camera admission

The original dispatcher at39930 selects mode 3 through39C34[3] to39350.
That VM initializes its native script/curve periods without reading fighter or
throw action IDs. During battle state 1/phase 1, this candidate admits the
selected active mode 3 camera with alternate-script flag clear directly through
that source contract. It retains the exact phase 0 entrance cue and excludes
phase 2+, title, mode 1 follow, mode 4 transitions and alternate-script cameras.

The existing immutable 120 FPS operand/endpoint correction and 90 FPS native
fallback are reused. There are no new helpers, mutable data fields or plan
intents. Native/OFF restoration and saved-domain period rebasing are unchanged.
Dispatch, initializer and script-selector text/table fingerprints additionally
pin the generic VM contract. Actor IDs and action numbers are not admission
keys. Public tests cover 21 fighter identifiers on either side, all 5 camera
indices, and confirm the predicate does not read unrelated actor RAM.

The actual matched-input training case uses Retropad Y+B (IDs 1+0, mask 3),
corresponding to Xbox X+A. Its startup action 312 leads to paired throw 132/133
and a 68-native-frame mode 3 shot. The published predecessor did not admit it;
its camera returned to mode 1 too early at unlocked rates. Same-fixture captures
`slot25-yb-434-off/90/120-01` qualify this newly admitted shot by actual actor
pose clock, rather than callback number. At 90 FPS, 67 coherent mode 3 pairs have
maximum eye/target differences of 0.002663/0.001412 world units. The initial throw
sample still has a mode 1/mode 3 handoff difference; this is not full first-entry
or byte-for-byte camera parity. At 120 FPS, 68 coherent script pairs preserve the
shot lifetime; target-relative-to-actual-actor-center difference is at most
0.001942 world units. Other throws are admitted through the same source VM
contract, not individually claimed as gameplay-qualified by this capture.

## Terminal publication

The final 120 FPS eye difference of 0.037134 world units is not curve retirement:
the vector key is 7 while its endpoint is 11. At script expiry, original
`39510..39534` tests camera+A31 and copies the prior processed eye from
camera+A8/AC/B0 back to the raw eye. The native run's preceding work sample is
at actor clock 67; the 120 FPS run also produces a legitimate 67.5 intermediate,
which becomes its preceding sample at expiry at 68. The script lifetime is unchanged.
A terminal clamp, invented history buffer or shortened VM would change that
publication policy without evidence of an incorrect target calculation.

Normal mode 1 follow remains a separate source path3995A/39900/39560. This
qualification does not claim exact normal-follow trajectories or physical
scanout/performance. The earlier narrowly qualified evidence below is retained
as historical scope.

# DOA3 scripted-camera timing

The supported USA build stores five cameras at `0x3c29c0`, stride `0xcc0`.
The current selection comes from `0x3c7ed8`. The verified throw uses the ordinary
scripted camera path: active byte `+0xaf4`, mode `+0xaf7 == 3`, alternate script
flag `+0xb02 == 0`. Hayabusa is character 4. In the captured move the attacker
changes from action 476 to 432 and the victim from 477 to 433. The predicate
accepts either player as attacker, any victim, and these exact paired actions.
It does not classify every mode-3 shot or every throw as this move.

The same bounded camera override also covers the verified Kasumi airborne
throw with paired attacker/victim actions 371/372. The character-entrance
profile identifies its pending terminal script record, `0x24f6e4` in battle
state 1, phase 0. The predicate retains the selected-camera, active, mode and
alternate-script guards. Source fingerprints cover the scene records before admission.
The character-entrance profile retains the existing battle-fiber cadence gate.
The profiles have focused helper coverage. One same-DLL whole-core comparison
qualifies the captured Kasumi 371/372 scripted phase:
`slot20-followup-1ddb-throw-{off,120}-01`, from the same raw user state. Matching
script pointer and remaining counter, then the nearest actual actor pose clock,
produces 45 mode-3 pairs. Their capture epochs differ by three high-rate callbacks:
`high_index = 2 * native_index + 3`. Direct callback-index pairing does not align
these runs. The largest actor-clock difference is 0.0004883 native frame units.

Curve active flag, key and subphase agree in every pair. Camera targets are
exactly equal in all 45 pairs; camera eyes are exactly equal in the first 44.
The final eye differs only in Y by 0.006200 world units. Actual attacker/victim
world positions differ by at most 0.02184/0.01950 units, so their absolute paths
are not an identical-physics oracle. This evidence qualifies this captured
scripted path only. It does not qualify every throw, other camera profiles or
normal-follow behavior after the script exits.

Title state 2 retains native guest cadence at both unlocked rates. Its outer
title task has frame-counted waits independent of the camera script. A rejected
camera-only candidate reached the same title transition after 506 callbacks at
both 60 and 120 callbacks per second, cutting off the 120 FPS flyby with 253
camera ticks still pending. Native cadence covers the complete title and
attract sequence, including subsequent scripts and their outer waits. The
frontend keeps its accepted refresh rate and audio budgets, and high-rate guest
execution resumes automatically when leaving title state 2.

The verified character entrance switches from mode 3 to mode 4 during normal
Get Ready. Holding that whole transition at native cadence also holds its
rendering at 60 FPS. The supplied mode-4 checkpoint uses selector `+0x806 == 0`,
duration `+0x7fc == 60` and elapsed `+0x800 == 18`, with initialization complete.
Its elapsed load/increment is `0x33eff/0x33f0b`, rather than the alternate
selector's `0x33a12/0x33a1e`. Both branches interpolate elapsed/duration ratios
and compare the same values for completion. `0x2484f` writes fresh native
constructor durations; it must share the counter owner.

The exact entrance profile now admits high-rate rendering after initialization.
Its two counters use integer sixths of a native frame: each update advances by
6, 4 or 3 at 60, 90 or 120 FPS. The original interpolation and completion code
therefore retains the authored duration and produces intermediate camera poses.
Three complete six-byte instructions become six-byte CALLs; the one-byte INCs
and all subsequent instruction boundaries remain intact. The duration producer
scales new arguments in the same domain, preserving the original one-tick
fallback for nonpositive durations. A five-bit owned-camera mask carries
the domain for each of the five fixed array members through saves and camera
selection changes. Entry converts elapsed and duration together at the existing
complete-frame checkpoint. OFF keeps an active mode-4 camera in that domain
with native increments until it exits; restoration cannot round a live
fractional phase or change units beneath cached guest registers. Completed or
abandoned mode-4 fields return to native units after exit. All helpers remain
immutable for suspended guest PCs.

Fresh admission is restricted to the supplied selector-zero, initialized,
active phase-0 entrance with script `0x24f6e4`. The alternate mode-4 branch is
wrapped only to keep an already-owned camera coherent if its selector changes;
it is not a new unverified scene admission. Authored title/attract sequences,
movies and speaking character introductions keep their native policies. In
particular, Forest script `0x2412e8` is a subtitled character close-up with a
separate input-skip wait, not normal Get Ready.

A private execution probe starts from the actual public-release mode-4 save and
runs the complete original routine and its original math callees with identical
held actor inputs. All 42 remaining native camera samples match the 120 FPS
pairs exactly through completion; 21 pairs of two native/three 90 FPS updates
also match exactly. These are source-execution correctness results, not new
physical gameplay qualification. Public tests execute the owned wrappers across
6,720 mask/camera/rate/producer/duration contexts and check GPRs, flags, stack and x87;
three deliberately wrong helpers are rejected. Planner tests cover fresh and
retained profiles, all five owners, OFF/exit, mixed CALL refusals and read
failures. The checkpoint validator recognizes the complete owned CALL epoch;
its static source identity is also checked against every complete proposed
adoption before publication. A deliberately uncanonicalized mode-4 checkpoint
proposal is rejected before any store or owner publication. Source identities
are bounded and split at guest pages. Whole-core captures now confirm actual
90/120 mode4 execution, natural exit cleanup on the next completed checkpoint,
OFF during mode4, owned120-to90 reload and OFF-owned reload. All three native
instructions and native 60/60 counters return after exit. Matched camera phases
stay within 2.21e-6 world units of native. All18 GetReady and 11 Fight reference
chunks are present at 90/120 and during the OFF transition; every offered PCM
frame is accepted by the frontend sink. This does not claim physical playback.
The intrusive OFF/save continuation matches all camera/owner fields across 105
common Presents. One Present differs in four P2 animation fields by one native
tick; full actor bit-identity is not claimed. No persistent owner/domain mismatch
remains in those captures.

The original camera script (`0x39350`) and curve evaluators use integer source
frames, independently of the fractional actor pose clock. On the untouched
state3 OFF/120 pair, the first 61 camera rows were identical by callback while
actor clocks advanced by 1.0 versus 0.5. Comparing at matched actor clocks
showed camera-eye errors above five world units. The original guest code
already supports intermediate positions through an integer divider: the
scalar evaluator `0x32a70` uses the current key and its subcounter. An executable
probe of the original instructions produced 0.05, 0.10, 0.15 and 0.20 for
successive half-key samples instead of holding a 60 Hz camera image.

The correction redirects 30 verified camera-only absolute address operands
from the shared divider at `0x4a0d94` to an existing readonly integer 1 at
`0x203560`. The shared divider remains unchanged. The camera script and nested
curve constructors/evaluators consequently use period 2 only for the verified
120 Hz throw. Two endpoint branches are also adjusted: the original evaluators
retire a curve when the key equals its endpoint and its subcounter is positive.
At period 2 that freezes the final half-key sample. The correction lets the
full endpoint run before retirement. Original opcodes and addresses are
restored when this override is no longer applicable.

An optional plan rebases only live script/curve period counters when entering
or leaving this override. No pointer, mapping or original-byte backup survives
the stopped-guest call. The recognized guest operands carry ownership across
save/load and a fresh host process. Canonical code-context fingerprints accept
only the original and exact owned forms; unknown code or inconsistent divider
operands decline the correction. All data/code destinations are translated,
checked as ordinary RAM and checked for aliasing before any tuple or camera
write. Executable operands use normal address-space writes so translated code
is invalidated. Plans have a fixed maximum of 41 writes and allocate nothing.

The integer period mechanism does not establish true 90 Hz interpolation.
For this exact shot at 90 Hz, guest cadence temporarily returns to native,
while accepted frontend callbacks and 48 kHz audio retain their proper budgets.
The requested high rate resumes automatically after the shot. Other moves and
ordinary gameplay retain their existing policy.

The sealed runtime OFF/120/90 replays used the original untouched state3,
compressed-source SHA-256 `fa3298a33db665f529fbb64431ac31f9bb7bced71be776a0ba7305b2640982a0`.
This frozen snapshot contains player 2 Hayabusa (character 4), action 432, and
player 1 character 14, action 433. It is not the earlier slow-motion snapshot
or a later overwritten slot 3. The same-DLL `five-state3-camera-runtime-`
`off/120/90-01` cohorts independently reproduce 80 exact eye/target pairs:
120 FPS rows align at `high_index = 2 * native_index + 1`, with maximum actual
attacker-clock error 0.000771 native units. The supplied snapshot starts after
the preceding 476/477 phase, so it does not qualify that throw's setup. This
is retained historical evidence, not a new replay on the current public build.

All 80 aligned scripted-shot eye/target samples matched OFF byte-for-byte at
120 Hz, while intermediate half-key samples remained available. The 90 Hz
native fallback matched 81 aligned samples and resumed 90 Hz after the camera
returned to mode 1. At 120 Hz all 30 address operands and both endpoint branches
were restored on the next stopped-guest callback after that transition. The
shared divider remained zero throughout, and OFF retained original code.

Later normal camera-follow differences begin after the scripted shot ends;
the matched-clock comparison reached about 0.364 world units of eye error.
This remains a separate qualification concern, not a claim that every camera
path or game clock is normalized. The known renderer cold-first-play regression
remains open. A subsequent source audit also covers pending zero counters,
which represent already-due events and must not become fresh positive periods.
The focused fixture exercises their entry/exit handling as well as both player
sides, all five camera indices, every entry/restoration mapping failure,
canonical code-context guards, special-speed unwind and the maximum 41-write
plan. Native, sanitizer and emulated ARM64 runs reject six deliberate faults.

There is no new VMState field: owned code operands and camera phases are part
of existing guest RAM. An updated core recognizes and restores them on load,
option change or shot exit. Older cores can read the RAM stream but do not
know how to restore this newer override; states containing it need the updated
core for correct lifecycle handling.
