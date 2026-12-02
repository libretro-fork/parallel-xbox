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
