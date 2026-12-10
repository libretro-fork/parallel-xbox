# DOA3 motion loading ownership

Fast I/O can service guarded main-motion reads during the original USA game's
Time Attack Tag loading path when Expansion RAM owns the 128 MiB layout and
the optical source is a mapped, read-only RAW ISO. Existing retained-motion
hits take priority. CHD and unsupported callers retain their native path.

The read boundary validates the original caller, loading worker, source
namespace, immutable motion profile, media identity and native upper-memory
owner. A retained file view owns the source through the original wrapper's
yield. No guest mapping or memory preflight survives that yield. The old bank
remains intact until the original motion-fixup entry.

At that entry, the adapter repeats the proofs against the live frame. It copies
the rounded source directly into the same native bank and publishes the byte
count using ordinary RAM writes, preserving device, dirty-page and translated
code notifications. The original guest fixup executes afterward. This path
adds no asset cache, memory reservation or payload staging buffer.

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

The private prototype completed four motion reads in a confirmed Time Attack
Tag fixture at 120 Hz, including the next opponents. Each passed source checksum
verification after exactly one original fixup. Save, clean exit, and a fresh
process restore/resave passed. These were instrumented functional runs with
an edited opponent-health fixture and a diagnostic readback. They do not
qualify loading latency, frame pacing, FPS, audio, or cold-first-play recovery.
Production extraction and release qualification are tracked separately.
