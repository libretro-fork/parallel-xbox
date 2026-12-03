# DOA3 unlocked FPS: incremental qualification

This historical first delivery improved the verified USA executable. It did not close the full
unlocked-FPS investigation. The option remains under Patch Manager as Unlocked
FPS, with OFF, 60, 90 and 120 values. High guest rates receive proportionate
instruction capacity; movies and selected scripted scenes retain native guest
timing while the frontend can continue at the selected rate.

Current supplied-case completion is recorded in [the final qualification](doa3-final-qualification.md).

## Tested scope

The reference parent is `493101fb5d0636721199cc5f8ceafa057e6fb01e`.
The delivered runtime follows private checkpoint `1ff0b72a8e0`, plus option-help
text and test/documentation corrections. The immutable gameplay DLL used for
the following capacity/input runs had SHA-256
`e2ed4d550b9ba327ef062261950955a305e221144c17b96bdcffacf089c3af4c`.
Private captures contain game data and are not distributed with the patch.

| Check | Evidence | Limit |
| --- | --- | --- |
| Supplied exercise moves | Soan and four subsequent exercises complete at both 90 and 120; all five completion marks advance and exercise index reaches 9 | Does not establish every command or controller-polling phase |
| Recovery inputs | At 120, native delays 18–21 succeed and 22–25 fail in both tested phases, matching OFF | Short staggered chords still have a polling-phase gap; some late 90-Hz inputs share a sampled history and remain accepted |
| Workload progress | The 120-Hz five-exercise capture advances exactly one guest Present for all 1,999 observed intervals | The 90-Hz capture has a few repeated/catch-up observations; these are correctness diagnostics, not throughput measurements |
| Character select | Preview clocks advance at native speed while poses update more frequently; initial blends complete instead of freezing | Further character-switch and load lifecycle coverage remains open |
| Camera and scene clocks | Guarded throw profiles, native title/entrance timing, timestep-based follow response, retained Get Ready/KO/winner wait helpers | Moving-target comparison is affected by an existing locomotion-loop boundary discrepancy; replay and wider scene coverage remain open |
| Ice Cave water | Independent same-forcing controls match the 1,305-node surface response, including identified in-flight solver observations | Stage 0x37 is ICE CAVE. This does not qualify the actual SNOW stage 0x44 |
| Ambient and strand owners | Verified aquarium, forest leaf, crowd, gust, storm/wisp and strand timing owners have source/ABI tests and scoped runtime comparisons | Does not establish all garments, weather or effects |
| Pending state restoration | Real VMState tests cover independent run/guest grids; a fresh-process pending-mode idle restore matches character/camera fields at 199 shared Present counters | Exact idle comparison does not certify every live scene or saved instruction |
| FMV | OFF and selected-120 recordings contain the same 211 consecutive distinct rendered images in the common interval; decoded clock sequences have no skipped picture IDs | Recording PTS and decoded progress do not prove physical display smoothness; intermittent playback remains open |
| Announcer | A 20-second 120-Hz capture retains all observed Get Ready and Fight voiced chunks | Fight starts about 42 ms earlier than the native comparison; intermittent cutoff remains open |

The newer short-chord grace experiments are excluded: although they recover the
tested short chords, a single button edge can also queue an unintended follow-up
move. They require a separate ownership fix and gameplay qualification before
delivery. The verified exercise improvements above do not depend on them.

## CPU regression coverage

Tests cover atomic all-owner mapping refusal, aliases, source corruption,
allocation-free checkpoint re-arming, main-fiber validation, retained x86
instruction/return boundaries, input-domain migration, joint blend ownership,
native strand ticks, scene clocks and wait helpers. The focused Linux ASan/UBSan
batch passes, including 12,565 cadence callbacks and 2,178 actual VMState stream
round trips. The wait helpers also pass 63,504 freestanding i386 execution cases.
ARM64/QEMU component checks are retained separately; source fingerprints using
the original executable are optional private controls, not bundled fixtures.

All 52 CPU shader regression tests pass, including corrected reruns. The initial
frame-completion test-fixture extraction failure and a shader-test harness
timeout were retained in the private ledger; corrected complete runs supersede
those attempts. Renderer/shader source is unchanged from the reference parent.

Useful public commands include:

```
python3 libretro/tests/test-doa3-fps.py
python3 libretro/tests/test-doa3-adoption.py
python3 libretro/tests/test-doa3-checkpoint.py
python3 libretro/tests/test-host-checkpoint.py
python3 libretro/tests/test-title-cadence.py . cc
python3 libretro/tests/test-title-cadence-state.py . cc
python3 libretro/tests/test-icount-publication.py . cc
python3 libretro/tests/test-doa3-wait-execution.py
```

## Open qualification

The existing shader cold-first-play regression remains **BAD / unqualified**.
No accepted pinned shader baseline is configured, and the required repeated
reference-hardware cold/warm delivery qualification is absent. Passing CPU tests
and unchanged renderer source do not establish renderer recovery or frame-time
improvement: increased guest work can change renderer workload. The diagnostic
captures are intrusive and do not prove physical scanout or performance.

Actual Snow falling flakes/deformation, moving hair/cloth, locomotion loop
boundaries, short-chord input parity and the intermittent movie/announcer reports
remain in the ongoing goal. Ice Cave contact/splash work is a separate candidate;
its later particle trajectory evidence is not part of this delivery.
