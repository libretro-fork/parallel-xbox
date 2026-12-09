# DOA3 private upper-memory MM extension

This is a source-profiled, in-memory boot extension for the original USA title,
not a general 128 MiB BIOS conversion. Auto requires actual System Memory set to 128 MiB,
Fast I/O and a supported CHD. The original BIOS and disc files remain unchanged.
Mapped RAW ISO reads use their existing provider without this extension/cache.
Unknown kernel/source/layout profiles decline safely.

The supported retail kernel reports 64 MiB and retains that ordinary allocation
policy. The extension adds a separate upper-bank ownership domain; it does not
increase ordinary MM statistics, broaden generic free lists, change retail GPU
allocation policy or make all 128 MiB available to unrelated allocators.

## Boot and reserved layout

The bootstrap is admitted only at the verified early MM initialization point.
Guest instructions construct the extended native PFN mapping, reserve PFNs
`0x4000..0x4011` for the extra PFN table, metadata and RX code, and build a
private free list for `0x4012..0x7FFF`. The lower PFN storage and GPU tail retain
their original contents. Host publication installs only guarded code/operand
intents; it does not initialize PFNs, page tables or allocation counters.
Warm initialization preserves this completed owner rather than running it twice.

The portable builder guards four complete functions from the tester's running
kernel and relocates native allocation, insertion, removal and free instructions
into the reserved RX page. Private 32-color heads and available/free/allocated
counters replace only those functions' bookkeeping references. All internal
branch offsets and external call relocations are bounded and checked.
Only the exact cache request signature is accepted. Original ordinal 166 remains
unchanged; the reservation transport calls the relocated entry instead.

Metadata is at `0x84010000`: 32 head/tail pairs, free count at `+0x80`, available
count at `+0x84`, allocated count at `+0x88`, completed marker at `+0x8C`.
Code is at `0x84011000`: request gate `+0`, native Ex `+0x100`, insertion `+0x300`,
removal `+0x400`, native free `+0x500`, private-list initialization `+0x600`,
boot module `+0x800`. Init preserves GPRs/flags/DF/interrupt state and uses the
original insertion recurrence, publishing the marker last. The private free
entry supports verification; no arbitrary paused-PC free is published.

The cache allocation is 4,112 pages (`0x01010000` bytes) at physical
`0x06FF0000` in the qualified run. It remains genuinely guest-owned through
RAM save/load and until reset. Restore validates the complete immutable image,
reserved PFNs, bounded list links/counts and allocation descriptors; magic alone
is not ownership proof. Cache descriptor v2 explicitly records this MM layout.

## Evidence and limits

The builder rejects all 794 source-byte mutations. Native and AArch64 builders
produce the same private image. Independent source execution compares the
relocated allocator/free against the original native functions, including PFN
contents and counters. No derived kernel image is distributed. The boot test
executes original cold initialization and the guest bootstrap, preserves lower
PTE/GPU storage, and checks warm initialization and ordinary counters.

Native boot, reset, in-process load and fresh-process RAM-exact restore passed.
The working-set capture contained 1,345 valid sectors (2,754,560 bytes), all
byte-identical to the original ISO. This proves that captured cache content,
not a loading-time or FPS improvement. Cold gameplay and performance remain
unqualified. Other generic MM APIs with retail limits are not enabled for
private upper allocations and must not be used without separate proof.
