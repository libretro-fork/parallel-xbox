# DOA3 radial feedback: remaining timing limitation

This is a separate effect from the Genra texture-sheet clock. The supplied
Dec3 state38 has active screen-FX flag4, kind0, zoom about1.02, and the
three-update curve already at its endpoint. Its exit state is active:
alpha target216 follows the previously rendered alpha220. These fields bind
the investigation to an active effect, rather than only a possible constructor.
The exact earlier constructor caller is not recovered from this snapshot.

## Original source and controlled execution

`68590` updates the descriptor at492334 through `6B400`/`6B390` and callback
`67400`. Its elapsed integer advances by one unpaused draw. The callback
prepares byte alpha49238D and copies zoom49235C/360 to492364/368.
The exit path subtracts four from alpha target49238C per draw.
`64CD0` builds the full viewport quad; `675E0` crops its UVs around the centre.
The frozen zoom gives horizontal UV bounds7.0588169..712.9411621 over720 pixels.

Executing the complete original parameter-preparation path on the frozen RAM,
without graphics API stubs, gives this result at a corresponding24-native-update
horizon. The90/120 cases use36/48 draws respectively; this is a controlled
source execution, not a new physical-GPU timing measurement.

| Grid | Draw updates | Last rendered alpha | Next alpha target |
| --- | ---: | ---: | ---: |
|60 |24 |124 |120 |
|90 |36 |76 |72 |
|120 |48 |28 |24 |

Zoom and UV crop remain identical in all three cases. Thus the active fadeout
is draw-based and shortens at higher update rates. The Genra sheet patch does
not change this clock, fadeout, or feedback composition.

## Why a per-frame power adjustment is insufficient

The feedback pass combines a freshly rendered scene with a transformed history
image. A controlled CPU model used the source UV zoom, alpha220/255, bilinear
sampling, and fresh static/moving scene inputs on every draw. Scaling retention
and zoom by `60/fps` preserves their continuous scalar laws, but does not
reproduce the native discrete image: intermediate scene forcing, repeated
resampling, and8-bit color/alpha quantization change the result.

For example, after24 native updates the float changing-uniform case still has
mean absolute error0.0097422 at120 with the power adjustment; the moving-image
case differs by0.0004807. With8-bit rendering, the Gaussian-decay counterexample
has error0.0005425 with the adjustment versus0.0001800 without it. These are
controlled model results, not measured game image errors or a universal
perceptual ranking. They rule out calling that small adjustment image-equivalent.
A clock-only change likewise cannot normalize the repeated feedback transform.

## Concrete next implementation target

`67C10` obtains a surface through screen-FX object492328 offset70 and points
its texture at offset88 to that surface's data before drawing. The next step
is to establish the capture/update/retirement lifetime of this history surface.
An exact native-history design must keep the previous native-boundary history
unchanged while producing intermediate high-rate presentations, and commit the
original feedback operator only at native boundaries using the matching scene.

At120, native times align with alternate high-rate frames. At90, matching scene
sampling at intervening native times needs its own proof; merely gating a copy
cannot supply an image that was never rendered at that time. A separate writable
presentation target, or a proven available existing target, is needed so the
retained history is not overwritten. Every requested frame still needs a complete
fresh presentation. Ownership through the final GPU consumer, reset/load/device
transitions, and any bounded surface allocation must be established before code
changes. CPU readbacks, skipped draws, and a guessed alpha/zoom tweak are not an
accepted substitute.

No radial-feedback runtime patch is included in this delivery. Its fade and
history timing remain open. The scoped Genra sheet-clock qualification must not
be read as fixing all state38 visual effects.
