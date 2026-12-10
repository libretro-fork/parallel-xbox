# DOA3 motion loading ownership

Fast I/O can service guarded main-motion reads during the original USA game's
Time Attack Tag loading path when Expansion RAM owns the 128 MiB layout and
the optical source is a mapped, read-only RAW ISO or a supported cooked CHD.
Existing retained-motion hits take priority. Unsupported callers retain their
native path.

The read boundary validates the original caller, loading worker, source
namespace, immutable motion profile, media identity and native upper-memory
owner. A retained RAW file view or at most two existing CHD decoder requests
own the source through the original wrapper's yield. CHD batch submission is
atomic and nonblocking: insufficient request or queue capacity leaves native
I/O unchanged. No guest mapping or memory preflight survives that yield. The old bank
remains intact until the original motion-fixup entry.

At that entry, the adapter repeats the proofs against the live frame. It copies
the rounded source directly into the same native bank and publishes the byte
count using ordinary RAM writes, preserving device, dirty-page and translated
code notifications. The original guest fixup executes afterward. This path
adds no asset cache, memory reservation or payload staging buffer.

CHD acceptance requires every request to be ready and successful, with exact
ordered coverage and a continuous checksum over the logical file bytes. Sector
padding is copied but excluded from that checksum. Each decoded span is copied
separately; the first buffer is never treated as contiguous with the second.
The current optical identity is checked again before acceptance. At publication,
source ownership moves to a local lease while the global pending token still
blocks serialization. A cancellation inside a notified write cannot free the
source being consumed or release a replacement transaction.

Ownership validation batches PFN metadata through the existing canonical,
notified reader: one page-aligned, interval-clipped 4 KiB local chunk for the
upper-pool walk and a 2,656-byte local span for each lower bank. All original word, free-list,
terminal, mapping and alias checks remain. These are bounded proof metadata,
not an asset cache. Frame and owner results are reused only inside the same
held FIX domain and epoch; READ admission and native-retry proofs remain in
place. No proof receipt or metadata chunk survives the native yield.

The copy boundary holds the CPU owner and a nonblocking GPU ownership loan.
Every proof read and write span must be outside DSP ownership and GPU surface
writeback. Busy ownership or unavailable source data uses a separately proven
native reread; that fallback can cost an additional native loading opportunity.
An invalid continuation stops the guest rather than fixing stale data. A
partial write cannot retry over a partly replaced bank.

Pending reads temporarily refuse save/load before any state mutation. Reset
and stop release their source lease before media closure or upper-memory
retirement. No persistent state schema is added. Get Ready, winner, replay,
voices and authored scene timers are outside this loading path.

## Qualification

The CHD extension has sanitizer and mutation coverage for atomic admission,
source lifetimes, refusal, cancellation, separate decoded spans, checksums,
native retry, frame and ownership validation. Native Tag loading and fresh
process restoration were exercised in private fixtures. Final CHD loading
latency and callback-tail qualification remain open: competing host work
invalidated the final timing corpus. No CHD speedup or tail-latency pass is
claimed. Earlier private prototypes showed unacceptable callback tails; their
results are not an accepted baseline or evidence that the final revision
passed. Physical-hardware cold-first-play recovery also remains unqualified.

The private prototype completed four motion reads in a confirmed Time Attack
Tag fixture at 120 Hz, including the next opponents. Each passed source checksum
verification after exactly one original fixup. Save, clean exit, and a fresh
process restore/resave passed. These were instrumented functional runs with
an edited opponent-health fixture and a diagnostic readback. They do not
qualify loading latency, frame pacing, FPS, audio, or cold-first-play recovery.
Production extraction and release qualification are tracked separately.

## Controlled warm loading measurements

On 2026-12-10, clean release builds of parent `5eb9859aab` and motion-read
commit `263e72e468` ran in parent/current/current/parent order, twice per build.
Each used the same confirmed Time Attack Tag selection state, input sequence,
private pipeline cache and shader seeds, 128 MiB memory, Direct x86, and 120 Hz.
The private opponent-health fixture made next-opponent progression repeatable.
All runs completed with actual-audio pacing, zero readbacks, no screenshots,
no interactive pauses and no state writes. The user installation was untouched.

| Source-proven loading portion | Parent mean | Current mean | Reduction |
| --- | ---: | ---: | ---: |
| Initial roster, phase 5 | 2.3780 s | 2.1946 s | 183.4 ms / 7.7% |
| Next opponents, phase 5 | 1.0811 s | 1.0148 s | 66.3 ms / 6.1% |

Within-build spreads were below 0.8 ms for these loading portions. Conservative
callback-bracket bounds still showed reductions of at least 170.2 ms and
60.4 ms respectively. The separate subsequent phase 0 stayed around 5.05 s,
with a one-callback variation; it is not included in the loading improvement.
Get Ready, winner and presentation timers were not changed.

The full-route next-opponent windows had different outgoing active Tag
fighters. They are observations of the same input sequence, not proof of
identical file-request workloads. A second parent/current/current/parent
series restored one shared pre-loading checkpoint, used no inputs and made no
health edits during measurement. All four runs had matching character, arena
and area metadata through the loading window.

| Shared pre-loading checkpoint | Parent mean | Current mean | Reduction |
| --- | ---: | ---: | ---: |
| Next opponents, phase 5 | 1.0918 s | 0.9592 s | 132.7 ms / 12.2% |

The conservative callback-bracket separation was 113.5 ms. This checkpoint was
prepared from the controlled fight setup; it is still not natural-gameplay
qualification. Its fresh-restore result is reported separately from the
continuous-route result above.

This small warm-fixture series measures these loading portions only. It does
not establish whole-transition latency, backend bandwidth, natural gameplay
FPS, audio quality or cold-first-play recovery. OS and driver caches were not
cleared or independently controlled. The equal input seeds were partial
coverage: each run discovered 10–15 additional shader-seed states, so this
was not a fully primed-renderer comparison. The existing shader/PSO cold-play
regression and missing accepted reference-hardware baseline remain open.

## CHD READY-source investigation

Replaying the same trace's 56 native archive completions and 255 device-read
ranges through both existing sector-cache mapping models found no fully READY
main-motion source at any of the seven motion entries. The four newly serviced
RAW motion assets had no earlier source coverage at all. The repeated Kasumi
motion already takes the retained-sharing path.

This is a cache replay model, not an actual CHD residency measurement. It does
show that a READY-only CHD cache loan cannot help the first-seen loads in this
corpus. No such extension was added. A useful extension needs evidence from
other loading paths or earlier asynchronous source preparation, while keeping
bounded ownership, the original yield/fixup and native fallback.
