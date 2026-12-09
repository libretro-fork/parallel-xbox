# Slot-owned motion arenas in Expansion RAM

Enable Expansion RAM on Auto uses this recipe for the supported original USA build on actual 128 MiB RAM and the known kernel. RAW ISO and CHD qualify independently of Fast I/O. It relocates four distinct mutable motion buffers. A separate bounded retained slot can serve an identical verified source to more than one bank; mutable bank tables remain separate. No speed or latency improvement is established.

The original USA initializer at `81C00..81D34` allocates four permanent
`0x498000` contiguous banks. Each contains a `0x200000` XPR region, a `0x18000`
auxiliary region, a `0x80000` CPU model region, and a final `0x200000` motion
arena. The runtime shrinks each lower bank to `0x298000` and publishes four
distinct motion arenas from one genuine upper allocation. The retained layout uses `0x9B3000` bytes: eight MiB of banks, `0x1B2000` final payload storage and one metadata page. Older v3 states retain the original eight-MiB role. This can
recover eight MiB of lower RAM without duplicating payloads. The runtime supplies allocation,
physical ownership, mapping/alias checks, publication timing, and state handling
with complete typed ownership validation.

`doa3_motion_bank_plan` accepts only a page-aligned upper virtual extent within
`84012000..88000000`, a pristine recipe, or the complete same-base owned recipe.
It validates the full initializer, relevant loaders/consumers and borrower
bindings, and the original predecessor function at the helper cave. It proposes
at most three writes: the immutable 15-byte publisher at `6A471`, allocation-size
operand `81CBA`, and the five-byte CALL at `81CD5`, in that order. Mixed or corrupt
profiles refuse before any write. The original loop supplies
`EDI = 488A28 + 4*i`; the helper returns `upper_base + i*200000` in EAX. Other
registers and the stack are preserved. The following original ADD/CMP instructions
overwrite the helper's arithmetic flags before their branch consumer.

The cave follows `RET 18` at `6A46E` and ends before the next function at `6A480`.
The original executable contains no raw 32-bit pointer or direct relative branch
target into its 15 bytes. Its payload and guarded predecessor were checked
against the published helper and source intervals. `81D91`, an earlier candidate,
was rejected because the published mode4 owner already occupies it.

## Lower-bank borrowers

The asset bounds below were read from the tester's original USA `loadfile.afs`;
no assets are included in this repository.

| Borrower | Source identity | Maximum extent |
| --- | --- | ---: |
| Character XPR loader `7E9C0` | Original character XPR assets; largest entry 134, `zac02.xpr` | 1,978,368 bytes |
| Resource-buffer selector `691F0` | Its only direct callers, `C6BDB` and `CE617`, select descriptors `4908F8`/`490938`, initialized to AFS entries 28/29 | 2,248,704 bytes |
| Sparring sprite `1622F3`/`162309` | Descriptor `490BB8`, initialized at `1982EA..1982F8` to entry 83 | 237,568 bytes |
| FMV textures `9DDE2` | Two separate bank-base textures, 720 by 480, pitch `width*4` in `157FB0` | 1,382,400 bytes each |

The profile sprite is a real counterexample to a two-MiB bound: it intentionally
overlays the auxiliary/model space while those objects are inactive. It still
fits the proposed `0x298000` bank, with 471,040 bytes to spare. Stage XPRs can be
much larger but use the separate `7EA80` stage-buffer path. These bounds describe
the original assets, not arbitrary replacement or downloadable files.

Motion loading `80090 -> 7E030` follows the published `488A28[bank]` pointer and
performs relative-to-absolute fixups. Paired motion `7E6A0 -> 7E070` also derives
its destination from that pointer and mutates that bank's table. Accessors
`9E9A0`/`9EA00` and controller construction at `97648..97659` capture the new
pointer after publication. No literal `0x298000` recomputation exists in the
original executable; the only `0x498000` immediate is the allocation operand.
No sharing of mutable tables or relocation of already-active banks is permitted.

## CPU validation

Set `DOA3_XBE` to a privately owned original USA executable and run
`python3 libretro/tests/test-doa3-motion-bank.py` on a host with a C compiler and
i386 execution support. The test generates temporary original-byte fixtures.
It checks 5,668 read/source/mixed/base refusals, complete owned idempotence, a
page-bounded reader, and compatibility with the already-published Fast I/O sites
without normalizing unrelated code. The actual original four-bank loop executes
in a freestanding i386 process with a bounded allocator stub. It verifies all
four allocation sizes, unchanged lower partitions, and distinct upper motion
addresses. The host fixture also passes AddressSanitizer and UndefinedBehaviorSanitizer.

The private native comparison at the same constructor PC measured exactly 2048 additional available lower pages (8 MiB). Production RAW/CHD boot, reset, content reload and fresh-process RAM-exact restores are checked separately. Capacity recovery does not establish a loading-time or FPS improvement.

## State and retirement

Outer version 3 adds a 32-byte typed motion record to the existing 88-byte media descriptor. Exact motion and optional cache owners are validated against the complete kernel/PFN pool, source recipe and bank bindings after RAM restore and before CPU resume. RAW retains its native media descriptor without a sector cache. Cache-owning states refuse when Fast I/O is disabled. Earlier v1/v2 states retain their codecs and do not relocate already-active banks.

State operations remain blocked until the original bank constructor completes. Reset/unload drain I/O lends and retain old owner identities until a supported guest bootstrap validates and recreates the pool. State loading disables old cache views before migration and validates loaded owners rather than initializing them. Failed migration or ownership checks leave the machine stopped.

## Retained source ownership

The supported USA profile admits 60 original main-motion assets. Four bank
request states must prove that a second queued bank needs the same source before
claiming the single slot. Character-select and special modes are excluded. There
is no waiting for a filling slot, replacement policy, bank-size inference, or
allocation on a hit. Unmatched requests retain the original path.

At the native length-query return, an eligible read's copied destination argument
changes to final upper storage only after the sector count, source context,
callback/frame and writable mappings are checked. The original source fingerprint
and all 44-word record bounds are checked before relocation. Duplicate records
follow the original fixup guard exactly. Only the canonical index is copied into
each mutable bank; paired overlays remain local. The native callbacks and their
completion yields still run. A failed unpublished fill retries the original
callback with the original ID and destination; an unprovable continuation stops
rather than fixing up an unfilled bank.

The retained payload and canonical index are never replaced during the session.
Decoder channels retain interior keyframe pointers even after bank tables change,
so a bank generation is insufficient evidence to free this owner. DVD/HDD media
identities, the HDD write generation and a host process cookie restrict new
borrows. Context changes preserve existing payloads and fall back for new reads.
A borrowed index is checked before use; payload immutability is source-qualified,
not established by a whole-file scan on every hit.

Outer v4 keeps the 120-byte prefix but explicitly declares the `0x9B3000` role.
The final metadata page is a strict, zero-reserved EMPTY/READY record. State save
and load reject in-flight redirected reads, hits and retries. With guest writers
stopped, the payload validator reconstructs the original source fingerprint from
the fixed image, including shared/duplicate records, and checks canonical-index
and complete fixed-image hashes. Restoring never initializes or repairs guest
RAM. An invalid claimed image prevents resume because old controllers may still
borrow it. A fresh process can resume verified old borrowers but its different
cookie disables new borrows of that old source. v1/v2 and v3 codecs remain
separate; old eight-MiB owners never trigger retained-tail reads.

The private natural two-player tag test demonstrated a second-bank borrow of a
1,313,860-byte asset with a 4,404-byte index copy. After moves and partner changes,
the complete retained image matched the original native fixup byte for byte.
This establishes a bounded avoided read/fixup, not loading latency, frame-time or
cold shader/PSO recovery. Those performance gates remain unqualified.
