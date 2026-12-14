# Ninja Gaiden Black: Fast I/O Enhancements

Patch Manager > Fast I/O Enhancements (Restart Content) is enabled by default
for the qualified USA source profile. It does not depend on Expansion RAM,
renderer, unlocked FPS or any new host asset cache. OFF takes effect on a fresh
content boot and leaves the original executable bytes and HDD installation path.
Unsupported executable, media, active-worker, mapping and partial-patch states
refuse before any write. Changing the option cannot unpatch a live continuation;
restart content is required, including after loading an older savestate.

## Source qualification

Fast I/O also suppresses the startup copyright/warnings page on this qualified
source. At `16B58A`, the original boot initializer stores zero from ESI instead
of one from EBX into the warning state (`8DAF60`). Resource loading, worker
barriers, timers and opacity initialization still execute. The original warning
routine's inactive return lets the original startup waiter finish normally.
The separate Options warning page and its text remain available. OFF retains
the original boot page on a fresh content boot; loading a state already past
startup does not replay it. The complete initializer/waiter and inactive-return
instructions are source guarded before the one-byte instruction change.

The inspected original `default.xbe` is 4,571,136 bytes, SHA-256
`5fa3997b0d518a9db3867ca6ae2942c99e5349fd138f536ff56772e1a0202200`.
Title is `5443000D`, certificate timestamp `43175C14`, region 1, certificate
version 5, entry `32B385`. This identifies one USA executable, not every USA,
Japanese, European, modified or updated release. Other revisions are unqualified
and retain native behavior. The loaded header/certificate fields and consumed
code/path bodies are checked at entry; the title ID alone is insufficient.

`load_img.bin` is 37,596 bytes, SHA-256
`bad624e85c2673c41135ec2decd4a7c7d94fb500df7f9438e750c0a74c4589e2`.
Its 206 descriptors identify the root `.afs` archives. Every descriptor name
was matched to a real root file; every eight-byte AFS header has the expected
magic and descriptor entry count. The runtime verifies the metadata digest in
512-byte chunks, all root file extents/sizes and AFS headers through bounded
XDVDFS lookups. It does not read or authenticate archive payloads. The block
backend retains the mounted image; metadata scratch does not survive the probe.
Missing, truncated, malformed or differently laid out sources refuse.

The 206 archives total 1,682,679,808 bytes. This is the descriptor corpus, not
observed copy volume or a loading-time result. The per-archive names, sizes and
entry counts are recorded in `patches/ngb/xemu-ngb-fast-io-disc.h`.

## Native copy and consumption

`31D420` constructs `z:\%s.afs`, queries FindFirstFile (`32ADD2`) and closes
its result (`32AF30`). The original HDD availability result gates copying:
`3032F0`, `303430`, `303590`, `302B20` and their helpers reach `31C9B0` /
`31C5A0` on missing archives. `3037C0` checks the retained installation bitmap.
`Z:\instinfo.ins` stores that metadata; the patch does not falsify or delete it.
`3036E0`, `303790` and removal helpers retain their original bitmap operations.

`31C5A0` sets the source/root name, target `Z:\%s`, status and archive ID,
opens/closes its original CRI source handle, then starts worker `31C660`.
The worker creates/truncates the Z file, obtains a native 64 KiB CRI buffer,
reads sector-rounded data and writes unchanged 64 KiB chunks plus the final
remainder. It retains its original pause/cancel/error/status paths and releases
its own handles/buffer. No decompression appears in this bulk-copy worker.

`31C9F0`, `302A00`'s registration and `302BE0`'s bitmap scan use
shared `414460` (`z:\%s.afs`). `31FAB0` classifies D paths as native DVD flag
`81`, Z as `82`, and custom/T as `84`. `31FB10` consumes those flags, opens
the actual path with `331870`, publishes the existing archive descriptor owner,
and retains native polling/completion. Prefix helper `327CF0` prepends `bb6668`,
initialized to `d:\` at `30E0C0` from `404358`.

`31D010` lazily registers an unregistered archive through that native DVD path,
waits for the original mount completion, and starts a member read through
`331820` directly into its final destination. `31D2C0` retains its native
pending/completion and handle close. The additional direct reader `31CDA0`
has one identified caller (`167A01`, live00 member 0); the preceding `1679D4`
call through `31CD50` first performs the lazy read and `1679EB` waits for it.
The direct reader therefore reuses an established archive owner. Callback
bindings and the initial whitelist at `164DB0` remain native and are guarded.

## Installation bypass and native queries

Changing an availability check to DVD alone would be incorrect: the installation
controllers treat a present cache file without its bitmap bit as stale, delete
it and return busy before retrying. The implementation instead separates the
actual installation decision from native archive reads and HDD metadata:

- `414460: z -> d` selects real DVD files for stock registrations.
- `303430` and `303590`, the two installation-list decisions, return zero
  (no installation work pending). Their callers retain the original native
  archive-reader barrier, scheduling and scene/asset loading behavior.
- The demo installation decision returns zero at `302B2D`, after its original
  `c060d8` native-reader-pending check. A pending read still returns busy.
- A ten-byte original `z:\%s.afs` string occupies the guarded RET padding at
  `31FB05`. The query format operand `31D453` and removal target operand
  `31CA59` point there, preserving every native HDD query and Z deletion.

`31CA40` is a removal routine: it remounts the DVD archive and calls DeleteFileA
(`32B085`) on the Z target. That target must stay Z. The query (`31D420`),
custom-Z fallback (`31FCFC`) and custom/T classification keep their original
semantics. A custom Z request prefers a present HDD archive and falls back to
DVD when absent. Existing or missing caches neither select a nonexistent HDD
file for stock assets nor cause an endless installer retry.

All identified bulk-copy starts are dominated by the three installation
choices above. `3032F0` is called only by `303430`; `303700` only by the demo
controller. There is no fabricated copy-completion status or installed bitmap.
`Z:\instinfo.ins` and removal/bitmap maintenance retain their original code.
OFF with a fresh executable restores the entire original installation flow.

The cache changes occupy seven sites; the movie controls below add six.
The complete 13-site recipe is accepted only when wholly native or wholly owned;
mixed/foreign bytes refuse. Source guards include the controllers and their
callers, pending gates, query/removal/readers, callback bindings, initial
whitelist, source prefix and original string/padding. The only new guest data
is ten path bytes in RET padding. The existing NGB FPS header page is untouched;
both patch orders and 90/120 changes are covered by actual-code tests.

## Start-button FMV skipping

The same option extends Start through existing movie exit paths:

- Story/common FMVs: `16B013` changes a JZ displacement from `25` to `0F`.
  First-view movies now reach the original Start-edge test at `16B023`,
  without setting the watched-only transient state flag. Watched movies and
  no-Start flag effects remain native. The original post-yield gate and
  90/180-poll minimum remain: Start must be pressed again after that short
  initial delay; holding the Start that launched a movie does not skip it.
- Gallery FMVs: `17B3FF: 20 -> 30` adds bit `10` to the original `220` input
  mask. Existing exit buttons and the native playing-state guard remain.
- Scripted FMVs: the post-yield call at `188397` uses three small helper
  fragments in tail-JMP alignment padding at `334772`, `334792`, `3347B5`.
  A genuine active-port Start edge requests existing event 7. Otherwise the
  helper tail-calls original `17CDE0` with the original table argument and
  stack. Invalid ports also take that native path. Global event selectors
  and the original `200` / `20` exit inputs are unchanged.

All three exits converge through the original `19A8B0 -> 31DC50` teardown.
It retains native Sofdec stop/destroy, audio/source release, renderer and
scheduler restoration, and subsequent task resumption. This does not fake
an EOF/decoder status or mark an unwatched movie watched. No playback rate,
voice timing, scene duration or game speed changes occur without an intentional
skip input. The original input edge is `current & ~previous` for each port.

The effect-object movie path (`165B90`) has no qualified Start exit and keeps
native behavior. This is not a universal hook for every SFD/effect consumer.
The assembly in `patches/ngb/xemu-ngb-movie-skip.asm` produces only the three
packed helper fragments; the source-execution tests check their exact bytes,
jumps, no-Start behavior, native minimum and cleanup ownership.

At title entry, ordinary RAM, physical source identity, page-table pages,
stack pages, entry page and write overlap are checked before any store. The
string is committed before its consumers while the sole CPU is stopped.
No host pointer, guest lend, allocation, thread, asynchronous job or payload
owner is added. Reset/unload discards only policy/media eligibility; a fresh
XBE load obtains the native bytes. An owned savestate retains its own code;
this feature adds no state schema, live patch removal or host backup lifetime.

## Verification and limits

The private source tests execute the original i386 query, installer branches,
registrations and reader/completion bodies with explicit kernel/CRI stubs.
They cover all 206 descriptors, missing/present HDD caches, OFF/ON, missing DVD,
custom Z/T controls, original owner pointers, native completion retirement and
all 206 lazy member reads into final storage. Original outer installation
controllers must converge without copies, deletions or bitmap writes when ON.
The discarded shared-path-only recipe is an explicit negative control: repeated
polls remain busy and attempt DVD deletion. The independent seven-site fixture
must match the production planner's published bytes. Actual-code guard/read-fault mutations,
active workers, mixed recipes and runtime mapping/alias faults refuse before
writes. Sanitizer runs cover planner and runtime host code.

Run the private source suite with owned files:

```
NGB_XBE=/private/default.xbe NGB_LOAD_IMG=/private/load_img.bin \
  python3 libretro/tests/test-ngb-fast-io.py
NGB_XBE=/private/default.xbe python3 libretro/tests/test-ngb-movie-skip.py
```

Public fixtures exercise bounded parser and host mapping/dispatch contracts.
Private source qualification is explicitly unqualified when inputs are absent.
A private Windows/Vulkan 1x, 64 MiB fresh-boot functional smoke of the complete
13-site recipe reached the first-view opening story FMV. A Start edge at callback
6000 ended it through the native transition: callback 5499 showed the movie,
6499 showed the chapter-one prompt, and the run reached playable Ryu afterward.
All 13 owned sites were verified in guest RAM, the frontend exited successfully,
and private FATX metadata contained only the 212-byte `instinfo.ins`, no AFS copy.
This was a bounded chapter-one functional check, not full-game qualification.

Earlier cache-only seven-site builds also reached first gameplay and restored a
saved gameplay checkpoint into separate fresh OpenGL and Vulkan processes with
identical restored RAM. An earlier OFF fresh boot exercised native copying;
its private Z metadata contained nine AFS files (demo, cmn, chr_ryu, yasik_cmn,
yasik_00, chr_crow, chr_rat, chr_genin, yasik_01). These earlier controls do not
qualify the six subsequently added movie-control sites. Final 13-site live OFF
and fresh-process restore controls remain UNRUN: the concurrency guard detected
an active user RetroArch session and refused another private launch. CPU OFF,
unsupported-source, reset, owned-state and cleanup controls passed.

These runs used private system/EEPROM/HDD/cache paths and normal inputs. Bundled
shader seeds remained enabled; private application caches started fresh but the
driver cache was uncontrolled. Diagnostic screenshots/RAM readbacks were used.
Full FMV/voice correctness, live gallery/scripted skips, repeated cold/warm first
play, loading latency and an accepted shader/PSO hardware baseline remain
UNQUALIFIED. Existing cold-play regressions remain open. No playback rate, voice
timing, game speed, shader or PSO behavior is changed.
The requested Start input ends supported FMVs through native cleanup; otherwise
authored playback remains native. No loading-time improvement is claimed from counts.
