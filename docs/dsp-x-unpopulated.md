# Unpopulated GP X data memory

The GP has X RAM at `0000..0bff`, the selected mixbuffer at `0c00..0fff`
and its alias at `1400..17ff`. The retained engines previously returned
`ffffff` and printed a diagnostic for other non-peripheral GP X reads;
a write asserted. The EP already used zero/discard semantics outside its
smaller X RAM.

This adapts the per-core memory-region map introduced in donor `684bd93011d`
and present at PR #3047 head `d8afb73db3a51aeedb9c9f78fc621d21c3f0dbc0`.
The donor maps GP RAM and its mix alias explicitly and returns zero/drops
writes for unmapped data. Its `3354917` DMA contract also calls for zero/discard
unmapped flat addresses. These are donor-described hardware semantics; no
independent new GP ordinary-X-hole console capture is supplied here.

The existing flat DMA map routes `0000..17ff` through the real X backend.
Consequently a payload in `1000..13ff`, a descriptor crossing `0fff`, or its
offset writeback landing in `1000` still encountered the old floating-high or
assert path. Mock backend DMA fixtures alone could not expose that incomplete
adaptation. The shared data bus now returns zero/discards writes in these holes
for both retained engines. RAM, GP bank aliases, the peripheral window at
`ffff80` and strict program-memory validation retain their existing paths.
No new state, allocation, retained pointer, callback or scheduler policy is added.

## Validation

The focused executable links both real engines, production DMA and actual
VMState save/load. It covers absolute and indirect guest reads/writes with native-entry and
zero-interpreter-fallback assertions; the
retained indirect-register 16-bit model is not changed. API vectors separately
exercise 24-bit addresses up to `ffff7f`. Direct hole accesses leave serialized
state byte-identical; valid bank aliases and timer peripheral reads/writes
remain observable. No mutable pointer may be lent for a hole.

Real GP DMA cases exercise formats 0/1/2/3/6, scalar and borrowed paths, both
directions, and crossings `0fff` to `1000`, `13ff` to `1400` and `17ff` to Y:0.
They preserve format-0 offset-binary silence and format-3 word-pair order.
Descriptor snapshots and writebacks cross into holes, and a zero descriptor
in a hole follows X:0 to an EOL node. Four actual cross-engine streams resume
guest code containing hole accesses. The 120-case suite rejects floating-high
reads, aborting writes, lost bank aliases and lost peripheral writes. Native
Windows, nonrecovering ASan/UBSan and emulated AArch64 checks are required.
Clang's function-type sanitizer is disabled only for the existing raw generated
JIT entry convention; address and other undefined-behavior checks stay fatal.

This fixes data-map behavior and host termination, not demonstrated title audio
or performance regressions. The EP watchdog/source cadence, GP/EP scheduling,
ROM contents, ACI and frontend audio ownership are outside this change.
