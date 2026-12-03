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

The verified character entrance also switches from mode 3 to mode 4 before
the recognized Get Ready fiber wait has finished. Mode 4 counts raw draws
at `0x33a12`. The uncorrected 120 FPS run finishes its 60-draw transition in
half the native duration. This entrance transition retains native guest
cadence while battle phase 0, mode 4 and its exact entrance script agree.
The native-scene guard runs before the high-rate fiber-wait planner. Once
the transition ends, the recognized Get Ready wait resumes high-rate
rendering with its existing duration correction.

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

The sealed runtime OFF/120/90 replays used the original untouched state3.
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
