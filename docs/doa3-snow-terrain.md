# DOA3 Snow terrain contact clock

This owner applies to the USA executable's authored SNOW stage 0x44, not
ICE CAVE 0x37. The genuine frozen Snow state is slot 14. Its surface-contact
worker 13F470 changes linked terrain vertex heights through 13EDE0/13F2A0;
the 91-record 143DD0 contact-scale owner instead controls small ground plants.

The original contact worker uses a fixed 0.005 displacement threshold and
native-unit contact ages. Updating its pose history every unlocked draw can
therefore suppress contacts: a controlled translation at 0.4 units/second
passes the native threshold but falls below it at both 90 and 120 FPS.
Changing only the countdown decrement leaves the threshold, cell transitions,
random draws and age increments in inconsistent clocks.

The correction samples this discrete terrain process at native opportunities.
At 120 FPS, it accepts every second verified SDK Present counter value. At
90 FPS, it accepts counter phases 2 and 0 modulo 3, sampling the previous/current
joint midpoint at phase 2 and current joints at phase 0. These correspond to
uniform native timestamps at 1.5, 3, 4.5, 6 high-rate intervals. The original
contact thresholds, ages, depth classes, cell ordering and RNG algorithm remain
unchanged. Queue consumption and rendering still run every draw. Terrain
contact geometry remains an authored discrete process; this does not add a
continuous surface simulation or claim interpolated geometry at every draw.

The joint producer at 8BF91 copies current world joints to their previous
records before installing the new current joints. The midpoint writer reads
those established records without changing them. It updates only the existing
960-byte terrain history bank 90DAA0, including the original derived points
and exact x87 spill ordering. The original W values and prior bank samples
remain in native units. Temporary sampled poses live on the guest stack;
there is no new persistent phase, padding-lane owner or host-side history.

Paused, auxiliary, special-speed, wrong-stage and unowned-rate contexts delegate
to the original routines. In particular, 47E795 pauses the joint producer;
midpoint sampling is disabled then, so stale current/previous joints cannot
alternate the terrain history during pause. Fresh initialization remains the
original raw-to-history copy. When all 960 history bytes exactly match that
copy, the first midpoint opportunity delegates to current-pose history; it
cannot move a freshly initialized bank backwards before a producer step.
Live rate changes and loaded histories require
no stored-unit conversion. Their first contact interval can be a partial
interval at the new clock boundary; arbitrary nonlinear motion is not claimed
to reproduce a separately simulated native run bit for bit.

Only the operands of the original five-byte CALLs at 149144 and 1491EC change.
Both original instruction boundaries and return PCs remain valid. Immutable
helpers remain installed after disabling the option, preserving suspended
helper returns and savestates. Guarded source coverage follows all reachable
terrain branches, including the extended 13FB77..13FE08 body-contact path and
its explicit jump tables. Unknown source/helper mixtures decline adoption.
Snowfall's overlapping caller fingerprint canonicalizes only recognized
terrain CALL bytes, while the aggregate independently checks the full owner.

The exact code-intent ceiling is 1,540 bytes: 1,532 immutable helper bytes plus
eight CALL operand bytes. Ice Cave particles and Snow recipes cannot be active
for the same stopped stage tuple. Their combined ceiling is 2,183 bytes,
including inactive native source intents (particle 20, snowfall 30, terrain 8).
The aggregate snapshots active area, both stage IDs and auxiliary mode, checks
every overlapping read and verifies the tuple again before accepting a plan.
Changing-stage readers refuse before writes. Retained inactive helper identities
remain part of source validation and RAM alias preflight.

Validation includes 11,211 owner corruption controls, all installed/uninstalled
Ice/Snow/other stage budgets, an actual changing-stage refusal, and complete
mapping/alias refusal controls against frozen slot 14. Actual scattered i386
execution matches the original pure history routine for 10,000 random finite
30-joint pose pairs and all 240 history words. Additional controls cover 768
pause/native/fresh/area contexts, 100 paused calls with stale previous joints,
and 144 chained live-rate/load steps. An independently typed native reference
runs without game assets. A permanent native-fallback negative control fails.

Private original-worker replays use genuine initialized Snow resources and a
controlled RNG seed, moving the saved joint pose rigidly at 0.1, 0.29, 0.4 and
1 unit/second. Production scattered 90/120 helpers match native final heights
for all 40,652 linked vertices, all 59,800 depth bytes, 28 contact ages,
56 last-cell words and RNG counts in these bounded linear controls. These are
synthetic trajectory controls, not arbitrary gameplay or throughput evidence.
A separate fresh-init control catches the rejected prototype: its first
90-FPS midpoint invented two changed vertices and one RNG call while native
made neither. The fresh-copy guard restores zero changes and zero RNG calls;
a disabled-comparison negative control also fails the public history test.
The original surface owner was positively identified by suppressing only its
three height stores: the original final state changes 657 vertex heights and
the control changes none. The 60 captured GPU images precede the later actor
and camera divergence and show the affected footprint/body-depression strip.
The final state after that divergence does not establish RNG-equivalent play.

The isolated fixed candidate fc992f3f933 was exercised with genuine frozen Snow
state 14 on the GPU at OFF/90/120 for two seconds each (120/180/240 observed
callbacks), using the extended read-only v5 observer and final whole-state
captures. The DLL SHA256 was
`804f7567ddc0783df13cc4591de0ad0cbb6b7190a02216b34b4dac46c4cfcb6d`.
OFF matches the published native control across all 120 rows and 3,274 common
fields; all 40,652 final vertex-height words also match exactly.

Every high-rate observation matches the source-derived contact history across
all 90 XYZ words, with no unclassified rows. The 90-FPS run contains 60 current,
60 previous and 60 midpoint samples at Present phases 0/1/2 respectively. The
120-FPS run contains 120 current/even and 120 previous/odd samples. Raw joints
change on all 179/239 consecutive high-rate pairs; the contact bank changes on
119/120 pairs, consistent with native opportunities and capture boundaries.
Both source CALL operands remain exactly owned throughout high-rate runs and
native throughout OFF; reported guest rates remain 90/120 for every high row.
The final high-rate meshes contain 718/734 changed vertices. The same verified
Snow table, grid and depth owners remain resident, and captured images show the
surface depressions and falling flakes in the real Snow scene.

These captures qualify the normal Snow slot-14 source clock, native restoration
and actual terrain response. They do not establish bit-identical whole-game
trajectories across rates: actor/AI/RNG paths differ, and discrete cell sampling
is nonlinear. Physical scanout, arbitrary gameplay coverage,
blizzard/special-speed gameplay and performance remain unqualified. This patch
does not close shader cold-first-play regression.
