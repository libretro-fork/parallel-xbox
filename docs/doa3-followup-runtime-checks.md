# DOA3 followup runtime checks (2026-12-03)

These are intrusive private-asset diagnostics, not physical scanout or performance qualification. No private save or game asset is included.

## Announcer and transition samples

Fresh slot12 captures using source eb70909 at OFF/90/120 contain every loud reference chunk:18 for Get Ready and11 for Fight. Get Ready timing matches across the three captures. Fight starts28ms earlier at90 and42ms earlier at120 than native in this case. All ending chunks remain present; the reported intermittent omission was not reproduced. This scoped result does not close every transition or audio path.

Slot8 six-second captures retain matched scene-phase duration: phase2 lasts6 native callbacks/12 at120; phase3 lasts300/599; the remaining phase4 sample spans54/109. Callback boundary quantization accounts for partial endpoints. This is not a blanket qualification of all winner, replay or entrance phases.

## Movie restore repetition

The movie-specific observer restores the retained fresh-boot movie checkpoint. At the120 setting, all1096 sampled active-movie rows report native60 guest cadence.274 decoded pictures progress through273 consecutive clock increments of1000 without a skipped ID. The GPU recording contains the same211 consecutive distinct rendered images as the native reference, in order; four extra initial candidate images reflect recording start boundaries.

The general gameplay observer is not the movie observer. Two preliminary runs made with it are retained as inconclusive controls and excluded from movie qualification. A generic successful endpoint does not establish decoded movie coverage.

Image order and decoded clocks establish content progression in this cohort. They do not prove smooth physical presentation or resolve the intermittent stutter report across fresh boots, driver states and final combined builds.

## Remaining gates

Final combined source/build and gameplay checks remain required after the joint command/locomotion and cloth-owner changes. Existing shader cold-first-play regression remains BAD; no accepted pinned baseline or reference-hardware qualification is supplied by these diagnostics.

## Fresh-boot movie controls after delivery14a6a1f

Fresh native app-empty and app-warm boots each contain562 sampled decoded cue-clock events. The120 FPS fresh boot contains438 events over its shorter overlapping window. All three contain the same eight early cue-clock gaps, at exactly the same clock values; warm-cache and native payload rows match across all1540 callbacks. These observations do not support either an unlocked-FPS-specific skip or a cold-app-cache-only explanation. They do not prove physical presentation quality.

The120 FPS fresh boot GPU recording shares511 consecutive-distinct image matches with native, including one447-image exact block covering the movie sequence. Six extra early high-rate images occur in the initial boot portion. A separate120 FPS restore of the fresh native movie checkpoint shares all219 of its captured distinct images with the native recording, in the same order. Both post-checkpoint cohorts advance274 decoded pictures with273 clock increments of1000 and no gap.

A directed announcer request change at callback150 did not occur during high-rate voice playback: the intro remained native60 through callback200, then adopted90 at201. All18 GetReady and11 Fight chunks remain present, but this is not evidence that the announcer is correct during a high-rate GetReady phase. The mode4 cadence issue remains open and is being corrected separately.
