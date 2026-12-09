# DOA3 expanded-RAM archive working set

Auto requires Enable Expansion RAM, Fast I/O, the supported USA title, an actual 128 MiB machine, a supported CHD and the known kernel/MM profile. The guarded in-memory boot extension supplies a private upper-RAM allocator; this cache does not allocate guest RAM itself. No BIOS or disc file is modified. Ordinary MM/GPU allocation policy and counters remain 64 MiB by design. Unsupported profiles fall back to ordinary reads. A 16 MiB payload and 64 KiB metadata extent live entirely in upper physical guest RAM on an actual 128 MiB machine. Tags, identity and payload rewind with RAM; host pins and fixed request handles only govern outstanding borrowed lifetimes.

Only the XDVDFS `loadfile.afs` range is eligible, located from the mounted volume's bounded directory tree. Other files, including the separate BGM/voice archives, retain the original provider path. No archive is preloaded. A cold read uses the normal CHD worker; on successful completion its eligible sectors materialize once in reserved RAM. Hits borrow and pin that RAM directly until the ordinary consumer releases the view. A pinned slot is never replaced. Requests spanning slot wrap, missing tags or exhausted cache handles use the original provider, preserving its deferred completion and errors.

Mapped ISO images always bypass this RAM cache and retain their existing zero-copy file view. This component targets repeated compressed-disc backend work, not first reads or the authored startup HDD copy. Startup bypass is a separate verified title patch. It neither increases VRAM nor promises instant startup, a loading-time percentage or GPU zero-copy.

The shared DMA adapter translates the entire SG before its first guest write. A destination alias of the reserved extent disables cache hits and uses the original source; an alias while a cache view is pinned is refused. Each eventual mapped copy checks again before `memcpy`, so changed mappings cannot introduce overlapping-copy undefined behavior. No destination mapping is retained across a provider wait.

Cache descriptor version 2 distinguishes native mapped ISO, CHD and the CHD-only private-kernel-MM layout. Native states retain their historical outer version 1 format with Enable Expansion RAM OFF and for mapped ISO on Auto, since that backend has no additional allocation or MM layout. CHD expansion states use an 88-byte outer version 2 envelope. The RAW wrappers produced by f18983a remain readable on Auto with actual 128 MiB RAM and the same identified RAW media; new RAW saves use native version 1. This compatibility exception never accepts CHD, MM ownership or a reservation in a RAW wrapper. Loading across mode or MM-layout boundaries refuses before RAM mutation. RAW states cannot claim private MM ownership. CHD identity uses the parsed nonzero raw and combined SHA-1 fields plus logical length and partition base. These are container-declared identities, not an expensive whole-disc rehash. Raw ISO stores no cached payload and follows ordinary mounted-disc identity policy. The outer state owner must preflight mode, memory, title and reservation ownership before live mutation. After RAM restore this module validates metadata and every tag without initializing them. Malformed cache metadata disables hits while the kernel allocation remains owned. Media replacement invalidates the epoch; lifecycle code must configure the newly identified disc before saving another configured state. `disable` refuses outstanding views/miss wrappers and retains configured mode; `configure(false)` ends the mode.

Asset-free tests execute the production provider/state code with bounded asynchronous backend and RAM-admission fixtures, and independently exercise pins, collisions, exact rewind and malformed metadata. A 4096-byte miss adds exactly 4096 payload bytes and eight tag bytes to guest RAM; a hit adds no payload copy or dirty writes and notifies only those eight tag bytes plus its 4096-byte borrowed payload. Existing PIO/buffered DMA still use their original staging buffers; cooked direct DMA copies only into the final guest destination. No new host payload buffer, whole-file clone or hot-path allocation is introduced.

The production CHD worker suite also checks missing/partial digests, exact nonzero parsed identities, and independence from later source-header changes without any owner-thread file read. The real DMA state-machine test injects a late destination alias before its first copy; removing that production check is a required failing control.


## Native qualification

Native boot, reset, in-process save/load and fresh-process RAM-exact restore
passed with the integrated private upper-MM owner. The captured CHD cache held
1,345 sectors (2,754,560 bytes); every sector matched the original ISO at its
authored offset. This is a bounded content/ownership check, not a whole-disc
comparison or a guarantee of cold gameplay. Startup-copy avoidance belongs to
the already separate Fast I/O option. No throughput, loading-time percentage,
FPS or cold-play performance improvement is claimed here.


Selective miss fills compare current sector tags only after read-ownership notifications for the corresponding contiguous tag span (split at the direct-map wrap). Matching immutable sectors and pinned slots are left untouched. Consecutive missing or replaced slots are materialized as one bounded run, with write ownership and dirty notifications for that run alone. The returned CHD provider bytes and deferred callback remain unchanged, including partial misses, wrap fallback, exhausted view tokens and concurrent overlapping requests. The generic cache-core fill contract is unchanged.

ASan/UBSan production-provider controls verify exact write/dirty bytes for partial holes, overlapping misses, already-valid wrap fallback, eight outstanding borrowed views, pinned collision replacement and invalidated completion. Mutants omitting tag read ownership or recopying matching sectors fail those contracts. This reduces redundant materialization when requests overlap; no loading-latency or frame-rate improvement is inferred from copy counts alone.
