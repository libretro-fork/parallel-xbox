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
