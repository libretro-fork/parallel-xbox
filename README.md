# ParaLLEl Xbox

ParaLLEl Xbox is a [libretro](https://www.libretro.com/) core of [xemu](https://xemu.app), the original Xbox emulator, for RetroArch and other libretro frontends. The core is `parallel_xbox_libretro`.

The emulator is upstream's: this repository follows [xemu-project/xemu](https://github.com/xemu-project/xemu) and adds the libretro frontend in `ui/libretro.c`. It holds the core only; upstream's standalone UI, packaging and CI are not part of it (the paths are listed in `.upstream-excluded`). The version the core reports is upstream's, with the upstream commit it is merged to (`upstream.version`). The core is currently on xemu 0.8.136-53, commit 478b4f4961 of 28 September 2026.

Video > Prepared Shaders (Restart) optionally prepares covered OpenGL shader
stages and complete pipeline tuples before gameplay. It is disabled by default:
preparation adds startup work, and generic shaders can cost more GPU time.
Restart RetroArch after changing it. Unsupported states and failed preparation
keep the ordinary renderer. See [coverage and qualification](docs/cold-first-play-recovery.md).
Video > Prepared Shaders (Vulkan, Restart) separately enables an experimental
shader-object draw route on compatible Vulkan devices and prepares covered
vertex, geometry and bounded float-2D fragment stages. Two additional startup-owned
stages serve masked color clears without creating a graphics pipeline for each
clear mask and attachment format. It is also disabled by default and requires restarting
RetroArch. Unsupported devices and failed startup preparation keep the ordinary
renderer. Uncovered fragment and geometry stages can still be created on demand;
allocation work and the broader cold-play stutter regression remain open.
In the qualified DOA3 boot-through-fight comparison, enabling it raised mean
fight callback time by 4.54% and boot maxima from about 67 ms to 303-305 ms.
It reduces covered compilation work; it is not yet a throughput or smoothness fix.

## Downloads

The core is built by libretro's buildbot for Windows and Linux (x86_64, aarch64), and is installed from RetroArch: Online Updater > Core Downloader. Every push to the `libretro` branch is also built in [Actions](https://github.com/libretro-fork/parallel-xbox/actions/workflows/libretro.yml), macOS (Apple Silicon, Intel) and Android (arm64-v8a, x86_64) included; the builds are the artifacts of a run, and downloading them needs a GitHub login.

- **Linux:** `parallel_xbox_libretro.so`; put it into RetroArch's `cores` folder. A glibc build, it does not load into a musl frontend.
- **macOS:** `parallel_xbox_libretro.dylib` and the folder `parallel_xbox_libretro_libs`; put both into RetroArch's `cores` folder.
- **Windows:** `parallel_xbox_libretro.dll`.
- **Android:** `parallel_xbox_libretro_android.so`, Android 10 or newer.

## Setup

Put these files into RetroArch's system directory, under `system/parallel-xbox/`:

| File | What it is |
|---|---|
| `mcpx_1.0.bin` | optional: the MCPX boot ROM, 512 bytes, MD5 `d49c52a4102f6df7bcf8d0617ac475ed`. When absent, an experimental MCPX 1.0 HLE boot path runs instead |
| `Complex_4627v1.03.bin` | the flash BIOS, a 1 MB or 256 KB image |
| `xbox_hdd.img` or `xbox_hdd.qcow2` | optional: the hard disk, a raw image or a qcow2 one. A qcow2 is read and written as it is, so standalone xemu and the core can share one. Without either, the core writes the ready-made image it carries, [xemu-dashboard](https://github.com/xemu-project/xemu-dashboard)'s (MIT, an unsigned dashboard and no Microsoft software), the same one xemu offers: as a raw `xbox_hdd.img` (8 GB, of which only the data takes space), or as `xbox_hdd.qcow2` on FAT32 and exFAT, which have no sparse files |

The boot ROM and the BIOS are Microsoft's and have to be dumped from your own console; see xemu's [required files](https://xemu.app/docs/required-files/). Other names and locations can be set in the core options. The EEPROM (`xbox_eeprom.bin`) is created in the same folder when it is missing.

The HLE fallback independently implements the boot ROM's documented Xcode and RC4 behavior; it contains no Microsoft ROM instructions. It targets MCPX 1.0 BIOSes such as the configured Complex 4627 image. It does not replace the flash BIOS or implement MCPX 1.1/FBL boot, and is not instruction-, timing-, or register-exact. A supplied boot ROM keeps the existing emulated-ROM path; a malformed or unreadable supplied file is reported as an error. See [implementation and testing notes](docs/mcpx-hle.md).

For Sega Chihiro games, these files go under `system/parallel-xbox/Chihiro/` (MAME's names; the Chihiro BIOS includes its boot code, and the hard disk is written as for an Xbox):

| File | What it is |
|---|---|
| `chihiro_xbox_bios.bin` | the Chihiro BIOS, 512 KB |
| `fpr21042_m29w160et.bin` | the media board's flash, 2 MB |
| `ic10_g24lc64.bin`, `pc20_g24lc64.bin`, `ic11_24lc024.bin` | the EEPROMs of the I/O boards and the baseboard |
| `ver1305.bin` | optional: the network board's firmware, for linked cabinets |

## Content

Xbox games as `.iso` or `.xiso` (xemu's XISO format, as made by extract-xiso), or self-contained cooked DVD `.chd` images with 2048-byte units. CHDs with CD track tables or external parents are rejected; the Xbox game partition is located in decoded logical data. Sega Chihiro games as `.bin` netboot images, as made by [Chihiro-netboot](https://github.com/Tovarichtch/chihiro-netboot): an image that is not an Xbox disc boots a Chihiro. The machine is built once per RetroArch start: to play a Chihiro game after an Xbox one, or the other way round, restart RetroArch. Another Chihiro game loads into the same machine, unless it is larger than the media board memory the first one was given (Gundam needs 1024 MB, the others fit 512 MB): then restart RetroArch. Chihiro games start in free play (Sega Chihiro > Free Play); with it off, Select inserts a coin.

For DOA2 Ultimate's long initial black screen and Otogi's startup, see [game startup checks](docs/game-startup.md). Runtime Disc-check Compatibility lets Otogi start from an unmodified image with Complex 4627; the offline preparation utility remains optional. The [PR #1659 audit](docs/xdvd-pr1659-audit.md) explains the signed-disc authentication requirements and the runtime fallback.

## Chihiro controls

The cabinet's controls are on RetroArch's pads, by the game:

| | |
|---|---|
| Every game | Start = Start, Select = coin, L3 = service, R3 = test; player 2's Start and Select on port 2 |
| Gun games (House of the Dead III, Virtua Cop 3, Ghost Squad) | Sega Chihiro > Light Gun Aim on Analog Stick (the default): aim with the left stick or D-pad; trigger = R2, the gun's button = L2, pedal or fire rate = L, off the screen = R. On Mouse: aim with the mouse (or RetroArch's light gun) on the player's port; trigger = left button (gun trigger), the gun's button - House of the Dead III's pump reload, Virtua Cop 3's change weapon, Ghost Squad's action - = right button (gun Aux A), Virtua Cop 3's pedal and Ghost Squad's fire rate = middle button (gun Aux B), off the screen = gun Reload. Ghost Squad's card = X. Each player's aim is drawn over the picture, player 1 red and player 2 blue (Sega Chihiro > Crosshair) |
| Driving games (Crazy Taxi, OutRun 2, Maximum Tune) | steer = left stick or D-pad, gas = R2, brake = L2; OutRun 2: R/L = shift up/down, Y = view; Crazy Taxi: R = drive, L = reverse, B = jump; Maximum Tune: R/L = shift up/down, Y = view, A = intrude, X = card |
| Ollie King | swing = left stick or D-pad left/right, board front/rear = up/down, L/R = grabs |
| Gundam | left stick or D-pad = left stick, L2/L = its trigger/button; right stick = right stick, R2/R = its trigger/button; B = pedal, X = card |

The driving games' force feedback (OutRun 2, Maximum Tune) can rumble port 1's pad: Sega Chihiro > Force Feedback Rumble, at 100% by default (off in standalone), from 25 to 200% or off. A pad gives the knocks and vibrations; the wheel's centering and weight have nothing to act on. Controls > Rumble (Player 1) and (Player 2) turn a player's rumble off altogether, and Controls > Analog Dead Zone sets how far each player's sticks can move before the game sees it (10% by default).

## Timing and sound

At the default display rate, each frame RetroArch asks for is one frame of the Xbox's time, 1001/60 ms (NTSC, 59.94 frames a second), and comes with exactly that frame's sound, 800 or 801 samples at 48 kHz. Between frames the Xbox stands still, so RetroArch's pause, menu, fast-forward and slow motion are the game's; fast-forward goes as fast as the host runs the game. The Xbox's time is counted in the instructions its CPU runs (1.977 ns each, a Pentium III's pace on game code), rather than elapsed host time; the frontend frame budget is independent of host speed. Waiting costs nothing: a verified kernel idle loop or a tight loop polling an unchanged device register is a wait, including a poll that stores its value on the stack; store-free computation and read-only scans keep running at their instruction budget; the Xbox's time moves on to the next event. The GPU draws alongside the CPU, as on the console, and each frame goes to RetroArch once the GPU has drawn it. Waiting for host GPU or disk completion does not advance the instruction clock; the frontend controls real-time pacing. The RTC and Chihiro calendars start at 2000-01-01 UTC and advance with guest time. Legacy states restore their saved calendar second and rearm RTC timers; their old format did not save the subsecond host-clock snapshot. New states preserve the virtual-clock phase. Audio > Audio Volume scales the sound before it goes to RetroArch.

For the original USA release of Dead or Alive 3, **Patch Manager > Unlocked FPS** offers **OFF**, **60**, **90** and **120**. OFF uses the original NTSC timing. The numeric choices request that display frequency from the frontend. The higher rates also adjust the game's round timer and character animation step. Encoded movies retain their source frame rate. Get Ready and KO waits can render at the selected rate while retaining their original duration. Replays use native game timing.

That release also offers **Patch Manager > Fast I/O**, enabled by default with either 64 MB or 128 MB System Memory. It uses the game's DVD archive path instead of copying its three archives to the HDD at startup. OFF restores the original HDD caching path. Restart content after changing it.

With Vulkan and Expansion RAM enabled at 128 MB, Fast I/O also supports verified main-motion reads during Time Attack Tag loading from a mapped RAW ISO or asynchronously decoded CHD. It copies into the existing upper-memory bank immediately before the game's original motion fixup, retaining the native loading yield. CHD uses at most two existing decoder request buffers; incomplete reads use the native read path. This adds no asset cache or RAM reservation. Unsupported reads, changed media and unavailable owners also use the native path. See [motion loading ownership and measurements](docs/doa3-ready-motion.md). Controlled warm RAW loading measurements are recorded there; CHD loading gains, callback latency, full-transition and cold-first-play performance remain unqualified.

With **System > System Memory** set to **128 MB**, **Patch Manager > Enable Expansion RAM** offers **Auto** (default) or **OFF**. For the supported original USA build and kernel, Auto relocates four character motion buffers into 8 MiB of upper RAM, recovering 8 MiB for ordinary game allocations. This works with RAW ISO and CHD independently of Fast I/O. One additional bounded slot retains a verified motion asset when another character bank requests the same source; the game reads directly into its final owner and each bank keeps its own mutable index. The coupled motion allocation is `0x9B3000` bytes (four 2 MiB banks, a `0x1B2000` payload slot and one metadata page), with no eviction during the session. With Fast I/O enabled, CHD also uses the existing 16 MiB asset-sector working set plus 64 KiB metadata; RAW keeps its mapped source without a duplicate sector cache. The guarded in-memory extension changes neither BIOS/disc files nor ordinary kernel/GPU allocation policy. Restart content after changing the option. New retained-motion states use outer version 4 and attest allocation owners, metadata and the reconstructed source payload before resuming. Older version 3 states keep their 8 MiB motion layout with retention inactive until reset; earlier native/cache states retain their existing formats and load without relocating live buffers. Loading latency, FPS and cold-first-play performance remain unqualified. See [motion buffer ownership](docs/doa3-motion-bank-prototype.md), [the cache design](docs/doa3-expansion-sector-cache.md) and [upper-memory ownership](docs/doa3-kernel-upper.md).

For the qualified USA release of Ninja Gaiden Black, **Patch Manager > Fast I/O Enhancements (Restart Content)** is enabled by default. It validates the original DVD archives and uses the game's native DVD readers while bypassing bulk HDD installation. Custom Z/T paths retain native behavior. Start skips supported story, gallery and scripted FMVs through native cleanup; first-view story movies retain the original short input delay. OFF on a fresh content boot restores HDD caching and native movie controls; unsupported executable/media layouts keep native behavior. No additional RAM or host asset cache is required. A limited fresh-boot chapter-one smoke passed; full-game and loading-time gains remain unqualified. See [source qualification and ownership](docs/ngb-fast-io.md).

Ninja Gaiden Black > Enable Expansion RAM (Restart Content) uses a verified native upper-memory common-motion allocation on the supported USA revision, freeing 700 KiB of the normal game bank. It defaults to Auto with System Memory set to 128 MB; OFF and 64 MB retain native placement. It works independently of Fast I/O and avoids duplicating mapped raw ISO data into another payload cache. Vulkan supports content restart; OpenGL retains the existing full frontend process restart requirement for content reload. Turning Auto off after an allocated session retires its motion owner while truthfully retaining empty kernel bookkeeping in a version 6 state. Fresh OFF boots remain native version 1; OFF cannot load allocated asset states. [Qualification and ownership details](docs/ngb-expansion-ram.md).

For the USA release of Ninja Gaiden Black, **Patch Manager > Unlocked FPS (Experimental)** offers **OFF**, **90** and **120**. The game was built to run at more than one rate: it scales what a run of its logic moves by a speed, and the option sets that speed for the rate asked for and runs the console's vertical blank at it. Animation, movement and everything the game times in seconds keep their pace; so do the ticks of a character's motion and the freeze of a hit, which the game counts in whole runs. The pads are read and each character's action is run 60 times a second as the game has them, so the moment a jump leaves the ground, the hits of a combo and the windows for the next press are the ones of 60; a motion that carries the character along (up a wall, along it) and a fall keep their path. Cutscenes and the game's scripted events (enemies coming in) are stepped 60 times a second, so a cutscene's cuts stay with its voices. Enemies that ride in along a laid-out path end on the ground. A level's opening shot (the camera on a laid-out path) lasts as long as at 60. The essence counter's flash keeps its size and length, a prompt for a button stays up with its words, menus, the map, messages and the game over screen run as at 60 (drawn steadily, a held direction repeating as fast), his death takes as long to the game over screen, an enemy goes from one motion to its next without a frame of waiting between, how long a press is remembered, a button counts as held and a turn of the stick may take are as at 60, the HUD pulses as fast, a body does not slide on down stairs, a boss flies to her place as fast, what an enemy counts in frames before its next move is counted in sixtieths, a long fall ends at the same speed, an enemy's grab ends when the enemy lets go, the right stick turns the camera as fast as at 60, a level's moving obstacles keep their pace, bats fly about as fast as at 60, arrows fly as fast as at 60, and cutscenes are played as the game plays them, 60 pictures a second. Known not to be right yet: and other counters the game keeps in whole runs: `docs/ngb-unlocked-fps.md` has what is done, what is known not to be and how the rest is found. The option is shown while the game runs, takes effect at once and can be changed during play; a state saved at one rate loads with any setting.

**Video > Skip Redundant Render State (Restart)**, off by default, is a performance option for games that set the same Direct3D state over and over. It is not tied to a title: it acts on the Xbox SDK's own Direct3D 8 library, which most games of the console are linked with. The XDK's Direct3D 8 library copies every material and transform it is given and marks it changed, whether or not it is the value the device already has; a game that sets its material before each of several hundred draws a frame has the library work out the lighting and send the state to the GPU again each time. With the option on, the core rewrites the heads of `D3DDevice_SetMaterial` (and its like) and `D3DDevice_SetTransform` in the game's memory when the game starts: they compare first, and copy and mark only from the first word that differs. The rewritten code occupies the bytes of the original, is found by its exact instructions wherever the game's linker put the library (XDK 3911 to 5849, the standard library; the link-time-optimised one is not touched, nor any game without these functions), and is executed by the game itself, so it behaves the same under either CPU core and costs nothing when the option is off. Dead or Alive 3 in a fight sends 21% fewer command words to the GPU with it (35% not counting index data), Dead or Alive Xtreme Beach Volleyball 15 to 20%, Dead or Alive 2 Ultimate 10%; the picture is the same to the byte where it was compared (Dead or Alive 3, Dead or Alive 2 Ultimate, software renderer). The emulation thread's own gain is small (about 2% in Dead or Alive 3); how much the GPU thread gains on a real GPU has not been measured. A save state keeps the code it was made with: the option takes effect when a game starts.

Housekeeping timers use a runtime-only service clock advanced exactly once per active `retro_run`, with the same NTSC fraction as the guest frame budget. Pausing frontend calls stops this clock; loading a guest state does not rewind it. Socket polling waits for readiness notifications rather than sleeping for emulated timer deadlines. Positive polling durations check readiness immediately; they never arm a host timer. GPU report readiness checks yield and retry without a timed polling interval. Thread waits use fixed iteration counts instead of host-time calibration or hardware deadline spins. The core does not read or calibrate host timestamps.

## CPU core

Core Options > System > CPU Core (Restart) chooses how the game's x86 code is run. **Recompiler**, the default, is xemu's own translator (QEMU's TCG), on every host. **Direct x86 (Experimental)**, on x86-64 Linux and Windows hosts, runs the game's code as its own instructions, re-encoded for 64-bit mode: the game's registers and flags stay in the host's between blocks, the game's memory is mapped by the host's MMU instead of being looked up for each access, and x87, MMX and SSE instructions run on the host's own floating-point state, which is the game's for as long as such code runs. The string instructions and divisions are the host's too. The recompiler keeps the rest, an instruction or a block at a time: privileged instructions, a few of floating point's (the ones that load or store the whole state), and any access that reaches a device, a page the renderer or the audio processor watches, or a page fault of the game's. The Xbox's time is counted in instructions under both. Floating point under Direct x86 is the processor's; the recompiler's is that with Hard FPU off, and each test ROM gives the same memory and sound under either core then (`libretro/tests/run.sh`; `docs/direct-cpu-core.md` lists the three ROMs in which Hard FPU shows). In a fight of Dead or Alive 3 the emulation thread takes 0.80 of the time it takes under the recompiler.

It needs Linux, or Windows 10 1803 or newer; elsewhere, and on other processors, the option is absent or the recompiler is used and the log says why. Restart RetroArch after changing it. It is experimental: it has been run against the processor itself instruction by instruction (`libretro/tests/test-xd-translate.py`) and against the recompiler on the test ROMs, on Linux; it has been through one game (Dead or Alive 3, to its menus, on Linux), and the Windows path has only been built. Integer-heavy code runs in about 0.58 of the recompiler's time on the test workload; floating-point code is left to the recompiler, and in Dead or Alive 3 the two cores take the same time (measured with the draw calls left out: 48.5 s and 48.6 s for 4,500 frames): the game's own code is a third of the emulation thread's time and mostly floating point. `docs/direct-cpu-core.md` has the profile. With `XEMU_XD_STATS` set in the environment, the core logs what it ran directly when the machine stops.

## Video

Core Options > Video > Force Texture LOD0 (Restart) forces the largest texture level in both renderers. Compatible GPU render textures retain internal resolution; Vulkan also preserves GPU faces of eligible mixed RAM/GPU cubemaps at that resolution, expanding only the RAM faces on the GPU. Compatible Vulkan 2D surfaces are sampled directly without a texture copy. Byte-reinterpreted aliases, depth and incompatible layouts retain their existing fallback. It is disabled by default and can increase shimmering; restart content to apply.

S3TC textures keep native compressed storage when supported. Larger fallback textures can decode into final GPU images on hardware GL 4.3 (volumes) or Vulkan (2D, cube and volume textures); small textures, older GL and software renderers retain CPU decoding.

Core Options > Video > High Resolution Depth Textures (Restart) preserves internal resolution when OpenGL or Vulkan converts GPU-rendered depth surfaces into sampled textures. It can sharpen depth-based shadows, as verified in Ninja Gaiden Black, but also affects other depth-reading effects; games relying on precise native comparisons may render differently. It is disabled by default, has no effect at 1x, and is independent of Force Texture LOD0. Enabling can increase GPU conversion work and memory use. Disabled adds no draw-time option checks; neither mode adds shader or pipeline variants. Restart content to apply. Vulkan can sample eligible GPU-rendered D16 surfaces directly, avoiding conversion storage and copies in either mode at 1x, and at higher scales when native shrinking is not required. Other depth formats and unsupported sampling cases keep their existing conversion paths. OpenGL surface snapshots also skip the initial guest-RAM upload on texture cache misses, since the converter supplies the complete image.

Core Options > Video > Force Quality Filtering (Restart) independently requests up to 16x anisotropic filtering on wrapping or mirrored, linearly filtered 2D color textures, capped by device support. Point/depth sampling, G8B8 data, cubemaps, clamped/bordered textures and unsupported formats retain game filtering to avoid changing data sampling or widening footprints across seams. Texture address modes remain unchanged. It is disabled by default; restart content to apply. The core cannot infer internal tile boundaries in a wrapping texture atlas, so such game-specific layouts still need visual validation.

Above native resolution, eligible depth-disabled 2D color rectangles with matched fixed-mip filtering constrain texture sampling to their native pixel-center range, reducing atlas-edge seams while retaining linear filtering. Rotated geometry, varying depth, varying projective texture coordinates and special texture paths retain their existing behavior. This does not snap all screen geometry or remove every possible seam.

Guest RGB gamma ramps are applied automatically during presentation in both renderers, after video overlay composition. Game brightness settings and gamma fades need no core option. Neutral ramps bypass the lookup.

Core Options > Video > Graphics API defaults to Auto: the core renders with the API of RetroArch's video driver (`vulkan`, `glcore`, `metal` on macOS, or `d3d11`, `d3d12` and `d3d9_hlsl` on Windows), and with Vulkan when the driver is another one. Choosing an API there instead makes RetroArch switch to that driver. Vulkan requires frontend device negotiation (v1 or v2); frontends without it should use `glcore`. Display images stay on the negotiated device, with no cross-device import fallback. The Direct3D 11 renderer (Windows) is a first one, without the quality options and the prepared-shader paths of the other two; see [docs/direct3d11-renderer.md](docs/direct3d11-renderer.md). The Direct3D 9 renderer is that one again for hardware with no Direct3D 11 (shader model 3); see [docs/direct3d9-renderer.md](docs/direct3d9-renderer.md). On Android it is Vulkan only. On macOS it is Metal with RetroArch's `metal` driver (new, and not yet run on a Mac: see [docs/metal-renderer.md](docs/metal-renderer.md)) and OpenGL with `glcore`; MoltenVK has no geometry shaders, which xemu's Vulkan renderer needs.

## Building

With GNU make alone: the tree has no meson, ninja or python build. `make` builds the core for
the system it runs on, in the source tree; `make DEBUG=1` builds it
unoptimized with debug information. Nothing is downloaded: the APU DSP's
JIT is the core's own (`hw/xbox/mcpx/apu/dsp/jit`).

**Windows**, in MSYS2's MINGW64 shell, with only the compiler installed:

```
pacman -S --needed git make mingw-w64-x86_64-gcc
git clone https://github.com/WizzardSK/xemu-libretro.git
cd xemu-libretro
make -j$(nproc)
```

The core uses libretro-common GL dispatch on Windows; libslirp is built from
source in `deps/` (`deps/README.md`), and
`parallel_xbox_libretro.dll` needs only Windows' own DLLs. From Linux:
`make platform=win CROSS_PREFIX=x86_64-w64-mingw32-` with MinGW-w64.

**Linux** (x86_64, aarch64), with libepoxy from the system:

```
sudo apt install build-essential pkg-config libepoxy-dev curl
make -j$(nproc)
```

**macOS** (arm64, x86_64), with Xcode's command line tools and the
libraries upstream xemu's build takes from MacPorts:

```
brew install pkgconf
pip3 install requests
python3 scripts/download-macos-libs.py arm64
PKG_CONFIG_LIBDIR=$PWD/macos-libs/arm64/opt/local/lib/pkgconfig make -j$(sysctl -n hw.ncpu)
```

For an Intel Mac's core, `x86_64` in place of `arm64`, and `ARCH=x86_64` to
`make`. The libraries are dylibs: the CI workflow puts them in
`parallel_xbox_libretro_libs` next to the core, with their paths pointed
there.

What QEMU's build generates is pregenerated in `libretro/gen` (its README).
GLib is not linked: QEMU and libslirp are built on the core's own
`libretro/glib` compatibility subset on libretro-common. Unused tree, datalist,
mapped-file, date-object, timer and process-launch services are omitted.

**Android** (arm64-v8a, x86_64), with the Android NDK and nothing else
(every library the core links is built from `deps/`):

```
make -j$(nproc) platform=android NDK=/path/to/android-ndk ANDROID_ABI=arm64-v8a
```

`ANDROID_ABI=x86_64` for the x86_64 core. It is
`parallel_xbox_libretro_android.so`, for Android 10 or newer.

## License

GPL-2.0, as xemu and QEMU. See [LICENSE](LICENSE).

Block completion regression tests (`libretro/tests/test-block-completion.py`) exercise
production request and drain functions with a modeled bottom-half scheduler. They
cover nested drain/cancel callbacks, callback-submitted work, slot retention and
balanced counters; backend destruction and media I/O are outside this model.

### Vulkan memory reservations

The Vulkan heap reserves its backing and metadata at renderer
startup, then normally suballocates and reuses that capacity without growing or
mapping new blocks. If an image cannot fit, completed cached resources are
reclaimed first, then overflow backing is allowed instead of treating the
reservation as a fatal limit. Empty overflow blocks are released. Host and device buffer reservations are
computed from the actual startup buffers' Vulkan requirements, including both
staging sets and vertex arenas. There is no guessed host-memory padding.
Conversion buffers retain min(32 MiB * scale^2, 800 MiB) each. Host memory
prefers CPU caching, with noncoherent flush/invalidate ranges isolated by atom.

The optimal-image reservation is max(128 MiB, 32 MiB * scale^2):
128 MiB at 1x/2x, 512 MiB at 4x, and 2 GiB at 8x. Cold boot temporarily
keeps boot render targets alongside game targets; NGB startup reached about
1.46 GiB of live image backing at 8x. Retired image objects can release their
spans under pressure;
unfinished GPU resources cannot be reclaimed. Capacity exhaustion, fragmentation,
incompatible memory types and driver-required dedicated images can use overflow
backing after reclamation; no new GPU wait or readback is added. Raising resolution beyond the startup reservation requires restarting.
The existing imported/exported memory and display-image allocation paths are
separate from this heap; fixed heap backing is not a blanket guarantee that no
Vulkan allocation can ever occur on a display-size change.

Guest main RAM and NV2A RAM already share one backing allocation. With
`VK_EXT_external_memory_host`, compatible systems expose those same pages as a
Vulkan buffer for direct texture uploads, GPU conversions and surface downloads.
This does not make upscaled/optimal images aliasable with guest RAM, or remove
the snapshots needed when guest writes overlap unfinished GPU work. Persistent
mapping and coherent memory do not replace CPU/GPU synchronization.

The EP DSP has 3,072 populated X words, 256 Y RAM words and a read-only
coefficient ROM at Y:$0800-$0FFF. The GP retains 4,096 X and 2,048 Y RAM
words and its VP mixbuffer aliases. The ROM data is the hardware capture
reported by upstream PR #3047; identified mathematical sections are checked
independently. No extra user-supplied encoder ROM file is required. The DMA
flat address map does not expose the CPU ROM aperture. This memory correction
does not by itself provide surround encoding or output; EP Y bus mirrors
reported by the donor remain unqualified and are not implemented here.

GP executes on the CPU owner; eligible EP ticks use a separate worker on
lock-free atomic targets. The worker owns its reachable guest-RAM pages until
completion. CPU writes, conflicting DMA and GPU imported-memory commands
retain that ownership ordering; incompatible cases execute inline. VP and GP
reuse the existing mix buffer, and EP DMA writes audio directly into the
frontend queue. Audio producer handoffs and state/unload boundaries drain the
worker. This is an ownership change, not a general frame-rate improvement.


The renderer uses an Xbox-specific C allocator instead of VMA, removing the
core's C++ runtime dependency. Measured startup driver allocation/map counts
and binary size improve; a general frame-rate improvement is not claimed.
The fixed image pool reserves spare memory upfront to avoid ordinary heap growth
during play, with reclaim-first overflow available for image-memory pressure. The earlier 384 MiB image pool and its 25-142 MiB overhead measurements only
covered loaded savestates and were insufficient for cold boot. The corrected
reservation is larger; allocation sizes do not measure resident VRAM.

VP-monitor worker output reduction is covered by 48 direct cases across active
worker masks and generation boundaries: only stereo monitor samples are reduced
in VP mode, while DSP mode reduces mix bins. Stale and owner buffers are excluded.
This removes 1,024 unused integer additions per participating worker in VP mode;
physical cache traffic and game frame-rate improvements have not been measured.
The existing VP completion barrier remains.

VP scheduling validates routing and forms units in a single scan, without a
256-entry routing-mask array. The threaded fixture checks 55,987 routing layouts
against independent symbolic bin reads, clears and additions, including reversed
unit execution. It also covers repeated handles and serial fallback. This changes
scheduler scratch use, not the existing worker completion barrier or frame queue.

VP list traversal rejects handles outside the 256 hardware voices before
descriptor or per-voice state access, including list-head values with upper bits
set. The capacity fixture checks 864 malformed heads and links across all lists,
monitor modes and active/idle/locked prefixes. Invalid entries stop that list;
valid prefixes and the other lists still run. Synthetic ROM modes
`VP_INVALID_HEAD` and `VP_INVALID_LINK` exercise these paths in the native core.

The DSP-off VP monitor computes its maximum eligible route gain once when
those gains stay constant across the frame. Ramping routes keep the per-sample
calculation; no persistent gain cache or additional audio frame is stored. The
threaded fixture checks 12,000 exact gain frames (stable and ramped) across
headroom, channel selection, spatial routes and multipass-bin exclusion.

Fresh loads and resets retain 64 samples (1.33 ms at 48 kHz) of audio preroll,
down from 320 samples. The existing frame-pull ownership fence retires DSP work
before queue access; EP bursts contain current and future samples. The two-tick
phase margin leaves at least 33 samples after a pull at the worst cadence phase.
This removes 5.33 ms of queue latency without changing the exact 800/801-sample
frontend cadence. Existing savestates retain their queued PCM and queue lead;
loading does not drop samples or add delay padding. Existing completion waits
remain; this is not a claim that all core paths are nonblocking.

The GP frame timer uses the sound engine's frame timeline and guest instruction
position. Native blocks expose callback positions without changing their cycle
budgets. Its 24-bit counter and register state survive save/load; older states
start with the timer disabled. States containing the new timer fields require
an updated core. The EP watchdog still reads zero. Only the resident programs'
`FFFFFF` period is qualified; this adds no DSP scheduling or frontend pacing
change.

HRTF peak detection shares the history/input loads instead of scanning the
linear buffer again. Unsigned magnitudes cover INT32_MIN without signed
negation. A 6,424-frame wide-integer oracle checks every ring position, tap
and delay ramps, narrow/wide boundaries and full-range samples. Filter storage,
savestate layout, frame cadence and completion waits are unchanged.

NVNet RX delivery reuses the descriptor read by its own readiness check,
performing one guest descriptor DMA read instead of two inside that receive
call. The backend readiness callback still reads fresh guest state, and no
descriptor is cached between callbacks. Payload staging retains snapshot
semantics for potentially guest-backed packet buffers. No lock, wait, timer
interval, state field or queue depth changes.

The resampler regression fixture checks 1,048,576 cases across every Q16
fraction, all eight ring heads and stereo sample ranges, including INT32_MIN/MAX,
against a wide-integer dot-product oracle. An exact-row specialization was
rejected after isolated timing and stack checks found tradeoffs; production
resampling, buffering and synchronization remain unchanged.

ADPCM fetches decode only the predictor prefix needed for the requested window
and write VP samples directly into the existing destination. The intermediate
65-sample PCM array is removed; encoded SGE fragments still use the necessary
bounded gather. A 1,424-byte read-only nibble-magnitude table preserves the
reference shift rounding. No source pointer, decoded cache or new per-voice
state survives the call. The ADPCM change reduced Win64 voice stack use; with PCM SGE boundary handling
it is 1,168 bytes.
Local decoder timing favors typical paired 32-sample windows; very short late
windows can be slower. Game throughput and hardware cache misses are unmeasured.

PCM frames spanning SGE pages use both logical mappings, including a stereo
channel beginning on the next page. Same-page and adjacent physical backing
retain direct scalar loads; only discontiguous backing needs a bounded gather
of at most eight bytes. No persistent map cache, frame buffer, lock or wait
is added. The boundary helper has a 160-byte Win64 frame; the ordinary voice
frame grows by 32 bytes, with HRTF remaining outlined and worker/owner stacks
unchanged. Hardware cache misses, register spills and game speed are unmeasured.

NVNet MAC filtering compares exact 32-bit and 16-bit little-endian fields
instead of temporary address arrays. It preserves existing acceptance and
trace behavior, ignores reserved upper register bits, and reads only the six
address bytes. A byte-wise oracle checks 200,000 packet/filter combinations.
Compiled Win64 receive stack sizes are unchanged; no throughput or hardware
cache/spill improvement is claimed. Payload staging and synchronization stay
unchanged.

Paused VP voices retain their descriptor and filter state while list traversal
continues. They do not enter the worker queue, so a fully paused frame publishes
no VP work. Unpausing takes effect on the next VP frame; GP/EP processing and
the frontend audio cadence remain unchanged. This removes redundant VP work,
not the completion barrier for frames that actually dispatch voices.

OpenGL mirrors its effective clamped line width alongside the existing draw
state cache. Repeated equivalent widths reuse driver state; display/conversion
draw invalidation forces the next update. This does not add shader or pipeline
variants, or change wide-line geometry expansion. No FPS or hardware cache-miss
improvement is claimed from the reduced driver-call count alone.

LPC GPIO ports remain decoded at 0x80c0-0x80d9 independently of PM BAR enable
or relocation. Early firmware encoder probes therefore see the emulated GPIO
value before PCI setup. The existing PM region owns the mapping; this adds no
new device, serialized fields, waits or frame scheduling changes.

OpenGL cache persistence uses one libretro-common worker and two bounded slots.
The owning context exports module binaries directly into reusable slot storage;
legacy saves transfer their immutable snapshots. Cache pressure defers saves
without waiting for disk progress, and eviction holds no writer handle. Driver
metadata/path snapshots survive binding reuse. The existing cache file formats
and shader/PSO keys are unchanged. The binding pool is 400 KiB smaller on Win64
from removing per-entry thread handles, while two variable-capacity module
slabs are retained for safe reuse. Renderer teardown drains and joins the worker.
Driver binary extraction, first-use compilation, cache reads/list writeback and
other existing GPU/resource waits can still stall; this is not a global
nonblocking claim or a measured FPS/cache-miss improvement.

Cache-enabled GL links explicitly request retrievable program binaries (the
legacy path checks API/extension support first). This changes cache policy,
not generated shader state or its keys.

Short POSIX vector transfers feed their remaining first span into the existing
adjacent-buffer coalescer, avoiding a separate native call when those remaining
buffers are contiguous. Descriptors stay immutable and no staging copy is added.
The fault-injection fixture checks 3,875 short/EINTR/EOF/error cases, including
residual call counts; this is not a measured disk-throughput or FPS gain.

Empty vector descriptors no longer split adjacent mapped/native fallback
buffers. The 3,898-case syscall fixture covers interspersed NULL/non-NULL
empty spans, short transfers and the >IOV_MAX scalar fallback; a full
contiguous fallback transfers in one successful call instead of three.
Descriptor arrays remain immutable, with existing EOF and range checks.

Read-only QCOW2 opens omit the write-cluster workspace and release temporary
metadata decode storage after loading tables. This retains two fewer cluster
sizes per image (128 KiB at 64 KiB clusters); compressed input/output buffers
and eager inflater creation remain available for reads. Writable workspace
behavior is unchanged. Allocation-failure and byte checks cover this saving;
no startup-time or frame-rate improvement is claimed.

QCOW2 sparse reads group consecutive hole/zero clusters before filling their
destination runs. A contiguous 16-cluster zero request uses one fill instead
of sixteen; fragmented destinations retain separate fills. Allocated data
and compressed clusters end the run, and fills remain bounded by SIZE_MAX
on 32-bit hosts. This changes operation counts, with no measured FPS or
storage-throughput claim.

Frontend VFS reads ignore NULL/non-NULL empty descriptors when coalescing
adjacent destinations. A three-span contiguous request separated by empty
entries needs one provider read instead of three when it completes fully.
Short-read, EOF, cursor recovery and descriptor immutability remain covered;
no staging buffer, allocation or throughput/FPS claim is added.

VFS v6 positional reads avoid cursor seeks for frontend-backed discs,
including compressed-media source reads. The core negotiates v6 before
reading its appended callbacks, falls back to v3 on older frontends, and
uses seek/read when a particular handle declines positional I/O. Native
disk-image I/O keeps its existing mapped/positional paths. This removes
provider operations; no gameplay frame-time improvement is claimed.

GL module-cache admission checks driver link status before publishing the
stage. Rejected binaries are discarded and regenerated through the normal
compiler path; driver input still borrows the mapped payload directly. The
check is at the existing uniform-location resolution completion boundary,
which can already wait for driver linking. It adds no GPU resource readback,
shader/PSO variants or binary staging copy.

Optical media retains Xbox-disc identity from its existing load-time game
partition probe. Small XISOs therefore report DVD-ROM independently of file
size. Ordinary images retain the capacity heuristic. Identity belongs to the
mounted medium, clears on replacement/eject, survives device reset, and is
unchanged after a failed open. ATAPI profile queries add no file I/O, locks,
sector copies, shader/PSO state or media sidecar dependency.

OpenGL can retain up to 16 retired single-level 2D RGBA8 sampled textures,
with a shared 4 MiB image-storage cap, for exact-size direct uploads or complete
surface conversions after an existing flip fence confirms earlier GPU use has
completed. Conversion keys use the actual scaled dimensions, up to 1024 per
axis; reused conversion storage skips reallocation and guest-RAM upload.
Pending objects cause a normal cache miss, with no additional fence, poll or wait.
Depth, cubemap, bordered, compressed/mipmapped and oversized textures keep their
existing lifetimes. This introduces no shader/PSO variants or explicit GPU waits;
GL driver calls can still stall, and no game-speed gain is implied.

Xbox EEPROM hashing uses libretro-common streaming SHA-1 with the original
custom initial states and 512-bit prefix count. The duplicate util/sha1
engine is removed. Deterministic reference checks cover 4,100 hashes and
400 full EEPROM images across all four versions; OS entropy remains in
production. No new CPU requirement or measured speedup is claimed.

Vulkan pipeline-cache persistence uses a startup-created lock-free worker;
optional flip marks coalesce while a save is active, with no live thread join
or creation. The worker retains its cache path and export scratch. Teardown
still joins and performs a final save; driver cache extraction can contend
with shader compilation, so this does not establish global nonblocking behavior.

Cold-first-play shader/PSO smoothness is currently a known regression,
particularly in DOA3's first fights. The [recovery and regression plan](docs/cold-first-play-recovery.md)
defines cache-empty first-play acceptance separately from warm-cache FPS,
per-commit shader tests, zero-copy ownership and file-I/O requirements.

The fixed Xbox CPU rejects AES/PCLMUL instructions through its existing
decoder feature checks. Their emitters share the illegal-opcode path and
the unused engines/helpers are removed. A synthetic ROM checks 20 traps,
unchanged XMM/flags, inaccessible operands, CR0 modes and fetch-page faults.
Host libretro-common hash acceleration and OS entropy are unaffected.

Unsupported RDRAND/RDSEED instructions retain the decoder illegal-opcode
path without guest random helpers, seed hooks or RNG TLS. EEPROM creation
still initializes and uses OS entropy directly. Libslirp keeps its per-instance
GRand for existing NAT behavior; this is separate from the removed guest RNG.
The CPU seed field was private host state, not serialized guest state.

Startup no longer walks an unpopulated standalone -object queue or converts
ObjectOptions through output/input visitors. Built-in Xbox/Chihiro setup,
QOM property application and UserCreatable completion remain. The existing
QAPI pruner removes the newly unreachable functions and lookup tables;
header-only schema types required by remaining block headers retain their
values/layouts. This is infrastructure cleanup, with no FPS claim.

RDPID and RDTSCP use the fixed Xbox CPU illegal-opcode path without their
shared helper. Ordinary RDTSC remains supported. The exception ROM now
checks 43 traps, arithmetic flags/registers and three fetch-page faults,
including missing RDPID/RDTSCP instruction bytes. Existing tsc_aux state
and MSR/save-state handling are retained. No speedup claim is made.

The fixed Xbox CPU rejects BMI/ADX instructions through retained decoder
checks; their fifteen emitters share the existing illegal-opcode path.
Dedicated ADX generation and PDEP/PEXT helpers are removed. BSF/BSR paths
for TZCNT/LZCNT encodings and shared condition-code handling remain intact.
The ROM checks 73 traps, five page faults and supported arithmetic controls;
this is code cleanup without a measured speedup claim.

Same-register SUB/CMP records the known zero result and arithmetic flags
without saving the old operand for lazy subtraction flags. Memory forms and
invalid LOCK forms retain their existing exception paths. The synthetic
`libretro/tests/rom/self-sub.asm` covers AL/AH/AX/EAX writes, comparisons,
varying input flags and memory/LOCK faults. This adds no host ISA requirement.

For emitted-code audits, `libretro/tests/build-tcg-capture.py CHECKOUT OUTDIR`
builds a private capture module and restores the normal object/module before
returning. Use the normal build dependency environment and do not run another
build in that checkout concurrently. Set `XEMU_TCG_CAPTURE` to a fresh path
when running that private module; only synthetic ROM PCs in
0xfff00000..0xfff0ffff are captured. Compare two files with
`libretro/tests/compare-tcg-capture.py BASELINE CANDIDATE`; keys include guest
PC, byte count, instruction count, cflags and CPU flags. It reports unmatched
keys and all distinct sizes, rather than treating different block entries as
equivalent. Normal core builds have no capture hook or capture environment
lookup. These byte counts establish code size, not execution speed.

SUB/CMP register,0 uses logic-result flags (SF/ZF/PF, with CF/OF/AF clear)
without storing a redundant subtraction source. SBB immediate zero retains
its carry-dependent subtraction path. Memory and LOCK forms are excluded.
`libretro/tests/rom/sub-zero.asm` checks all four register widths, varying
incoming flags, SBB carry controls and zero-immediate memory/LOCK faults.

ADD register,0 also uses logic-result flags (SF/ZF/PF, CF/OF/AF clear),
avoiding a redundant zero-source store. ADC immediate zero keeps its carry
handling; memory and LOCK forms are excluded. The `add-zero.asm` synthetic
ROM checks AL/AH/AX/EAX, varying input flags, preserved registers, ADC carry,
CMP controls and invalid LOCK / zero-immediate memory fault behavior.

Regular core builds omit the standalone TCG perf/jitdump and GDB JIT ELF
registration infrastructure. This removes the Linux per-block empty profiling
call and startup debug-image allocation/string-table scans. GDB automatic JIT
symbol/unwind registration is no longer provided. Guest execution, generated
TCG instructions and the normal host ABI prologue/epilogue are unchanged.
The private capture builder still works through a force-included test macro;
regular builds contain neither that macro nor its environment lookup.

TCG opcode definitions contain argument counts and flags in eight-byte entries;
diagnostic name pointers and the disabled IR dump formatter are removed.
The reserved two bytes retain a power-of-two table stride. Opcode numbering,
argument counts and flags are unchanged. `libretro/tests/compare-tcg-opdefs.py`
compares the linked old/new tables in Linux x86-64 binaries and reports table
sizes and dynamic relocations, independently of the source initializer macros.
The code generator also omits the PC parameter used only by those IR dumps.

TCG helper descriptors and their published call layouts omit diagnostic names
previously used only by the removed IR dumper. Function targets, type masks,
flags and argument layouts are unchanged; publication retains its existing
libretro-common atomic protocol. `compare-tcg-helpers.py` compares every linked
helper in unstripped Linux x86-64 old/new cores, normalizing function targets
by symbol name and checking all functional metadata bytes. The publication
stress fixture checks non-null function identity, every argument-location
field, canonical layouts, stalled-initializer independence and reclamation.

TCG temporaries and globals omit diagnostic names and constructor name
arguments; register/segment/bounds-name tables are removed. On Linux x86-64,
TCGTemp is 48 bytes instead of 56, reducing the context by 4096 bytes. Static
allocation/indexing probes show unchanged index-conversion instruction count
and one fewer eight-byte store when clearing a fresh temporary. These are
layout/disassembly results, not timing measurements. Supported host CPU
requirements remain unchanged. The split-global path is retained for future 32-bit host work, without name
formatting/allocation. Current core host restrictions are unchanged.
`test-tcg-global-layout.py CHECKOUT [CC]` compiles production constructors
against real TCG structures and checks direct/indirect globals, handles,
register reservation and frame metadata. For the real i686 constructor fixture,
set `TCG_GLOBAL_LAYOUT_TEST_32BIT=1` and use `i686-w64-mingw32-gcc`. The fixture
adapts host configuration only in its temporary directory (including the Int128
struct fallback); production configuration is untouched. This tests 32-bit
constructors and ABI sizes, and does not constitute a complete 32-bit core port.

TCG labels use pointer identity and no longer assign diagnostic IDs or reset a
per-block diagnostic counter. Branch/relocation lists and label values remain
intact. The global-layout fixture also compiles production label creation into
a poisoned real TCG pool and checks queue heads, identity, order and preserved
values on i686 and 64-bit hosts. Label size is unchanged by alignment padding;
the change removes translator bookkeeping rather than allocation bytes.

TCG pool allocation can reuse an existing owner context through
`tcg_malloc_context`; callers without one retain `tcg_malloc`. Translation,
liveness and optimizer callers reuse their local owner, and pool refill
receives the same context without another TLS lookup. Eight-byte alignment,
exact-fit behavior and allocation sizes are unchanged. The production allocator
fixture checks explicit owners different from TLS, refill owner/size forwarding,
zero/odd requests, exact fits and the legacy wrapper on i686 and x86-64.

CPU and mapped-DMA ownership callbacks receive the exact intersection with
their watched RAM range. Matching uses offset arithmetic for empty and
final-address spans; it adds no bounce buffer, payload copy, lock or GPU query.
Existing GPU-owned-memory coherence waits remain where required.

Memory ownership callback links use the existing libretro-common-backed RCU
queues. Read-side scopes protect matching, dispatch and DSP footprint scans;
the CPU owner unlinks callbacks and queues deferred node reclamation without
a synchronous grace-period wait. Existing device/MemoryRegion ownership and
direct DMA leases remain in effect. Callback removal adds no payload copy,
bounce buffer, mutex/spinlock or GPU query.

Retail 64 MiB sessions expose PRAMIN as reversed 16-byte blocks of unified RAM. Older savestates continue with their original separate instance memory until reset; 128 MiB configurations retain that model pending hardware verification. Current states preserve the selected model.

## AC97 audio sources

Audio Source defaults to APU, which selects the VP, GP or EP monitor. The two
AC97 choices play 48 kHz signed stereo samples from the PCM-out bus master.
AC97 PCM (48 kHz Tap) plays the raw samples. AC97 Analog (48 kHz) applies
the guest's master and PCM-out mixer levels independently to the left and
right channels. Either guest mute bit silences the analog pair. The core's
Audio Volume applies after source selection. A game that uses its EP to fill
PCM-out buffers requires DSP emulation. Other sample rates and encoded S/PDIF
remain silent on both AC97 choices.

Source changes drain DSP ownership and discard queued output from the previous
source. Only the selected producer writes the existing monitor queue. Frontend
callbacks keep their normal 48 kHz cadence. PCM DMA reads directly into the
final queue storage, where the analog mixer also runs. Queue pressure drops host
output while guest descriptors and their independent clocks continue. A save
restores its queued audio only when its source matches the current selection.
Analog-tagged queues require a core that supports the analog source.

## GP 5.1 monitor

GP 5.1 Monitor is an optional diagnostic, disabled by default and applied on
content load (restart required). It runs the GP DSP and overrides Audio Source.
A frontend accepting the experimental multi-channel int16 callback receives six
channels in FL/FR/FC/LFE/BL/BR order. A classic frontend instead receives the
RetroArch-compatible stereo fold: center and backs at -3 dB, LFE omitted.
This does not change the guest's speaker configuration, enable otherwise silent
rear mixbins, or decode optical AC-3. It taps the GP before EP processing and
therefore has different content and latency from the console's analog/optical
outputs. No physical speaker delivery has been qualified here.

Ordinary monitor-off saves remain compatible with previous builds. GP-monitor
saves, including folded stereo, require a build that supports the new GP51
subsection. Loading across six-channel/folded or GP/ordinary source choices
keeps guest state and timing but discards the incompatible queued audio and
starts with the normal silent preroll. The active user option wins over the save.
