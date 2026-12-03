# DOA3 December effects follow-up

This follow-up targets the guarded USA executable. All implementation headers
and embedded payload includes live in `patches/doa3`; tests and generators use
that location. Unsupported or mixed source identities are refused before
mutation. The existing 8191-byte transaction and 16384-entry index bounds are
unchanged; the complete immutable installation union is 7806 bytes.

## Correctness evidence

- Frozen slots 32, 33, 34, 35, 37, 38, 40 and 42 accept the complete proposed
  source image and reach high-rate adoption in the CPU fixture. This fixture
  does not simulate the game's scene-dependent native-rate policy.
- The earlier stage/cloth delivery has 24 runtime cloth captures. These check
  owner identity and finite sampled nodes, not every unsampled cloth node or
  exact per-row gate parity across Tag swaps.
- The additional 88-piece debris owner has 73,920 independent cross-rate
  record comparisons matching native state exactly at equal lifetime.
- Bubbles have 20,897 actual high-rate single-step position/velocity checks
  without errors. Acceleration changes remain on the authored lifetime-modulo-4
  boundary. Original guest-code CPU tests separately check the complete RNG,
  spawning, recurrence, expiry and renderer/publication paths.
- All 240 stock-rate images from the two debris/bubble cohorts match the
  published parent byte-for-byte; all 1080 image readbacks succeeded. High-rate
  images are intentionally not required to equal a different sampling grid.
- Genra's actual quad alpha and UV match their normalized values in all 517
  marked 90 FPS and 690 marked 120 FPS samples. Shared-clock images retain the
  KO overlay and complete radial scene. Longer captures restore native quad
  parameters and clear the active epoch through the original exit/reset path.
- An active 120 FPS save resumes in a fresh process, adopts 90 then 120 FPS,
  and preserves clock progression. Switching to OFF restores native alpha/UV.
- New oscillator/radial aggregate tests exercise 5372 missing-map/alias
  refusals, complete-overlay corruption, retained clocks and mixed-caller
  rejection under ASan/UBSan. Additional debris/bubble controls cover native
  staging and exact retained-caller repairs without helper/data writes.
- Packet-read tests retain every guarded byte, page admission and failure
  path, including cross-page and top-of-address-space boundaries. ARM64 and
  native sanitizer/execution checks pass. No guest payload or simulation
  recipe changes accompany the reader-call reductions.

The user reported no further KO recurrence and explicitly requested moving on;
the additional fresh Time Attack retest was stopped and unloaded cleanly.
This is not a new KO voice listening qualification.

## Timing and open qualification

A matched 24-run parent/candidate survey of slots 40/42 at 8x used real
PresentMon capture and zero readbacks, with no overlapping builds or tests.
It exposed an added CPU cost in slot 42. Coalescing same-page predecessor/body
reads and removing one already-validated dependency scan reduced that cost
without dropping source guards, caching payloads or changing guest time.

The subsequent 12-run 120 FPS comparison measured slot 42 median callback
times of 9.67–9.77 ms versus 9.55–9.66 ms in the matching parent runs. Its p99
was 12.11–12.22 ms versus approximately 14.08 ms. Slot 40 medians stayed near
8.25 ms. Native preparation fell from nine callbacks to five. Work reductions
and improved tails do not erase the remaining small median cost of the new
fresh validation; that remains an open performance item, not a blanket pass.

All 52 local shader/PSO CPU contracts pass. The shader runtime and regression
workflow are byte-identical to the parent. There is no pinned accepted shader
baseline or completed reference-hardware cold/warm recovery gate. Application
cache-empty runs can still use bundled seeds and uncontrolled driver caches.
OS presentation evidence does not establish physical scanout or shader-stall
causality. Cold-first-play smoothness remains **BAD/unqualified**.

## Separate future targets

- Slot 35's requested 90 FPS run remains at native guest cadence under the
  existing timed-camera fallback; it is not sustained guest-90 evidence.
- Large floor/slab geometry in that sequence and unrelated laboratory
  lightning have separate owners from the scoped debris and bubble fixes.
- Native 60 Hz simulation samples and authored sprite artwork remain native;
  interpolation would be a separate feature, with its own lifetime proof.
- Both parent and candidate exceed the 8.33 ms callback budget in the measured
  slot 42 scene. General CPU throughput and shader/PSO cold-play recovery
  remain separate optimization work.
