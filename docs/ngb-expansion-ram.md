# Ninja Gaiden Black: Expansion RAM

Patch Manager > Enable Expansion RAM (Restart Content) defaults to Auto for
the qualified USA executable when System Memory is 128 MB. OFF and 64 MB use
native asset placement on the next supported boot. Vulkan supports content
reload; OpenGL retains the existing requirement to restart the frontend process
for content reload. Native reset is checked separately. The option does not change
System Memory and works independently of Fast I/O Enhancements.
The option is visible only when both selected and running System Memory are
128 MB. Changing System Memory requires restarting the frontend process; content
reload reuses the existing machine. Existing installed owners remain subject to
the normal retirement and state validation rules.

The supported executable is title `5443000D`, certificate revision 5, entry
`0032B385`, with the original XBE SHA-256
`5fa3997b0d518a9db3867ca6ae2942c99e5349fd138f536ff56772e1a0202200`.
Other executable revisions, altered source spans, incompatible media or kernels
retain the native path when admission fails before intervention. There is no
general upper-memory allocator policy change.

## What the extra memory owns

The raw ISO already has a mapped reader. An additional optical payload cache
would duplicate that data. Expansion RAM instead provides one native CPU-only
motion allocation: the common motion member of `demo.afs`, consumed by the
original resource loader, fixup and animation readers.

The native upper allocation is `0xB0000` bytes (704 KiB): a reserved first page
and a `0xAF000`-byte motion window. The qualified member contains 681,152 file
bytes and has a native rounded resource extent of `0xA6800`. Its original file
metadata, resource identity and read/fixup behavior remain authoritative.

After the real upper allocation succeeds, three source-bound native bank
operands can commit a 700 KiB reduction to the ordinary game bank:

| Layout | Native bank bytes | Native bank pages |
| --- | ---: | ---: |
| OFF / 64 MB / native fallback | `0x2472000` | 9,330 |
| Qualified upper common-motion owner | `0x23C3000` | 9,155 |

Only the exact common-motion record can borrow the upper range. Other assets
and GPU-visible resources keep their native destinations. No host asset cache,
whole-file snapshot or payload clone is introduced. Normal retail allocation
limits and the executable's LIMIT64 flag remain unchanged; the additional
owner is allocated by a private, source-verified native kernel gate.

## Common-motion lookup and existing saves

The game's `DB9974` value is also a native file-partition boundary. It must not
be globally repointed when common motion moves: other native loads and cleanup
still use that boundary. The original animation selector is bound separately
at `18EA10`, after its original global load and before its original indexed
lookup. Only its EAX table base changes; the original instruction sequence and
instruction accounting continue once, with no block restart or guest RAM store.

The binding requires the exact source/CPU context, complete upper owner, one
completed resource 77 record, and normalized common-motion pointer graph.
Context, ownership, generations and records are checked again before the scalar
result is published. An inconsistent relocated layout stops before the stale
native table can be read. Native placement does not take this binding.

This supports validated allocated version 5 saves made before the lookup fix.
There is no save-file conversion, payload copy, persistent borrowed view or new
state schema. Guarded hit/progress tests are bounded regression evidence, not
full-game, hardware or performance qualification. The added per-transition
metadata proofs do not establish an FPS or loading-time improvement.

## Admission, failure and ownership

The independent NGB module checks original executable spans, mounted-media
metadata, native kernel exports and complete helper bytes. A four-byte bank
operand may normalize to its original fingerprint only after its committed
value is exactly zero; other changed bytes refuse.

The kernel pool proof covers code, PDEs, native free-list links and tails,
allocated PFNs, physical addresses, terminal flags and the exact declared
owner. A mapped address or allocated-page count alone is insufficient. The
CPU-only upper role keeps its strict cache policy. Settled lower banks retain
the native cached/write-combined classes admitted by the original kernel
protection helpers; that allowance does not widen the upper role.

Failed admission makes no optional guest writes. If the optional lower bank
cannot be committed, the genuine native free/retry path restores the original
bank request. Once guest intervention has begun, a failed ownership or return
proof stops execution rather than publishing an unowned allocation. Original
GPR, FP state, stack, allocation completion and native failure continuations
remain bound to their real calls.

The cleanup hook recognizes the exact upper common-motion record. It preserves
unrelated records and original queue ranges. Retirement follows existing source
cancellation/drain and native graph-discard boundaries. An in-flight or partial
bootstrap that cannot establish a complete owner refuses retirement.

## Reset, unload, title switches and states

An old NGB role and a DOA3 role have distinct validators and extents. Neither
game's whitelist is broadened to accept the other's owner. Cross-title native
bootstrap preparation is tri-state: absent, prepared or refused. A present
invalid owner cannot fall through as absent, including an installed empty pool.

Each prepared handoff captures the exact typed descriptor and a monotonic
generation. Reset/configuration, cancellation and pre-migration invalidation
make stale or ABA-reused tickets refuse. Generation exhaustion saturates.
Completion requires the canonical new native pool, kernel/source/PDE proof and
the restored original bootstrap hook before clearing only the matching retired
descriptor. The inactive title is not marked booted as a shortcut.

NGB's typed state envelope is version 5. Before saving or resuming restored RAM,
the runtime validates media, executable/kernel source, bank and exact upper
owner, idle native jobs, the full resource-record lookup and relocated pointer
metadata. Shared child tables are checked once; animation payloads are not
copied into a second cache. Unresolved retired or armed providers refuse both
titles' state transport, even when the old title is inactive. A legacy state
cannot conceal a live installed owner. Failed post-migration validation leaves
the guest stopped.

## Turning Auto off after an allocated session

OFF disables optional asset allocation and relocation. After an Auto session has
installed the upper kernel pool, a source-verified retirement-only bootstrap
can rebuild an empty pool while retaining the original native asset bank recipe.
This is actual empty kernel bookkeeping, not a remaining motion allocation and
not permission to widen the ordinary allocator. Fresh OFF boots that never
installed the private pool keep the native version 1 state format.

An installed empty pool has its own version 6 state envelope. The header claims
an empty role only; it cannot represent or authorize allocated/patched version
4 or 5 asset states. Saving stops/drains the guest and proves the mounted medium,
original native asset recipe, all required mappings and canonical empty pool.
Restoring binds the decoded claim to the actual stopped migration transaction,
retains the mounted backend through proof, and validates loaded RAM before any
host owner is displaced or execution resumes. All fallible proof/callback work
precedes publication. Failed post-migration proof leaves the guest stopped.

Requested Auto remains distinct from the effective asset suspension of a loaded
empty state. With UI Auto unchanged, an allocated state can load an empty state
and then the same allocated state again. With UI OFF, allocated asset states
remain refused. Version 6 states refuse 64 MB and foreign media before migration.
Legacy version 1/2 states cannot conceal or replace installed empty bookkeeping;
a full frontend process restart is required to return to a wholly native session
before using those legacy states. Content reload alone can rebuild the empty
pool again and is not that workaround.

## Evidence and limits

Public CPU tests cover the original ownership/transport path and the integrated
version 6/atomic restore path through separate entry points:

```sh
python3 libretro/tests/test-ngb-expansion.py
python3 libretro/tests/test-ngb-empty-mm.py
```

They exercise the actual source guard, state codec, lower-bank policy, typed
PFN validator, generation protocol, provider bodies, CPU/BQL/watchpoint binder
and state transport. Synthetic metadata and CPU/migration/source-proof adapters
are explicitly identified. Mutants must execute and fail assertions; a compile
failure is not a rejected unsafe mutation. Linux defaults to GCC and Clang with
ASan/UBSan. Native Windows defaults to functional controls without sanitizers.

Private development checks include independent Auto128/OFF128/Auto64/Fast-I/O-OFF
controls, native rollback and pending-lifecycle cases, fresh-process Vulkan and
OpenGL state restores, and allocated-owner title switches in both directions.
The switch controls verified actual serialization before unloading, correct
typed second-title ownership and zero differences across all 128 MiB after
restore. These older allocated-owner switch checks remain separate from the current
version 6 integration. Earlier private-build controls also passed NGB and DOA3
Auto-to-OFF version 6 save/load, fresh-process Vulkan/OpenGL full-RAM restores,
and UI-Auto-preserved allocated-to-empty-to-the-same-allocated roundtrips on both
renderers. Vulkan reset/reload OFF/Auto transitions and expected OFF, 64 MB and
foreign-media refusals passed with exact RAM checks. Native OpenGL reset passed;
OpenGL content reload remains refused by the unchanged parent guard. Requested
Recompiler controls passed without claiming independent execution profiling.
The current checkout passes the consolidated GCC/Clang sanitizer/mutation
suites and a fresh private production build. The latest copy/lifetime code passes allocated-to-empty-to-allocated roundtrips
on both games under Vulkan and OpenGL, with exact RAM comparisons. Selected
versus actual RAM reload controls also pass: actual 128 MB remains 128 MB when
64 MB is selected and retires into empty MM; actual 64 MB remains native when
128 MB is selected. Earlier prototype failures remain failed or unqualified
evidence.

A matched fresh-boot chapter-one route produced five identical 720x480 RGB
captures with Expansion RAM OFF and Auto on the qualified private build. This
is limited visual/gameplay evidence, not full-game, every-animation, audio,
reference-hardware or performance qualification. No loading-time or FPS gain is
claimed. Existing shader/PSO cold-first-play regression gates remain open.

## State metadata reads and borrowed ownership

The version 5 save path derives the common slot from its fully attested resource
table, removing one duplicate 8,160-byte table acquisition and preliminary
buffer. Restore retains its supplied-slot and flag equality gate. Separate
correctness checks retain the mounted backend through proof and recheck CPU,
job, policy, media and generation state before publishing host metadata.
Small claim snapshots and the empty-state prefix staging buffer remain because
they preserve claims and outputs across callbacks and failures. No animation
payload cache or extra RAM-state payload buffer is introduced. Net metadata
work, stack peak and latency have not been measured.
