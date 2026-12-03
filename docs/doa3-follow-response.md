# DOA3 normal-follow response

The supported USA build's mode 1 camera uses nine scalar filter calls in
`0x297d0`. Each call moves a value toward a target using a deadzone, divisor
and maximum change per draw. These calls use the same parameters at every
guest refresh rate, so raising the refresh rate changes the camera response.

The guarded wrapper retains the native filter and its current state. For a
divisor in the verified finite range above one and through 64, it compares the original error after its
deadzone with the native clipping threshold. In the unclipped region it uses
`1 / (1 - (1 - 1 / divisor) ** timestep)` as the fractional-step divisor.
This composes to the original response for a stationary target while that
region remains active. The native maximum remains available, so the smaller
fractional response cannot acquire a new clipping condition. In the clipped
region the divisor is divided by the timestep and the maximum is multiplied
by the timestep. That preserves the original clipping threshold and movement
per unit of guest time. Cross-region and moving-target behavior requires
gameplay comparison.

Other camera modes and divisors outside that bounded domain enter the
original filter directly. The original guest's pure x87 exponent helper
computes the fractional response. No host math callback, guest heap allocation
or additional animation state is introduced.

The wrapper occupies twenty existing 15-byte alignment blocks following
returns. They avoid the other DOA3 timing helpers' reserved ranges. Nine call
operands select it at 90 and 120 FPS. OFF and native timing restore those
call operands. Installed helper code remains valid until image replacement,
including a guest paused within a helper. All destinations are reserved as
ordinary writable RAM before executable stores invalidate translated code.
Host cache state is invalidated on load, reset and title replacement. Code
operands and helper fingerprints establish ownership from guest RAM.

The focused test executes the real code-write wrapper across all mapping
failures, aliases, ROM/device/short mappings and fresh-load/OFF transitions.
Optional original-executable checks reject 650 independent code mutations.
A private freestanding i386 probe executes the actual generated guest wrapper
and original game filter. Two half steps match one native step, and three
two-thirds steps match two native steps in the unclipped region, for both
directions and several divisors and deadzones. It separately checks clipped
speed, stationary values and passthrough of scripted camera mode 3.
Whole-core moving-target gameplay qualification is pending for this candidate.

The first physical follow cohort exposed a refused high-rate request: one
64-byte identity span crossed a guest page, which the RAM-only reader correctly
rejects. Two 32-byte fingerprints now cover the same bytes. The public test
checks guard page boundaries, and the optional original-executable fixture
runs full identity validation through the actual production RAM reader before
code writes. The refused cohort is retained as failed qualification evidence.
