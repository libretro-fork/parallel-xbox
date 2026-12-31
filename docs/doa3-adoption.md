# DOA3 coherent timing adoption

Independent tank, cloth, Iron Hell, glass, fog, Genra sheet and blink code
epochs now share a preparation transaction once ordinary native cleanup has
completed. Their full union is at most4540 bytes, including every complete
helper and splice. The existing8191-byte intent ceiling and16384-slot index
are unchanged. Contact/camera and clock-domain cleanup retain their preceding
barriers. A partial owner is never published to fill leftover space.

Every participating owner is validated in the complete proposed image, and all
maps and aliases are checked before the first store. This union installs only
code; it neither converts a live counter nor changes native physics, draws,
pause policy or historical clock units. Retained OFF/load ownership is the same
as before. Private tests classify every union byte into exactly one complete
owner, reject unrelated/data writes and exercise mapping/alias refusal across
the combined transaction. Runtime timing qualification remains separate; fewer
preparation transactions alone are not a cold-play recovery claim.

The aggregate adoption API prepares one bounded plan for the verified USA
executable. The frontend probes for CLEAN, DIRTY or REFUSED, requests a
one-shot completed-update checkpoint only for DIRTY, then replans and commits
under BQL without allowing guest execution between preflight and commit.
A CPU halted at an arbitrary instruction is insufficient for rebasing phases,
input ages, camera periods or spring velocities held in live registers.
The frontend must use the separately verified main-frame checkpoint contract.

The pure planner captures each old data domain before exposing proposed global
rate/step/fraction fields through a small overlay to stage target planners.
This ensures that stage patches and the new global rate become effective in
the same adoption. Generic timing, command histories, fish paths, cameras,
water, Ice Cave water deformation, ice phases, cloth responses retained wait-call plans and every retained code helper are included.
Transient round waits are selected by guest helpers. A proven suspended
owned wait may receive a one-time native restoration intent only inside the
same completed-update transaction; there is no per-frame host sleep write.

Every proposed byte, including unchanged ownership intents, is bounded and
conflicting proposals refuse the plan. RAM reads split at guest pages and
require ordinary RAM; 512 page identities bound the read footprint. Preflight
reserves all code/data spans and only those spring grids whose velocity units
change. It rejects ROM, devices, short mappings, nonfinite velocities and
physical aliasing between distinct owners. No velocity-grid payload is copied.
Successful commit converts velocities in place, writes owned scalars/code,
marks data dirty or invalidates translated code through normal core paths,
and publishes owner validation last. No fallible planning, mapping or
allocation follows the first store. No plan and no map is retained across CPU
resume.

A clean probe keeps its answer with a copy of every byte it read (some 55 KB
in 2,000 ranges of 365 pages). The next probe for the same rate translates
the pages again and compares: a probe is a function of those bytes, so while
they are the same and where they were the answer is too. In a running game a
few of them move in every frame (the round timer's subtick, the countdown at
`0x4917cc`). So the exact set of up to eight bytes that moved, and
to what, is looked up among those a whole probe has found clean since the
answer was kept: found, the answer is the kept one; not found, everything is
worked out, and if that is clean and read nothing the kept copy does not hold,
the set is remembered. A changed byte is never taken for harmless because of
where it is, but for two. One is the round timer's subtick (`0x85ceae`): a
clean probe only asks whether it is below the frame rate, so it may be any value
below it. Remembered with the others it was 120 more sets each time one of
those changed. (An earlier version of this file said that nothing moved in nineteen
frames of twenty. That was a game waiting for a slow software GPU.)

The countdown at `0x4917cc` (the ready call's, the KO's) is the other one. It
has a new value in every frame of a round's start and of its end, and nothing
kept or remembered was found for it: each such frame worked everything out,
1.1 million cycles. The two plans that read it ask whether it is above 0 and
on which side of 144, 270 and 360 it is; they use the value itself only where
they write, and a probe that would write is not a clean one. So that side is
compared, and remembered, in place of the four bytes. The test goes through
both plans to show that no other value matters: a new comparison with the
countdown in either of them fails it.

A refusal leaves patch bytes and DOA3 owner keys unchanged. Required read-side
DSP memory synchronization still uses the existing core bus ownership scope;
this guarantee does not prevent an already pending device job from completing.
A genuine authored0.3 speed request relinquishes the high-rate tuple coherently
and reports effective FPS0. Native-domain classification returns60, leaving
frontend OFF versus exact60 policy to the saved cadence metadata.

`libretro/tests/test-doa3-adoption.py` executes the production transaction
backend with controlled mapping hooks. Public controls cover duplicate/no-op
intent conflicts, overlay scope, bounded capacity, mapping classes and a
nonfinite final grid node. An optional private `--ram` capture adds all four
rate targets, idempotence, special-speed fallback and every read/write/grid
mapping point refused as short, non-RAM, ROM, device or alias. It verifies no
patch writes, dirty/TB publication, grid conversion or owner-key publication
on refusal. Private RAM is read into an independent test buffer and never
modified on disk. These checks do not replace physical gameplay qualification.


### Ice Cave particle and matrix-source coexistence

The supplied December 3 slot40 Ice Cave save exposed a source-identity collision,
not a slower guest simulation. The complete proposed high-rate image installs
existing particle packets at `1546F2..1546FE` and `154722..15472E`. Those original
RET-padding slots are also inside the newly pinned matrix-library source span
`1546F0/128`. The old period validator accepted the original image, then rejected
the correct proposed image at both90 and120 FPS. Atomic adoption therefore kept
the guest native; frontend delivery could repeat those native frames.

The period validator now checks the pristine source hash first. Only a mismatch
intersecting a known particle helper invokes the complete existing particle
owner validator. It then treats only those typed helper bytes as original NOP
padding and checks the full source hash again. Unknown callee edits, corrupt
helpers, invalid callers and hooked incomplete helper sets still refuse. Native
source validation adds no particle-profile work. No guest instruction, timing
constant, allocation, adoption workspace or index bound changes.

`libretro/tests/test-doa3-camera-particle.py --ram <private-128MiB-RAM>` checks the
actual slot40 proposed image at90/120, unrelated matrix-text corruption, remote
helper/caller corruption, missing hooked helpers and retained OFF ownership. A
negative build omitting the new canonicalization must fail the exact positive
image. These are CPU/source-ownership checks; they do not prove physical scanout,
frame-time improvement or all-stage performance. The private RAM is not shipped.


### Invocation-local read lookup hint

A read context remembers only the index of its last page-identity record. It
checks that index against the current count, then compares the guest page; a
miss takes the original bounded linear search. The hint is local to one
stopped-CPU invocation and resets with the context. It caches no payload, new
pointer or mapping, extends no lend lifetime and does not change capacity.
Every logical read still calls the original cloth reader with fresh page
translation, ordinary-RAM checks, ownership notifications and copies.

The fixture covers repeated reads observing changed data, repeated-read byte
failure, sticky refusal, page switching, an invalid hint, cross-page reads, new
page aliasing and RAM/ROM/device/short-map refusal after a same-page hit.
Test-only comparison counters demonstrate reduced identity-search work for
clustered reads while retaining all leaf reads and first-page admissions. This
is an operation-count result, not a measured latency improvement.
