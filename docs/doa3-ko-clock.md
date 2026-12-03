# Dead or Alive 3 KO overlay clock

The authoritative reproduction is the user's USA slot33: leave inputs idle and
allow Gen Fu to KO Kasumi. On parent cf11aca the overlay is created with60
remaining ticks, then the global rate returns to90/120. The draw case subtracts
that native counter from the new global rate, starting at31/61 rather than1.
This shortens the90 animation and skips the120 animation.

The KO-only constructor, draw origin and eight authored curve keys use sixths
of a native frame. A guarded retained guest helper subtracts6/4/3 at60/90/120.
Other UI messages preserve their original counter store. The complete source
profile owns the domain, including restoration from saves; OFF during pending
or active KO keeps the sixth-unit profile until that message ends. Legacy live
KO adoption derives its construction rate from remaining plus elapsed, never
from the later global rate.

The owner requires at most138 write bytes. The combined camera/KO planner counts
both plans before publication and enforces the existing305-byte scene ceiling.
If native KO cleanup would overlap a first camera installation, one native
transaction completes cleanup before a later transaction installs the camera
clock. The8191-byte aggregate ceiling and16384-slot index remain unchanged.

Parent slot33 captures contain one coherent, normal-speed KO utterance at OFF,
90 and120, including its strong ending. Every offered audio frame was accepted.
The reported intermittent voice loss was not reproduced; quiet decay samples
remain masked by the mix. No speculative audio change is included.

Slot33 gameplay checks at90/120 show the overlay with its native duration:
remaining decreases by4/3 sixth-ticks per UI update. Switching OFF mid-KO keeps
the owned clock and decreases by6; its one mixed callback contains the final
high turn plus a native turn, with both Present increments accounted for.
Fresh-process120-to90 and OFF-toOFF owned-save restores finish at the expected
clock positions without a domain reset. The native OFF control matches all180
rows of1,947 sampled fields exactly against parent cf11aca. The combined
adoption fixture also exercises expired KO cleanup immediately before first
camera installation, including forward progress on the next transaction.

Candidate KO audio matches parent PCM byte-for-byte through1.008 seconds at90
and1.432 seconds at120, beyond the strong ending of the cue. OFF switching
preserves its coherent onset and ending. These captures do not reproduce the
reported intermittent voice loss, and no audio fix is claimed.

All861 retained helper intervals pass source, predecessor and overlap checks.
The existing cold-first-play shader regression remains BAD/unqualified; this
patch does not claim renderer recovery or physical scanout/audio qualification.


### Source execution checks

The public owned-instruction fixture executes 504 combinations of message kind,
rate, near-terminal remaining values and load/store forms. It checks registers,
flags, stack, x87, signed terminal results and both complete seven-byte loads.
Two deliberately wrong helpers fail. The bounded planner fixture passes 24
portable controls and 2,318 controls with the optional original executable;
ASan/UBSan and emulated ARM64 runs pass.

Commands: `python3 libretro/tests/test-doa3-ko-execution.py` and
`python3 libretro/tests/test-doa3-ko.py`; the latter optionally accepts
`--xbe /private/default.xbe`. The optional Unicorn probe
`python3 libretro/tests/test-doa3-ko-source-private.py --ram /private/original-33.ram`
requires a pristine KO source profile in a private 128 MiB physical RAM export.
It executes the complete original KO draw and curve code, stubbing only graphics
APIs to record glyph IDs, positions, scale and opacity. All 61 native samples
match their owned sixth-tick counterparts exactly. The old 120 FPS elapsed-61
case produces no glyphs. No game executable or state bytes are distributed.
