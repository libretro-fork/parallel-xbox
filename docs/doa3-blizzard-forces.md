# DOA3 Snow blizzard force clock

The USA Snow stage (0x44) has a distinct mode-1 blizzard updater at 0x145180.
Its XYZ integration already uses the selected frame step, but three conditional
velocity decrements originally run once per draw. At 90/120 FPS that makes the
wind acceleration reach terminal velocity 1.5/2 times as quickly.

This recipe retains native velocity units and native pre-kick terminal tests.
It schedules the original force opportunities on the verified Present phase,
while positions and drawing continue every high-rate update. X/Z kick before
movement; Y moves before its kick. At 90 FPS the middle draw crosses a native
force boundary, so an explicit half-step position bridge preserves that ordering.
New particles receive their original first force without a bridge. A dead,
bounded caller-stack byte carries that birth flag only across the three calls;
the original sine store overwrites it before subsequent source reads. No guest
persistent state or host per-frame writer is introduced.

The three six-byte FSUB instructions become single six-byte CS CALLs. Original
instruction end/return addresses remain valid. OFF restores all three original
instructions and retains complete immutable helper bodies, including the shared
terrain scope dependency, for suspended return paths. Native velocity units do
not require load/OFF rebasing. Transitions can begin with a partial native force
interval; they do not reconstruct an unknown pre-save fractional history.

## Evidence and limits

The actual user state30 is mode/preference 1, stage pair 0x4444, active stage
index (0x48E611) 1, and world auxiliary flag (0x8688F8) 0. These are distinct
fields. Frozen raw SHA256:
`f008bb7277b3c1c7c0e1b61ed6395f4bc8ac9f1e0c0fa29965af573698654b31`.
The original per-draw force defect was reproduced in all-rate two-second captures
on the published predecessor, including newly respawned and terminal particles.

The public tests execute the actual scattered packet and shared scope against
an independent x87 reference for 7,200 native/90/120 force, bridge and birth cases.
The original-XBE owner test checks helper/prefix/source corruption, high/native
restoration and retained-callee dependence. The bounded source reproducer
regenerates every helper byte from the supplied guest C in its fixed reservations.
Actual state30 all-owner mapping/alias/refusal tests pass at OFF/60/90/120.

Actual two-second user-state30 captures now pass at OFF/90/120 across all 145
particles: normal force, terminal holds, Y drift, 90 FPS bridge and126 authored
births in each run, with zero unclassified or mismatched pairs. Native OFF
matches the predecessor across 120 rows and 3,972 common fields. Saved RAM proves
complete force and terrain owners at high rates and original native sites at OFF.
This qualifies the supplied case, not physical scanout, throughput or every
nonlinear gameplay trajectory. The failed private one-shot weather fixture is
excluded; the real user state30 supersedes it.
