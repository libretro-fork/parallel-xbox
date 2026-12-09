# DOA3 private upper-memory bootstrap prototype

This profile extends the guest's kernel MM at its first cold initialization.
It is exact-source guarded for the inspected retail kernel. It does not patch
a BIOS or disc file, broaden ordinary title allocations, or put upper pages on
the retail free lists. Runtime admission must additionally prove the exact USA
disc, actual 128 MiB hardware, flat32/CPL0 startup, expected kernel caller and
exclusive reset ownership. Unknown source or occupied upper profiles refuse
before any publication.

The kernel's original `MmInit` begins at `8001E88A`. BIOS paging already maps
all 128 MiB through 32 large pages, but native MM later replaces only the first
16 mappings and clears the others. The prototype prepares one immutable boot
module in physical `04011000`, changes the five-byte `MOV EAX,03FF0067` at
`8001E90E` into a five-byte call to `84011800`, and changes the existing PDE-loop
limit operand at `8001E934` from `C030083C` to `C030087C`. These are the only
host publications. The host does not initialize PFNs, lists or page tables.

The guest bootstrap preserves flags/registers and disables interrupts for its
bounded mapping transaction. While the BIOS PSE alias still exists, it clears
physical `04000000..0400FFFF` and writes the 18 persistent fixed-page PTEs
before replacing the upper PSEs. This order keeps its own executing code page
mapped. It initializes metadata and invokes the separately source-derived
native insertion clone, then makes its code page read-only and replays the
displaced `MOV` before returning.

| PFNs | Owner |
| --- | --- |
| `3FE0..3FEF` | Original GPU tail, untouched |
| `3FF0..3FFF` | Original lower PTE/PFN storage, untouched |
| `4000..400F` | Additional 16 PTE/PFN-storage pages |
| `4010` | Private upper-MM heads and counters |
| `4011` | Immutable native allocator clones and guest bootstrap |
| `4012..7FFF` | Separate upper-only free pool |

The ordinary kernel's allocator entry points, 64 MiB total, free lists and
counters stay unchanged. Only the private exact-signature cache allocator uses
the new domain. The full owner proof validates all 4096 code bytes, fixed page
permissions, 32 color lists with cycle/duplicate checks, all 16366 pool PFNs,
private counts and cache-sized busy-block terminal markers. It accepts a known
old owner for cold reinitialization after the runtime has retired every old
borrow. Unrecognized old contents are not treated as free RAM.

At completion `8001E96F`, the runtime must attest the owner and retire the
temporary call back to the original five-byte `MOV`; it must exit the current
TB after changing that code. Serialization is forbidden while this startup
transaction is pending. The 32-PDE limit remains owned. Native warm MM scans
only the lower PFN half, so it leaves private upper PTEs/lists/counters intact
when this owned mapping limit and module survive. Hardware-reset admission
must distinguish a pristine source reload from that retained owner. Unknown
warm/reload contexts need the ordinary path, not guessed reconstruction.

Retained ownership does not read the kernel's freed/reused INIT section.
Preparation checks the original cold INIT bytes; finish/restore checks only
the retained resident source and complete private owner before canonicalizing
the two modified MM instructions.

## Validation and limits

`libretro/tests/test-doa3-kernel-boot.py` runs the asset-free full ownership/PDE
parser under sanitizers and reproduces all 122 guest bootstrap bytes from the
assembly source on x86 hosts. It includes empty and cache-allocated profiles,
4096 code corruptions, fixed-page and PDE controls, and malformed list/count/
permission/terminal cases. This fixture is not itself a native kernel boot.

Private source execution used the user's early 128 MiB snapshot with real x86
paging and CR0.WP enabled: original cold MM initialization, the composed guest
bootstrap and the original 32-entry PDE loop/TLB flush. The original IRQL pair
was stubbed in that CPU-only fixture. The private pool completed with 16366
free pages and read-only code; lower PTE storage and the GPU tail were unchanged.
Root's separate complete-emulator CHD boot subsequently observed a genuine
4112-page upper allocation at `86FF0000` with native total still 64 MiB.
Reset/load/Direct and performance qualification remain separate runtime gates.
