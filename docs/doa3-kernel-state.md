# Upper-RAM state ownership

The expansion container retains its existing 88-byte descriptor and version-2 outer envelope. Its cache-layout version is now 2, rejecting unpublished version-1 expansion payloads before stopping the VM. Native states retain the historical version-1 40-byte prefix when expansion mode is not configured.

Descriptor flag 16 records an actually completed, attested private kernel MM layout. It does not merely mirror the enabled option. Only CHD-backed mode permits this bit; mapped RAW media bypasses the RAM cache and must reject a kernel-MM descriptor, even without an allocation. Saves merge the runtime's current completed state, including completed MM without any cache allocation. A reserved cache allocation requires this bit. Saving or loading while either kernel bootstrap or reservation call is pending is refused.

Pre-MM configured snapshots remain valid with flag 16 clear: after reset and RAM restore, the kernel owner can attest absence of the extended layout and rearm its one-time early bootstrap. With flag 16 set, the restored private PFN/list/code/page-table ownership must attest successfully before restoring any cache reservation. Failed kernel attestation prevents CPU resume; failed cache tags retain the genuine reservation and fall back to ordinary optical reads.

The cache provider compares stable disc/backend/profile identity while ignoring only the independently checked reservation and kernel-MM ownership flags. It never retains a host MM-ready flag: the state layer samples the actual kernel owner on each save. CHD identity, option mode, native-versus-expansion layout and exact cache version remain strict preflight checks before live RAM mutation.

Asset-free codec and production-provider fixtures pass ASan/UBSan, including absent-MM reservations, old version, unknown flags, pre-MM and completed-MM/unallocated round trips, identity mismatches, output preservation and both existing negative lifetime mutants. Native state/provider objects compile; whole-core asynchronous restore is verified separately by the integration owner.
