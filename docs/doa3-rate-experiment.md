# Dead or Alive 3 timing

The Patch Manager option targets the original USA executable (SHA-256
`e523dd15d0765899a43a1824c023e0219d129e9a8b41e8213e4e645755d2bfa3`).
Other builds can share the title ID. The core compares header and certificate
fields and fingerprints the relevant game code and command data before showing the option.

The game has separate fields for its nominal display rate, the round timer
divisor, desired and effective animation steps, and fractional pose sampling.
For 90 Hz the animation step is 2/3. For 120 Hz it is 1/2. Enabling fractional
sampling allows the game to blend adjacent poses. OFF restores the original
60 Hz game fields and the core's 60000/1001 Hz NTSC display timing.

Before each change, the core checks the writable guest RAM locations while the
guest CPU is stopped. It recognizes high-rate settings restored from a save and
the partial reset the game performs when changing scenes. Rate changes rescale
the elapsed ticks within the current second. When the game asks for ordinary
speed, the patch keeps the selected rate. A request for a special speed returns
control to the game.

The frontend must accept the requested refresh rate before the core applies the
guest changes. Both the timer and the amount of audio delivered per callback
track the negotiated rate. The audio sample rate stays at 48 kHz. A save with
high-rate timing includes an optional cadence section. Earlier native-timing
saves still load.

During Sofdec playback, the core restores the ordinary game timing fields and
runs guest vblank at 60000/1001 Hz. RetroArch keeps its negotiated rate and
48 kHz audio stream. The game signals the end of playback before the core
resumes the selected guest rate. Real-time fighter entrances use the normal
gameplay path unless the game requests a special speed. During battle, live combat and three identified Get Ready and KO script waits support high-rate rendering. The patch extends individual fiber sleeps to preserve the original wait duration. Other round-script paths, including replay, use native guest vblank.

Run `python3 libretro/tests/test-doa3-fps.py` for the standalone timing and
guard checks. The optional `--xbe PATH` also verifies the private original
executable and checks that mutations in the fingerprinted regions are rejected.

## Gameplay check

On Windows with Vulkan, an RTX 5090 and a 120 Hz display, a fresh-boot
Kasumi versus Hayate fight on the Beach stage produced the following results.
Each measurement compares consecutive callbacks during active combat.

| Target | Callback pairs | Guest presents | Pairs with changed bone rotations | Round timer ticks |
| --- | ---: | ---: | ---: | ---: |
| 90 | 3,533 | 3,533 | 3,533 | 3,533 |
| 120 | 3,381 | 3,380 | 3,379 | 3,380 |

The round timer retained the selected divisor throughout each combat sample.
Both runs reached the same 40 HP hit as the stock control and sampled
fractional character poses during play. Coverage is limited to this fight.
Some game logic counts simulation passes, including per-player action delays.
Exact move timing across the roster and every stage remains unverified.


## Stage identification and outstanding Snow reports

The authored USA stage-name table identifies0x37 as ICE CAVE: the ID at0x369448
is followed by pointer0x207058 to that literal. ID0x44 at0x3694B0 instead points
to0x206F80, SNOW. The state15 capture has stage pair0x4437 and area0 throughout;
its active owner is Ice Cave. Its cave/water scene,1,305-node surface and contact
particles therefore do not qualify the actual Snow area's falling flakes or
snow deformation. Those two user reports remain open pending separate causal
owner identification and native/high-rate qualification. Historical `snow`
filenames and symbols retain their existing spelling for compatibility; they
refer to the guarded0x37 owner, not evidence that0x44 has been fixed.

## Ice Cave ice animation

The six ice markers on verified USA Ice Cave stage0x37 select from 42 authored
asset frames. Their original phase increments once per guest draw. The patch
uses 252 phase units with steps of four at 90 FPS and three at 120 FPS, selecting
the authored frame by dividing the phase by six. Forward and replay cycles
retain the native duration, and switching between high rates preserves phase.
Disabling the option or leaving the stage restores the original code and
converts the saved phase back to the native domain.

Only verified codewords and the six fixed phase fields are changed. All mappings
are reserved as writable ordinary RAM before writing, and normal code writes
invalidate translated guest blocks. Reset and savestate load invalidate the
host rate cache. Tests cover each phase, both replay directions, rate changes,
restoration, malformed code and phases, and the x87 status/quotient ordering.
The optional original-XBE test checks all guarded bytes without distributing
an executable or save state. Physical gameplay qualification remains pending.


## Arena crowd timing

The verified USA stage41 crowd advances integer authored poses. Its ordinary
update path runs once per draw. At 90 and 120 FPS the patch uses the stage's
existing cadence counter to run its crowd and scenery clocks 60 times per guest
second. The crowd retains its authored poses while gameplay renders at the
selected rate. Pauses use the existing game flag. Disabling the patch or leaving
the stage restores the original code, including its original 0.3-speed path.

Six bounded operands are guarded by two function fingerprints. No animation
assets or retained guest pointers are changed. Tests measure the predicates
used by both paths over ten guest seconds at all initial cadence phases and
check every guarded byte in the optional private original-XBE fixture.
Physical runtime qualification of this candidate remains pending.


## Shared stage wind samples

In the verified USA shared normal-stage renderer, the native wind producer samples a gust and advances
its 32-entry history once per guest draw. At 120 FPS, the first 180 measured
vectors matched the native run bit for bit at the same callback index, confirming
a doubled sample rate over equal game time. Their magnitudes were unchanged.
The patch runs this producer at 60 samples per guest second while the game draws
at the selected rate. The getter retains its original native-sample lag units.
Wind forces use the existing samples between producer updates.

Small helpers occupy verified alignment padding after existing returns. They
read the existing SDK Present counter, whose producer and device owner are
verified. Auxiliary stage draws use the original producer. Stage19 baseline
traces have one wind sample per Present throughout all 179 native and 359
120-FPS callback pairs. No new guest state is introduced. Disabling the patch
or entering the authored special-speed path restores the caller. Inert helper code remains until
executable reload to keep preempted instruction pointers valid. The authored
0.3-speed path uses original code. Physical qualification of this replacement
candidate remains pending.


## Ice Cave water-surface deformation

Ice Cave stage0x37 uses the same discrete spring solver and native spring/damping
triple as the lower Lost World wave field. Its verified mesh has 1,305 nodes.
The patch reuses the established modal coefficients at 90 and 120 FPS and
converts stored displacement-per-turn velocities while retaining every current
height. The stage's contact/deformation code continues to apply its authored
height constraints. Geometry ownership includes the complete fixed-format mesh
header, node count and active stage/area, plus the solver caller and initializer.

The existing temporary mapped-page owner now accepts either verified point
count, 1,681 for lower Lost World water or 1,305 for Ice Cave water. All pages and coefficient storage are
reserved before writing, with overlapping, ROM, device and nonfinite velocity
sources refused. No mapped pointer survives the call. Disabling the option
restores a reachable Ice Cave water owner's native velocity domain and coefficients.
A cached owner is normalized when it becomes reachable again. These changes
use no renderer or audio data. Physical and source-independent full-grid
qualification remain pending.


## Storm visual scene time

The storm stage's scripted scenery reads an integer clock plus the game's
existing fractional field. The high-rate path advances that clock by the selected
elapsed frame step, retaining a fractional value for every draw. Auxiliary wind
history and this visual clock continue to use their separate authored routines.
The original 0.3-speed path and native option use the original clock code.

Three bounded helpers occupy verified return padding. The planner guards both
consumers and the source clock tail, declines malformed fraction domains and
restores the original source on OFF or stage exit. Tests execute the generated
x86 helper bytes on a native Linux i386 path for ten guest seconds at both rates
and five starting fractions, including a fraction left by the authored slow path.
Whole-core qualification of this candidate remains pending.

The wind-history gate also covers normal Ice Cave and Forest stage rendering through
the same source call. The regular E072D caller and auxiliary DFCF0 wrapper are
fingerprinted; the auxiliary draw retains its unconditional native producer.
Slot 15 and 17 baseline history/Present traces establish the shared call cadence;
physical candidate qualification for these stages remains pending.

## Ice Cave water contact and ambient disturbances

The contact sweep at DB960 tests the previous/current collision segments and
sets a grid height to native +1, -1 or -0.5. It does not integrate velocity;
these contact depths remain unchanged. The later F70F0 random quiet-node
branch is a separate ambient depression, not the footprint contact routine.
Its RNG is still drawn once per rendered update, but only two of three 90 Hz
or one of two 120 Hz draws can apply the depression. Its velocity settling
epsilon is scaled by the selected timestep because stored velocity uses that
domain. The height epsilon and depression depth remain in native world units.

The independent coefficient/rebase whole-core control matched all 1,305 heights
and velocities at every one of 270 90 Hz captures. At 120 Hz it matched all 360
height captures and 359 complete velocity captures; one capture caught the last
105 velocities during their update pass, then matched exactly on the next row.
These controls precede the ambient excitation correction and establish the
modal implementation, not complete footprint or ambient-motion qualification.
The ambient helper additionally executes on an actual i386 path in the public
fixture, preserving RNG count/register results and producing 600 accepted
opportunities in ten seconds at both unlocked rates.

Ice Cave modal and ambient normalizers are evaluated together before guest execution.
Either high-rate refusal restores native core scheduling and invokes both native
restoration paths without short-circuiting. A recognized modal grid can restore
its native coefficient/velocity domain even when the ambient source guard was
the reason for refusing high timing; its header, coefficients, bounds, finite
values and complete writable mappings remain mandatory.

## Forest intro wind wisps

Slot 17's visible background wisps were causally identified by suppressing only
150683 integration: 84,862 pixels changed beyond eight levels at callback 91,
while every sampled actor/camera field stayed equal throughout 120 callbacks.
The active owner is [90ECF8], with 43 timed records in the supplied snapshot.
It is independent of the hidden grid, the 100 ambient leaves and the separate
800-record special-sequence pool.

The patch gates adjacent 15040B emission and 150683 integration together at
native 60 ticks per game second, while 150B14 renders every selected high draw.
The integer keyframes, density, alpha damping and trajectories retain native
units. This preserves simulation speed; it does not interpolate new wisp poses
between native updates. The local .3 appearance parameter is retained. The
patch applies only to the verified Forest mode32 route and normal global
high-rate timestep; other phases restore the original calls. Small immutable
return-padding helpers use the saved SDK Present counter with its owner and
producer verified. No new data state or record layout is introduced.

The public fixture executes the generated i386 gate and proves 600 emission
and integration calls per ten seconds at both unlocked rates, for all 256
initial Present phases. Physical candidate speed qualification remains pending.

The adjacent-call splice retains the original second CALL at 152E34. Each helper
return unconditionally skips its five bytes, including rejected high ticks;
restoring OFF while a helper is suspended cannot execute the updater twice.
Immutable helpers also allow saved PCs inside either callee or at the second
original instruction to resume. The actual i386 fixture restores the complete
source while the emitter or updater is running, resumes accepted/rejected
helpers after OFF, and invokes a saved PC at 152E34 before/after installation.
A recreated old NOP-second-call/unadjusted-return control passes nominal phase
counts but fails the suspended-helper restoration check.

The storm clock splice replaces only its original six-byte INC with a six-byte
CS CALL. The original MOV at 10046D and POP ESI at 100477 remain instruction
boundaries under either source mode. Immutable helpers skip the original MOV
unconditionally through their saved return, so restoring OFF during a suspended
helper does not clear a retained fraction. Real i386 tests resume these saved
PC/stack shapes and reject the former source/tail layout after it passes nominal
clock arithmetic.

The ice selector now replaces only the original five-byte MOV ECX at F661C
with a same-size CALL into immutable return padding. All original downstream
DIV/status/stack/store/lookup instruction boundaries remain verbatim. The helper
preserves the fractional saved phase, moves the quotient before FNSTSW AX,
cleans its own return plus the original argument area and resumes directly at
the asset lookup. Actual i386 execution checks all252 high phases, native
phases, three comparison/parity cases and resuming a suspended high helper
after native RAM/source restoration. Changing a phase domain while an original
DIV/store frame is already live still requires adoption at the complete game
update boundary; halting at an arbitrary CPU instruction is insufficient.

The remaining crowd bypass uses a two-byte JMP to the next instruction in place
of its original two-byte conditional jump. Ice Cave's epsilon load uses a six-byte
CS CALL in place of its original six-byte FLD. Neither splice introduces an
intermediate one-byte NOP instruction that could become an invalid saved PC
after restoring native bytes.
