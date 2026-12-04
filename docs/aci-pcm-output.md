# Explicit AC97 PCM output audit

## Bounded implementation

The default APU selection stays VP without DSP, GP/EP with DSP. The explicit
xemu_audio_source=ac97_pcm option instead selects the existing AC97 monitor point
and listens to raw signed 16-bit stereo PCM-out at 48 kHz. Other rates and SO encoded
payload remain silent. This is a pre-codec tap: guest mixer attenuation/mute is
not applied, while the core's host Audio Volume still applies exactly once.

The guarded ACI timer reads directly into a synchronous lend from the existing
mirrored output queue, at most 4096 bytes for this format. No guest pointer,
descriptor lend or queue pointer survives the callback. A source change quiesces
DSP ownership before retiring the previous producer and clearing its old queue.
VP/GP/EP/silence entry points decline while ACI owns production. EP FIFO 0 then
keeps actual output in the guest ring, so the analog controller can consume it.
No staging queue, changed capacity, new per-transfer allocation or frontend
pacing delay is introduced.
The ac97_analog option applies guest master and PCM-out levels in the borrowed
queue storage before host volume. The 48 kHz qualification ROM starts at unity
and changes mixer levels six times during playback. Its raw ramp stays intact
through both guest mutes. The analog capture follows each change at the
recorded guest DMA position.

PO and SO retain independent virtual clocks and guest descriptor/IRQ progression.
Queue saturation cannot stall the guest. The current borrowed output block is
dropped when no room exists; a guest-memory read error produces silence. Frontend
callbacks still pull their normal 48-kHz frame entitlement. ACI does not earn DSP
engine-frame ahead credit.

## Source and save compatibility

An optional nested output-source tag is saved only for ACI. Matching-source
restores retain exact queued PCM; a different current user selection discards the
old queue without changing the saved timer phase. Untagged legacy output is APU.
Ordinary APU/default output bytes stay identical, including the legacy prefix and
current burst-tail format. Tagged PCM saves require an updated reader.

Raw and analog queues carry distinct optional tags. BDBAR alignment and SR
masking are applied on register access and legacy load. Restoring those fields
preserves the prefetched descriptor and saved interrupt state.

## Donor relation

Pinned PR3047 at 1fb20c27f1d76f4d018fbacca98852e5b4d7d7a5 delegates analog PCM
payload to QEMU's audio backend through a temporary 4096-byte buffer/AUD_write.
That backend cannot be copied directly into this core's frontend-owned pacing.
The independent adaptation uses the existing final output owner instead.

The donor's surround path is EP FIFO 1 IEC61937 AC3 bursts decoded through liba52
into a six-channel monitor. ACI SO descriptors are not that decoder. The current
core must not interpret that carrier as signed PCM, expose automatic source
guessing, or claim 5.1 support from this tap. Donor comments identify FIFO 0 as the
analog stereo/downmix path, but no particular commercial title's dependency was
established in this audit.

## Evidence and open gates

CPU tests execute actual ACI clock/walker, source selection, monitor and mirrored
SPSC bodies: 48,048 exact frontend frames over descriptor boundaries/queue wrap,
final-storage DMA, producer retirement/exclusion, saved queue, unsupported
rate/SO, backpressure, read-error and gain. Twelve deliberate faults fail at their
matching expressions on x86 ASan+UBSan and static emulated AArch64 UBSan.
Actual VMState/QEMUFile tests add 18 source-tag combinations and legacy defaults,
retaining ordinary-byte and burst-tail controls with ten executable faults.
Existing ACI, 153,600 queue pulls and EP stream/fault suites also pass.

Parent Windows whole-core captures independently validate every channel/sample:
64 frames preroll, 76,800 PCM frames (all 32 buffers),12 trailing zeros at 96 callbacks.
Both DSP settings and fresh-process restores match exactly, with zero guest RAM
differences. Baseline/default stays silent. 44.1-kHz PO progresses 88,200 units per
guest second while SO progresses 96,000, without frontend PCM. Live source changes
produce exactly 28,764 frames from descriptor phase 1024 and no old-source leak.
Evidence is retained in outputs/aci-guest-payload-baseline.json,
outputs/aci-guest-payload-optin.json, outputs/aci-guest-44100-clock.json and
outputs/aci-live-source-switch.json in the parent workspace.

Shader/PSO parent and pinned-reference CI comparisons are a separate required
gate for this audio/UI change; they are not waived by DSP-only exemptions.
Accepted LKG, physical cold-play recovery, commercial-title analog dependency,
macOS whole-core payload output, physical DAC fidelity, variable-rate PCM,
encoded S/PDIF/AC3/DTS and multichannel frontend negotiation remain unqualified.
Cold-first-play stays BAD/open. No shader/PSO threshold, cache default or accepted
baseline changes.

## MCPX descriptor rings

The walker follows the hardware observations reported by upstream commit
23ea3c76099da29e9d0f239ae895b7a16691a317 (xbtest aci/pcm-out). This is donor
provenance, not a new independent silicon capture. LVI closes a ring of LVI+1
entries; completing LVI asserts LVBCI and continues at zero, without DCH/CELV.
CIV accepts writes while stopped or running, invalidating the old descriptor;
starting uses current CIV. All PIV MMIO reads mirror CIV, including states with
an older saved prefetch index. Empty descriptors consume no source time and
are skipped within the same service call, bounded to 32 consecutive entries.
Failed descriptor reads are treated deterministically as empty; that error
policy is defensive and has no separate silicon qualification. Empty LVI
completion updates the shared PCI interrupt through the ordinary arbiter.

No state fields or migration hooks change. Existing saved prefetched descriptors,
source clocks, aggregate status and PCI interrupt levels remain intact at load.
A legacy halted list resumes through the ring successor on a subsequent LVI
write. The CPU fixture checks that transition explicitly.

The extracted production walker passes 397,617 checks, including short rings,
CIV writes across four banks, all MMIO widths, empty/failed descriptor bounds,
and legacy interrupt/prefetch preservation. Nineteen deliberate faults must
fail their exact assertions. The real final-queue fixture compares another
36,192 consecutive stereo frames through one-, two- and three-entry PCM rings,
with an inaccessible payload immediately beyond LVI.

Independent Windows whole-core qualification layered this ring change on the
odd-sample candidate: a 2,400-frame LVI=0 buffer supplied 76,812 exact consecutive
stereo frames without rewriting LVI; 13 W1C observations reported status 0x0c,
CIV=PIV=0 and progressing PICB. Fresh-process restore retained exact audio/RAM.
This result qualifies that combined candidate only. Continuous playback also
changes the old finite-list fixture's twelve trailing zeros into twelve valid
stereo frames; its validator must follow ring behavior rather than require an
artificial end-of-list stop. Shader/PSO, pinned LKG and physical cold-play gates
remain unqualified by these CPU/audio checks.

## Sound-engine clock ownership

The fork adapts the interface intent of upstream 7d03128222f595e83becc8c9fecf64228b55e483.
That commit defines mcpx_aci_frame but has no caller, so it is infrastructure
provenance rather than a complete end-to-end clock qualification. This fork
already has one emulation-thread virtual-time owner. The board links APU and
ACI explicitly, and either device exit disconnects both ends. No ACI worker,
mutex, bottom half, audio backend, payload buffer or gameplay allocation is added.
Descriptor and payload reads retain the normal guarded DMA/page-ownership checks.
The default APU monitor and frontend entitlement remain unchanged.

While SE runs, each APU source frame services PO and SO at its logical scheduled
deadline. Catch-up callbacks never credit every missed frame from the same late
host timestamp. The existing timer grid rounds down its rational 1/3-ns phase;
source accounting rounds that phase upward by at most one nanosecond. This
keeps exact 48-kHz source boundaries at 32 stereo samples when start is exactly
on a boundary. A guest starting the bus master later in a boundary naturally
has a shorter first interval; that is not a missing-frame error.

The 10-ms fallback timers keep their saved deadlines and remain armed, but do
not consume while SE is active. OFF, HALTED and TRAPPED switch to fallback.
Only a change of effective active predicate settles the old cadence; no-op
control writes neither consume early nor rearm APU. Catch-up is guarded against
nested device writes during a frame. Such writes settle the current logical
source deadline rather than a later global timestamp.

New bus-master starts under active SE get zero integer startup credit. Stopped-SE
starts retain historical prefill. Existing saved fallback credit is settled once
at a real cadence transition rather than discarded or refilled; clock anchors,
rate remainder and an odd pending PCM word survive. Positive codec-rate changes
settle at the old rate before changing rate, keeping the fractional remainder.
Long delayed/refilled PO intervals saturate before multiplying nanoseconds by rate.

No wire fields or timer versions change: APU controls/source phase and ACI's
existing last_ns/remainder/credit ledger determine ownership after restore.
Board pointers and the re-entrancy guard are runtime-only. The existing bounded
credit saturation policy still discards excess time/remainder at a full window;
a cadence switch does not add a separate reset. Independent Windows
whole-core tests passed active-start, OFF/ON/OFF, HALTED/TRAPPED restore and live
48k-to-8k-to-44.1k-to-48k rates. Four bidirectional old/new active 44.1k and HALTED
restores had no RAM differences at load and resumed on the receiving core's
cadence. This intentionally changes DMA update granularity, including after an
old core loads a new save. It does not qualify shader/LKG/cold-play recovery.

The extracted ACI walker checks eight rates over 59 active ticks, precise late
catch-up, fallback exclusion, positive-rate writes between ticks and restored
credit/remainders. The separate test-aci-clock-owner fixture runs the production
APU dispatcher/control-write branch with observed DSP/ACI endpoints, including
no-op writes and nested device transitions; it does not pretend those endpoints
are a whole-core machine. Native and architecture sanitizer gates apply to both.

The expanded walker runs 401,031 assertions and 26 targeted negative controls.
