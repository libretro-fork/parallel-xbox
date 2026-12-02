# Lower Lost World water timing

The original USA executable advances the 41 by 41 wave field in the lower Lost World arena once per draw. At stock timing it computes the new velocity as `a*h + b*v + c*L(h)` and adds it to the surface height. Here `L(h)` is the sum of neighboring height differences. The native coefficients are approximately −0.00005, 0.995 and 0.01.

At 90 and 120 FPS the patch sets damping to `b^(60/fps)` and fits the other two coefficients to the native wave frequencies at Laplacian eigenvalues 0 and −6. Across 8,194 sampled modes, the maximum period error is 0.192% and the maximum damping error is 0.00105%. These are properties of the integrator. Ambient disturbances and fighter movement also affect the contour drawn during play.

On a rate change, the patch rescales velocity at all 1,681 points to preserve displacement per guest second. It preserves the current surface heights. It first verifies the arena, stage flag, coefficient values, field size, alignment and RAM mappings. Steady play requires no velocity conversion. Save states carry the coefficients and velocities in guest RAM, so an updated core can recognize and convert a restored field.

The ambient ripple interval is ten draws at native timing, fifteen at 90 FPS and twenty at 120 FPS. The game uses a shared stage counter to schedule these impulses. Changing rates can shift the first ripple by up to one interval. Subsequent ripples follow the stock interval of approximately one sixth of a second.

The timing and camera test suites cover the integration, including failed mappings, overlapping memory, nonfinite velocities, and restoration of the code operand used for ambient ripples. Run the tests from the checkout with the original USA executable available locally.

```sh
python3 libretro/tests/test-doa3-fps.py --xbe /path/to/default.xbe
python3 libretro/tests/test-doa3-camera.py . cc /path/to/default.xbe
```
