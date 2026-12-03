# DOA3 stage 0x37 contact/splash particles

The visible white particles around Brad in user state15 were positively
identified by hiding only DDDF0's batched draw while leaving simulation and
actors alone. The captured scene is a cave/water area; these are contact/splash
particles. The internal Snow owner name does not establish that this pool draws
ambient falling snowflakes. That separate user report remains unqualified.
The common256-record pool, stored at865C00 with40-byte records,
uses positions and native-unit velocities. Its DCA40 update added a full
velocity and gravity turn on every draw, making its lifetime too short at
unlocked rates. Other inactive pools were excluded by negative image controls.

The patch is scoped to verified USA stage ID 0x37, ordinary battle state,
normal auxiliary flag and an owned90/120 clock. Five existing CALLs keep their
original five-byte instruction boundaries: this stage's two DCF90 history calls,
DBC80 ripple-age call, DCA40 particle update call and DDEF0's first horizontal
vector-length call. OFF restores those callers. Original routines remain
unchanged; retained helper code stays executable for saved/in-flight returns.
Every helper occupies existing RET padding, disjoint from other patch owners
and immutable fingerprint spans. Every closing RET has a16-byte predecessor
fingerprint; predecessor windows are disjoint from all patch writes, and the
original image has no raw absolute pointer or decoded relative control-flow
reference into these selected bytes. This is not a claim of a complete CFG
reconstruction. Adoption is part of the aggregate stopped-CPU
transaction; no particle payload, timestamp or velocity-domain backup is kept
on the host, and no new guest memory is allocated.

The bounded updater checks every active pointer before changing a node and
keeps the original snapshot-count/recycle order, terrain callback, strict
crossing predicates, material tests and splash factory. For dt=60/FPS it first
computes `v_next=project_0.15(v-gravity*dt)` in native velocity units, then uses
`p_next=p+v*dt-(v_next-v)*(1-dt)/2`. With no clipping this is the exact fractional
embedding of the authored Euler map `p_next=p+v; v_next=v-gravity`; at terminal
velocity it gives linear motion, without adding gravity that projection removed.
The true old position is retained for collision. Node velocities are published
after the original collision/splash/recycle side effects. These positions are
updated every selected game draw; their motion is not held at60Hz.

DDEF0's X/Z launch components come from current-minus-previous joint positions.
They are normalized to native units before the original horizontal cap and
allocator jitter. Vertical launch strength is preserved: it comes from contact
history, not a per-draw displacement. In particular DCDC0 returns the maximum
jointY over its history; `d=max(historyY)-ground+1`, the gate is `d>1.2`, vertical
launch after the authored half-scale is `.025+.003125*d`, and this stage's emitcount is
`trunc(64*(1+.125*d))`. First-crossing penetration does not determine the amount.
DCF90 has60 slots with59 live records. DCDC0 preserves its authored backward
scan beginning at the next-write cursor, including that stale-head slot; it
is not replaced by a generic rolling maximum. Its history and the authored ripple sprite
age use native60 opportunities from the saved Present counter. Sprite drawing
continues at the selected rate.

The original radial projection is nonlinear and not invertible. Applying it
more frequently preserves the physical0.15 cap, but it does not yield bit-exact
native trajectories for initially over-cap impulses. Actual i386 controls bound
one-second uncapped position/velocity error against a separate native60 reference
below0.0005/0.000005 world/native units. Sampled settled oblique clipping remains
below0.005/0.0002, and terminal downward motion remains within0.0005 of linear
motion. Adversarial initial speeds up to0.375 have a larger native projection-
phase discrepancy, bounded by0.14/0.0015 in the retained reference cases. This
is explicitly not an all-initial-state error theorem. Gameplay and actual spawn
velocity/lifetime qualification must retain these distinctions.

An independent phase sweep covers18,432 smooth foot arcs per target rate,
including expiry of the lookback. Away from the authored threshold, emission
count differs by at most one, vertical launch by0.0000562, and crossing by one
target vblank. Near `d=1.2`, discrete history sampling can change enablement;
those phase-sensitive cases are retained and reported. The90Hz opportunity
clock has alternating11.11/22.22ms sample gaps;120Hz's is uniform. No identical-
emission claim is made for arbitrarily threshold-tuned motion.

Tests execute the actual generated i386 code without game data, including
source restoration while suspended in height/history callbacks. Negative
controls remove the embedding, incorrectly scale vertical launch, or corrupt
the sampler. Optional original-XBE checks verify all helper/RET bytes and the
guarded native source identity. An optional private reference also executes
the original DCF90/DCDC0 at60/90/120 and checks every ring word, both cursors
and the maximum result against the independent model. Windows and AArch64 run the pure owner/transaction
controls; actual i386 helper execution runs on Linux x86. These checks do not
qualify physical gameplay, display smoothness or shader performance by themselves.

Private whole-core state15 captures cover three seconds each at OFF,90 and120.
All three begin with the same218 active particle records. Before recycling,
3,225/5,286/7,164 observations respectively match an independent uncapped
native Euler embedding, with maximum position error0.000033 and velocity
error0.000000114. Including later identified births gives9,514/19,737/32,235
observations, maximum errors0.000033/0.000000123, with no unexplained trajectory
mismatches. Stable high-rate nodes move each captured update: gravity advances
by2/3 native tick at90 and1/2 at120, rather than holding alternate positions.
The analyzer accounts for a stopped CPU between position and velocity stores
and skipped initial observation intervals. These actual cohorts never reached
the radial cap, so capped behavior is covered by the bounded CPU controls above.
Later contact emissions and pool occupancy differ across these free-running
actor trajectories; they do not prove identical emission decisions, visual
smoothness, ambient snowfall, or performance. The captures use an intrusive
private observer and are correctness diagnostics only.

The core ships only its own compiled helper bytes. The source and a bounded
reproducer are in `libretro/patches/`. Reproduction needs i386 GCC/ld, Capstone
and a private original XBE; it checks existing reservations and never silently
allocates new space. Compiler-output or helper changes require a save-compatibility,
provenance and execution audit before using `--write` or delivering a patch.
