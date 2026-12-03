# DOA3 scoped radial-feedback timing

This feature treats the reported Genra KO feedback as a continuous visual
extension at 90/120 FPS. It preserves the native60 path, renders every requested
scene/composite, and keeps the existing two-buffer ownership. It does not
promise identical pixels at native boundaries: intermediate scene input,
resampling, and8-bit blending remain different at a higher draw cadence.

## Reported path and physical law

The frozen December 3 state 38 has stage 49 / KO phase 2, active screen-FX flag 4, object 0,
linear curve 0 with duration 3 and endpoints 0/1, zoom 1.02, alpha target 216 after
rendered 220, and exit state 2. The exact initiating constructor of that snapshot cannot be
recovered from that snapshot. Complete original `68590` execution shows a
real draw-based fade: over 24 native updates the final target is 120 at 60,
72 at 90, and 24 at 120. That isolated proof omits the live stage alpha setter;
the runtime observer separately confirms that setter is active.

`68840` calls `67C10`, whose mode 0 route through `6DD10` uses
CONSTANT_ALPHA / ONE_MINUS_CONSTANT_ALPHA. Its equation is
`Hnew = a * warp(Hold) + (1-a) * fresh_scene`.
The extension uses `a^(60/fps)` and `zoom^(60/fps)` on every high draw,
normalizing both history retention and fresh-scene weight. Source alpha is
bounded to 0..220: the sole setter `67210` caller is the Genra oscillator,
whose current 220 moves toward random targets 100..219. Arbitrary VM
constructors reset the elapsed clock and cannot inherit this epoch.

Nearest 8-bit retention has absolute coefficient error below0.5/255. Across
alpha 1..220 the largest relative log-decay error is 1.70% at 90 and 2.29% at 120;
no value rounds to 255. Alpha 254 is outside this scope. This is a stated
quantization limit, not a native-image equivalence claim. Powers use an
independent nearest-rounding x87 environment, with the entire incoming x87
state restored before the original draw/UV consumer. The90 exponent is formed
by integer2/3 division in extended precision.

## Ownership and lifetime

Only the verified fresh stage 49 / phase 2 / object 0 / linear 3 / normalizer 1.0 / blend 0 /
matched zoom 1.01 or 1.02/alpha target<=220 scope can start an epoch. Strength target 492374 must be 0
and auxiliary hold 492370 must be−1 or0. The original constructor clears elapsed but can leave an earlier rendered alpha
until the first callback. Fresh admission bounds the new target, not that stale
byte: the mandatory callback replaces it with 0..target before publishing the
owned epoch or drawing. Original constructor/onset CPU controls cover both known
zooms with stale rendered 254; alpha 240/254 and mixed/nearby fresh zooms stay
unowned. The elapsed word 492338 is proven
writable and stores the marker, exact sixth-tick elapsed, past-end state and
an independent draw residual. No mutable code padding or extra render target
is used.

Once marked, the curve wrapper decodes the clock across OFF, stage and phase
changes. It never lets a raw marker reach the native curve evaluator. The
pure original `6B400`/`6B390`/`67400` chain temporarily sees decoded elapsed
and duration 18; duration 3 and the packed epoch are restored before return.
The original callback still runs at every supported status. Curve time holds
while paused; the original draw-based exit fade continues, with its own
sixth-tick residual. Native 60 unowned descriptors tail the original call.

Structured reader inventory finds only the patched `685C3` route using
492334. The other `6B400` caller uses 491C28. Other `6B390` consumers use a
fixed HUD table and the disjoint16-record pool 4923C8. The marked-clock guard
bounds that pool capacity and nonempty base. Rendering methods `67C10` and
`67CF0` read surface/texture fields, not elapsed. Constructors and
`67F30`/`67F80`/`68500`/`68940` clear the epoch before any subsequent
curve evaluation. Some resetters change kind before the zero store; there is
no curve read or yield between them. Adoption occurs only after the complete
verified frame checkpoint. A transient saved reset context resumes its retained
code before any new domain adoption; its mixed fields are not normalized early.

The independent zoom setter can update both factors without resetting the
clock. Retained positive finite axes are normalized; if either axis is
nonpositive or nonfinite, the whole UV call follows its original behavior.
This does not invalidate clock units. The strength target has only constructor
writers. Therefore callback `67400` always writes auxiliary current 492378=0
before the auxiliary fade branch, even paused/past-end. A generic command's
transient current value need not be rejected. Hold 0 exits can clear active
flags while retaining the dormant valid epoch; a later constructor clears it.

The Genra alpha oscillator is a separate owner. It reuses the already-owned
visual clock's upcoming native opportunity, preserving the authored quarter-
rate KO pass. SDKPresent parity is unsuitable because that cadence aliases
with the four-callback update spacing. No high-rate scene draw is omitted.

## Validation and remaining qualification

`test-doa3-radial-execution.py` executes the actual scattered owned packets
under RX code/RW clock mappings without game assets. It covers curve elapsed
and pause, native/fractional fade phases, all 663 alpha/rate combinations,
zoom, unsupported axes, mixed 90/120/OFF and scene changes, stack/nonvolatile
registers, live x87 values and nondefault control word. Synthetic downstream
contracts are explicit; this is not GPU-image evidence.

`test-doa3-radial.py --xbe <original USA XBE>` adds complete source/profile
checks, installed Genra/oscillator combinations, exact immutable packet bound,
source/helper corruption refusals, disjoint-pool alias controls and retained
OFF clock typing. Linux ASan/UBSan and ARM64/qemu checks pass. The private
frozen-RAM source execution also runs the complete original parameter path
without graphics API stubs.

Read-only observation of the integrated candidate covers OFF/90/120 in the
original scene. All 517 marked 90 FPS samples and 690 marked 120 FPS samples
match the actual normalized quad alpha and UV parameters. Each cohort also
has 120 successful image readbacks. At a shared source clock, the KO overlay
and complete flame/radial scene remain visible; resampling differences are
expected and these images are not claimed to be pixel-identical.

Extended 90/120 runs include the return to native draws: quad alpha and UV
parameters return to native values, then the active flags and elapsed epoch
clear through the original exit/reset path. An active 120 FPS epoch saved at
callback 180 resumes in a fresh process without reseeding its clock, adopts
90 FPS, then adopts 120 FPS again. A separate transition to OFF restores the
native quad alpha and UV parameters. Both lifecycle captures contain 720
valid observed rows with no invalid owned clock schema.
Shader/PSO cold-first-play remains BAD/unqualified. No latency or throughput
improvement is claimed.
