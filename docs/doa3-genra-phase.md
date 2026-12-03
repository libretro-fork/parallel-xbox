# Genra arena texture-sheet timing

The two supplied Dec3 scenes have different owners. Stage4D's intro draws
36/49-frame sheets in149470/149590 using its unpaused stage clock. Actual
requestedOFF/90/120 runs all kept native60 and advanced479 times in8 seconds;
this authored cinematic needs no atlas patch.

Stage49 instead uses F0750 and raw visual clock86CD50. Its E9360 selector
assigns25 texture bindings:38/33/26-frame sheets use clock>>1 and a47-frame
sheet uses clock>>2. E9080 and EC8A0 share that raw clock for two further
sheet selectors. These are nominal30/15Hz artwork at native60 updates, not
new artwork for every unlocked frame. The supplied KO additionally advances
this source clock once per four callbacks: observed rates were approximately
15/22.5/30 source ticks per second atOFF/90/120. The correction preserves
that authored slowdown rather than forcing nominal30/15Hz during KO.

The retained owner uses the original writable visual-only86CD50 counter.
Its high bit identifies exact sixth-native ticks bounded below128,720,592;
six single five-byte clock loads decode that payload before the original
SAR/division/table lookup. A legacy positive counter keeps its existing phase
until the next genuine F07F0 increment seeds and advances6/4/3 ticks.
EE3D9 writes a realzero on new-cycle initialization, immediately exposingzero
before another draw or increment. Helpers remain through OFF/save/load, so
cadence changes never rescale accumulated history.

This field has no simulation reader: whole-XBE references are the six visual
loads, one increment, one zero store, and a pointer-end address comparison.
The constructor's XOR EBX atEE3CC and zero store are pinned. The LCM of the
selector periods76/66/52/188/56 is21,453,432 native ticks, so the sixth-tick
wrap preserves every selector. Typed counter checks apply only while the
active stage49 tuple gives this stage-local field its meaning.

The rejected first prototype stored phase in executable padding. Actual
candidateCPU evidence shows CPL0/CR0.WP1 and a bugcheck for its write to the
read-only6D7E8 page. Its gameplay captures are failure evidence, never
qualification. The replacement has no extra mutable storage and writes only
the existing writable clock. The execution fixture protects helper/source
pagesRX, keeps the counterRW, and rejects the previous text-store pattern.

Source and aggregate validation:

- Source/profile tests passed ASan/UBSan with a private original USA XBE,
  including source/helper corruption, mixed profiles, typed phase/seed bounds,
  retained OFF, and exact322-byte fresh packet. Portable ARM64 controls passed.
- `test-doa3-genra-execution.py` passed600 real i386 RXcode/RWcounter ABI/reset/wrap contexts,
  including GPRs, stack, exact original INC flags/carry and x87 preservation.
- Optional `test-doa3-genra-source-private.py --ram <private128MiBRAM>` executed
  the complete original E9360 with only its texture-binding API recorded:
  3,240 mixed-rate frames with actual frozen page permissions matched81,000 native-oracle bindings, including
  reset before another draw and LCM wrap. No game bytes are distributed.

The original source's rendered-sheet ownership was also checked with120
matched viewport readbacks: freezing E9360 changes the background flame
materials with all2,256 observed fields unchanged; freezing86CD50 changes
those and the foreground veil while only that observed field differs.
These intrusive diagnostics do not establish physical scanout or throughput.

The corrected RW-counter candidate built from377c0445958, SHA256
`844c9fbddf534f2ede5d018605f4335b45940256770717a15cec407f2626198d`,
completed separate eight-second read-only-observer runs:

| Request | Samples | Final native visual ticks | Guest Present advance |
| --- | ---: | ---: | ---: |
| OFF |480 |2903.000 |197 |
|90 |720 |2902.667 |273 |
|120 |960 |2902.000 |332 |

Both unlocked runs actually adopted the requested rate and established the
owned counter domain; the final visual-clock spread was one native tick.
This verifies progressing playback and bounded native-time agreement for
this supplied scene. It does not qualify candidate rendered images, radial
feedback, all particle physics/fades, fresh-round behavior, physical scanout,
or performance. Further lifecycle/rendered checks remain separate gates.

Remaining state38 limitation: its separate radial-feedback fade still advances
per draw. Original-source execution confirms different fade endpoints at the
same native-time horizon. The sheet-clock owner does not fix that effect; see
[the radial-feedback findings](doa3-radial-feedback.md) for the numerical proof
and required history-surface work. No all-effects completion is claimed.
