# DOA3 unit-speed locomotion loops

This change is limited to verified USA retail battle controllers: actor 0 or 1, group 0, and primary/subaction pairs idle 0/0, forward walk 2/1, backward walk 6/2, crouch 330/23 and sustained run 336/22. Actor, animation and controller rates must all be one, with no active blend, freeze, delay or frame override. Other controllers and authored special speeds retain the original FTOL path. The short dash 9/3 bypasses this terminal path in its actual snapshot and is not qualified by these tests.

The native loop includes its final frame for a complete native tick. Original-controller CPU replay from actual native saved states gives these steady cycles:

| Controller | Native ticks | Previous 90/120 draws | Candidate 90/120 draws |
| --- | ---: | --- | --- |
| Forward walk | 30 | 44 / 58 | 45 / 60 |
| Idle | 473 | 708 / 944 | alternating 709–710 / 946 |
| Crouch | 30 | 44 / 58 | 45 / 60 |
| Sustained run | 30 | 44 / 58 | 45 / 60 |
| Backward walk | 29 | 42 / 56 | alternating 43�44 / 58 |

Backward walking uses a scripted reset that replaces the true cursor with frame 2 before the repeat initializer. At 90 Hz the joint command form observes the old final fractional pose before `0x92FC2` overwrites it. Only unit-speed 6/2, logical state 1, a consumed frame-2 override and matching current/pending motion can preserve that remainder. The native initializer then retains it. No command window, input edge or action-buffer threshold is widened by this correction.

The joint form reuses the guarded locomotion entry for the original five-byte CALL at `0x92F8B`. Unsupported paths, including combat groups 2/3 and authored nonunit speeds, enter the unchanged scoped command helper at `0x68931`. Complete historical command profiles remain readable. Generic legacy setters keep the prior command target; only the all-owner transaction can request the new form together with its helper and three locomotion CALL owners. A dangling new target, corrupted helper or mixed caller set is refused. The published first batch contained no locomotion helper format; earlier private locomotion prototypes are not supported public state formats.

Two original five-byte CALLs at 0x9107D and 0x910B9 retain their instruction and saved-return boundaries. Their rel32 operands select one retained wrapper. The terminal query converts `true_clock + timestep - 1` instead of allowing an integer rounding threshold to end the inclusive interval early. The sampler clamps duplicated x87 samples only for a verified zero-duration final constant curve: descriptor flag zero, equal segment start/end and zero duration. A segment start is not a clip end; clamping an ordinary intermediate segment would freeze interpolation.

The five-byte repeat CALL at 0x930B8 also retains its original return PC. The wrapper requires logical state −2, a request matching the current motion index and the pending motion index, a final constant curve, and a finite overshoot in `[0,timestep + native rounding epsilon)`. It duplicates the native cdecl arguments and calls the original initializer. It then adds only that overshoot to the native initialized true, pose and render clocks. New actions and fresh first steps use native initialization. This permits an odd-length idle loop to alternate 709 and 710 draws at 90 Hz instead of discarding half a draw every cycle.

The wrappers preserve GPRs, flags and x87 stack depth. All 169 variable-size helper fragments begin after an original RET and remain installed when callers return to OFF, so a suspended helper can finish after restoration. Source fingerprints cover the native controller, curve evaluator and FTOL; command-owned bytes are validated before canonicalization. Mixed helper/caller profiles are refused. Adoption contributes 172 bounded code intents (2,092 bytes) to the existing all-owner transaction and uses its mapping and alias preflight.

Ordinary CI uses only project-owned instructions and synthetic data. The execution fixture checks 31,680 tuple/actor/rate/path/scope cases, x87 values/depth, registers, flags and stack. Its synthetic native initializer restores the source CALL while a retained helper is suspended. Five mutations demonstrate sensitivity to terminal bias, stack balance, repeat carry, repeat provenance and scene scope. Portable plan tests cover native/high/OFF, retained helpers, partial canonicalization and 2,264 malformed-byte refusals. The source assembly is in `libretro/patches/doa3-locomotion-guest.S`; the source fixture rebuilds and compares every retained packet.

The production `slot25-joint-3b6d-backwalk-90-01` cohort confirms the backward-walk correction in the core. It restores the genuine native backward-walk state and holds left for 450 observed callbacks. Callback 32 is still native 60 Hz; callback 33 adopts 90 Hz with the exact two-thirds step and remains there for the other 449 samples. Every observed guest Present advances by one. Ten animation resets produce nine successive periods of 43, 44, 43, 44, 43, 44, 43, 44 and 43 draws, giving the native 29-tick duration over each complete two-loop pair. This qualifies this sustained backward-walk cohort at 90 Hz.

Gameplay validation of the other extended locomotion cases remains pending. This does not establish parity for every locomotion action, menu loop or renderer performance.

The final adoption check uses a separate full-image overlay after every owner has proposed its writes. Migration planners retain their scalar-only overlay so they continue to see old owner domains. Dirty probes and transactions validate the complete future source image before map reservation or guest writes; clean cached probes retain their existing path. The actual-RAM fixture rejects corrupted helper intents and mixed caller proposals without a store. This caught a draft allocation inside a command gate's surrounding identity window; those windows are now excluded from helper allocation.
