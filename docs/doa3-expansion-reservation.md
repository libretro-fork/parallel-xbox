# DOA3 expansion RAM reservation

Enable Expansion RAM is a separate Auto/OFF option. Motion-buffer relocation requires the supported original USA title, actual 128 MiB RAM and the known kernel, independently of Fast I/O. The sector-cache reservation described here additionally requires Fast I/O and a supported CHD. RAW keeps its direct mapped source while using upper RAM for motion buffers. Restart content after changing the option; it does not change System Memory. Unsupported profiles retain ordinary reads without using unreserved upper memory.

## Guest ownership and call transport

The supported retail kernel can report only 64 MiB even when the emulated
machine has 128 MiB. Clearing the title's limit-devkit flag does not initialize
its upper PFN ownership. The integrated boot owner therefore installs a guarded,
in-memory private upper-MM domain before memory initialization completes.
It preserves ordinary kernel free lists, counters, 64 MiB allocation limits and
GPU policy. No BIOS or disc file is modified. See [the boot/allocator contract](doa3-kernel-upper.md).

At the exact USA executable entry `0x1651A5`, the reservation transport validates
the title, entry source, actual machine and completed private MM ownership.
The title wrapper at `0x163E84` originally calls kernel ordinal 166 through
`0x1ED164`; that ordinal still retains its ordinary policy. The cache request
instead enters the source-validated relocated native allocator at `0x84011000`.
It is not a direct call to the original ordinal 166 for an otherwise unsupported
upper-bank allocation.

An ordinary guest CALL requests `0x01010000` bytes: 16 MiB payload plus 64 KiB
metadata, page aligned, bounded to physical `0x04000000..0x07FFFFFF`, with
PAGE_READWRITE protection. Guest code performs the allocation and private PFN
bookkeeping. Host publication does not fabricate a reservation or write PFNs.
The 24-byte argument/return frame is preflighted for RAM, page permissions and
aliases with consumed source, page-table and stack pages before any store.

On RET20 to the same entry and stack/root context, every returned page must
be writable ordinary RAM with contiguous upper-memory physical addresses.
The original stack, GPRs, lazy flags and FP/vector state are restored, including
precision hflags; the host MXCSR cache is invalidated. TB exits after both
transfers prevent stale translation assumptions. The fixed cache publisher runs
before original title entry. Publication failure leaves the genuine allocation
owned until reset. No guest free is synthesized at an arbitrary paused PC.

## State and reset

Serialization refuses a pending allocation call. Save drains existing I/O before
capturing ownership metadata. Native states retain XBOXSTAT version 1 and its
historical 40-byte stream offset. Configured expansion states use outer version 2
with an 88-byte `DOA3XRAM` prefix; its cache descriptor is version 2 and records
the private-kernel-MM layout flag, mode, actual 128 MiB layout, reservation,
title, disc geometry and CHD checksum identities. No host pointer is serialized.

Mode, schema, disc and MM-layout mismatches refuse before live RAM changes.
Older native states remain compatible with Enable Expansion RAM OFF; they are
not silently converted to an expanded MM layout. RAW states cannot claim the
CHD-only private MM flag. After RAM restore, the complete private MM/PFN owner
and reservation mappings must validate before CPU resume. Cache-tag corruption
instead disables hits while retaining allocation ownership and ordinary DVD
reads. Reset drops host bindings only after CPU/I/O teardown and repeats the
boot admission on the new machine state.

## Evidence and limits

The reservation, startup-map, state-codec and kernel-boot tests cover call/return
restoration, source/mapping/alias refusals, malformed ownership, pending-state
refusal and atomic preflight. Native boot, reset, in-process save/load and a
fresh-process RAM-exact restore passed. This does not qualify cold gameplay,
shader/PSO behavior, loading-time improvement, throughput or FPS. Those remain
open performance/gameplay checks.
