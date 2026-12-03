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
