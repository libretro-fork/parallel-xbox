# DOA3 reversal and later-round timing follow-up

This work follows the USA reports about reversal framing, fast later-round Get
Ready/Fight messages and disappearing KO overlays. The original source and
private supplied states remain the reference; high-rate fallback is recorded
separately from actual unlocked execution.

## Round clocks

Later Get Ready cameras use the same mode 4 selector-zero update with a different
old script pointer. Admission now follows the update's verified contract rather
than one pointer literal. A separate retained reset hook preserves the owned
sixth-frame unit system when the complete camera object is zeroed and reused.

UI type 4 (Get Ready) previously captured 45/67/90 draws from its construction
rate. Type 20 (Fight) similarly captured 24/36/48. A native-rate transition could
construct either message before the selected high rate resumed. Get Ready now
owns 270 sixth-native ticks and Fight owns 144; the common store consumes 6/4/3
ticks at 60/90/120. The Get Ready fade uses the same units. The public KO helper
payload remains immutable; the new shared-store dispatcher delegates KO work to
that existing owner only when its complete epoch is owned.

The actual longer 90 Hz pre-Fight-fix run reached four intact KOs but reproduced
a fifth Fight message constructed with 23 remaining native ticks and consumed
at 90 Hz. Earlier Fight messages in that same run had 35 remaining ticks. This
is why checking only the first round missed the construction-rate mismatch.

## Reversal framing

The supplied slot33 can perform a paired defensive hold (397/398). At matched
move clocks, the original unlocked run accumulated extra stage-penetration
corrections through 8D180/8BDE0. The camera correctly followed the changed actor
root; scaling a camera delta would have hidden the physical discrepancy.

The new retained contact wrapper schedules this discrete geometric solve on
native action-clock opportunities for verified unit-speed, unfrozen group 6/11
pairs. Intermediate poses and rendering continue at the selected rate. It does
not scale penetration depths, alter combat input windows or retain a new clock.
Skipped solves clear their original temporary correction flags and preserve
the original postprocessing tail. Unsupported contexts call the original code.

A separate vector-VM correction handles the residual half-period before a new
curve is dispatched. Constructor interpolation phase and positive/zero wait
phase must agree. The original interpolation and local-to-world publication
remain in use; returning early from the vector function is incorrect because
its caller temporarily seeds the descriptor with a world-space value.

From-current constructors also inherit their old curve's native sample, rather
than its extra intermediate rendered view. For the verified type-2 inline-point
curve with the default camera matrix parent, the old native point is evaluated
through the original interpolation and matrix functions in a bounded 64-byte
stack workspace. The previous matrix owner is the camera's existing +6F0 field.
Only the constructor seed changes; intermediate rendered views remain intact.
Actor/joint-frame parents do not acquire this reconstruction from a pointer
heuristic.

At the reported reversal handoff (move clock 56), target error against the
matched stock capture falls from about 0.478 to 0.0016 world units. The small
initial offset is inherited from the preceding normal-follow camera: its high
capture enters from startup clock 11.5 rather than the native clock 11. It is
not a remaining curve-handoff error or a claim of exact pixel parity.

## Gameplay checks

The primary reversal runs at actual 120 throughout all 142 paired-hold samples,
with 66 matched native script-camera samples. A second input sampling phase
also executes the hold successfully. The Y+B throw case preserves its 68 native
script samples across 156 actual high-rate samples. These are value/correctness
captures, not host throughput or physical-display measurements.

The continuous 90 Hz run reaches five intact KO episodes and a sixth Get Ready
entry. The 120 Hz run reaches four intact KOs. Get Ready and Fight consume their
sixth-frame counters at the selected rate in later rounds. Repeated callback
observations are distinguished from new guest updates; callback counts alone
are not a latency or scanout result.

Late-round audio is checked from a shared checkpoint after the fourth KO, in
fresh processes at OFF/90/120. The initially active KO is excluded from complete
voice qualification. PCM acceptance and complete reference voice chunks are
checked separately from UI clock values. An earlier private capture exceeded
its 90-second PCM capacity; that failed attempt is retained and is not a pass.

## Ownership and qualification

Contact and vector-period code install only after the complete ordinary native
cleanup has become unchanged, including active water/snow velocity domains.
The 2,698-byte immutable contact/vector packet is separate from ordinary scene adoption. Every
source, proposed complete image, mapped destination and alias is checked before
stores. The existing byte ceiling below 8,192 bytes and 16,384-slot index are retained.

Rejected intermediate candidates are retained as diagnostic evidence: one
failed completed-frame source canonicalization and stayed at native cadence;
another bypassed vector publication and produced a visible camera jump. Neither
is a qualified unlocked result. Full caller behavior, actual adopted rate and
matched move clocks are checked together.

At 90, scripted mode 3 cameras retain the existing explicit native 60 fallback.
An apparently stock camera during that fallback does not qualify a sustained
90 Hz camera implementation. A rational90 Hz script/curve clock remains a
separate next target; the fallback policy is not removed by these fixes.

Shader/PSO cold-first-play remains BAD and reference-hardware performance
qualification remains unavailable. Correctness captures and CPU regression
checks do not establish physical scanout or cold-play recovery. The repeated
KO disappearance has not been reproduced in the recorded fresh-process runs;
intact observed KOs are evidence for those runs, not a universal absence claim.
