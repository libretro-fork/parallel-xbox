# GP surround monitor and carrier decoder assessment

## Scope and host contract

Upstream e565df6281793a973aec1087d4e0c5ab14f795bf reports that the first six
32-word blocks in the GP output window carry FL/FR/FC/LFE/BL/BR before EP
processing. The fork's 0x1400 and X:0x0c00 accesses alias the same selected GP
bank; there was no established stale-bank bug requiring a default tap change.
The optional path reads the completed GP bank and writes converted samples
directly into the final mirrored queue. The original VP/GP/EP default selection
and ordinary stereo conversion remain intact.

The bundled libretro header already contains experimental command 94 for
multi-channel int16 output. Matching local RetroArch fbe4d9a18032 implements it,
and the installed frontend accepted a real six-channel probe. The core negotiates
once during load only for the explicit restart-required GP monitor. It commits
to int16 and one callback family per game. Supported hosts receive layout 0x3f
(back pair, not side pair); classic hosts receive a fixed Q15 fold matching
RetroArch audio_downmix_s16: fronts unity, center/backs 23170/32768, LFE dropped,
rounding and saturating. Host gain is applied once to each channel before
folding, matching a stereo frontend folding the scaled six-channel stream. This is diagnostic pre-EP audio, not a decoded optical
signal, changed guest routing, or qualified physical 5.1 speaker delivery.

## Ownership, queue and save compatibility

GP monitoring forces realtime GP execution and takes priority over Audio Source.
The EP remains excluded from the sole monitor producer, and ACI lending declines
while the GP source is active. The default monitor stays unchanged. Format is
fixed for the loaded game; content is stopped before load-time queue preparation.
Both two- and six-channel queues have a logical limit of 16384 source frames,
including preroll. The mirrored allocator rounds physical bytes to a power of
two; producer admission excludes this padding, so the complete queue fits the
serialized owner. Pressure drops optional produced blocks without stalling GP.
There is no per-frame allocation or extra payload/staging queue. Ordinary queue
backing stays 65,536 bytes; six-channel backing is 262,144 bytes after allocator
rounding, with admission limited to 196,608 logical bytes. The APU snapshot
owner has capacity for six times 16,384 S16 samples (196,608 bytes), adding
131,072 bytes of sample storage to the device even when monitoring is disabled.
This bounded owner retains one-copy snapshot capture and legacy serialized field lengths;
only GP six-channel saves serialize its additional suffix.

The old output-v4 prefix and stereo tail fields retain their lengths and order.
Ordinary monitor-off output fixtures remain byte-identical; that is not a claim
that whole-core save-file blobs from different builds have identical hashes.
GP mode adds a source/layout subsection and, only for six-channel output, the
remaining contiguous snapshot suffix. Classic folded GP is tagged as GP too.
Prior readers refuse these new GP sections rather than misplay their queue.
The current source/layout must match to restore samples; otherwise guest/DSP
state and timer phase load while incompatible queued samples become the normal
64-frame silent preroll.

Both classic and multi callbacks now retire only the accepted frames. Padded
pulls retire only accepted real frames, never padding. Refusal gets one callback
per run, no retry and no new allocation; unaccepted real data remains in the
same bounded queue. Sustained refusal eventually exercises normal producer
pressure rather than growing storage or silently truncating saves.

## Evidence and limits

The GP51 ROM writes six independent signed 32-sample ramps through real DSP
instructions and C4/C5 frame control. Native tests run the same program in the
interpreter and native JIT and check final six-channel output and stereo fold.
The presentation fixture uses the real SPSC and UI pull to test partial/full
refusal in direct/padded paths. Actual VMState/QEMUFile tests cover same/cross
source/layout loads, extended tails, saturation and old-reader rejection.
Architecture and sanitizer results accompany the private candidate.

Independent Windows whole-core captures passed both DSP engines with negotiated
six-channel and classic folded output: 64 silent preroll frames followed by
19,155 exact per-channel ramp frames. Same-layout fresh-process restores were
exact across both engine directions. Cross-layout restores produced exactly 64
silent frames and then 12,749 correct frames without stale-channel leakage.
Monitor-off old/new compatibility passed in both directions. GP-mode files were
refused by the older reader with the expected unknown GP51 subsection.
Seventeen-frame and whole-batch refusals retained the uninterrupted sample
prefix with one callback per run. A marked saturated-queue restore retained
16378 non-silent frames in both layouts after 32 refused callbacks; the earlier
unbounded physical-padding prototype lost 5,434 frames and is not the candidate.
No physical speaker layout, broad title compatibility or shader performance
claim follows from these audio tests. Pinned LKG/cold-play recovery remain open.

## Optical carrier remains separate

Donor 954399930942fa0cec41081498e0f46f46996f12 correctly locates optical reception
after the ACI SO descriptor fetch, rather than at EP FIFO 1 production. The fork
currently advances the SO carrier clock but deliberately does not render its
encoded bytes. A valid future receiver must borrow that actual source, preserve
split 16-bit/burst state, validate type/length/CRC before decode, retain receiver
state on save, distinguish PCM from bursts without leaking encoded noise,
and produce supported channel layouts without extra competing SPSC producers.
The donor's liba52 parser/decoded ring and standalone SDL policy are not adopted
here. GP 5.1 neither depends on nor claims AC-3/DTS decoding; encoded-output work
remains unqualified, including decoder dependencies and commercial-title input.

Automated native ASan/UBSan and emulated AArch64 UBSan execute both DSP engines,
76,800 steady source frames per suite and five numerical/producer/gain faults.
Presentation tests reject six stride, layout, capacity, short-write and failed
load-preparation retry faults.
The real migration fixture includes 24 GP source/layout streams, saturated
16,384-frame owners and four additional GP source/tail/stride faults alongside
the ten previous compatibility faults. Legacy queue tests retain 153,600 exact
pulls and 28 restore cases. These are CPU/audio checks, not shader gate passes.
