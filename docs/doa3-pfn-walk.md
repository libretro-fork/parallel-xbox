# DOA3 upper-RAM ownership metadata traversal

The ownership check walks one node from each nonempty native free-page color
list per round. Each of the 32 lists retains its own current link, previous link
and original tail. List order need not be sorted. All range, parity, duplicate,
backlink, count, tail and busy-allocation checks remain mandatory. The existing
4 KiB PFN reader and duplicate bitmap remain; 384 bytes of call-local cursor
metadata replace a single-list cursor. No payload cache, heap allocation,
cross-yield receipt or guest-memory write is added.

A bounded existing RAW-state comparison observed 450 versus 42 upper-PFN data
reads (1,840,896 versus 171,888 bytes) for one genuine owner check. This is a
metadata work reduction, not a latency result. Unordered lists can save less.

An isolated exact-parent/candidate RAW Tag loading ABBA passed all four capture
controls, matching checkpoint, empty inputs, options, persistent shader seeds
and observed fighter/stage sets. Parent loading intervals were 0.9115/0.8913 s;
candidate 0.8948/0.8782 s. The mean 7.4 ms difference is within observed variation
and callback boundary uncertainty. Callback maxima were 13.95/16.14 ms versus
13.91/14.84 ms. No reproducible tail increase was observed in this limited corpus;
no loading-time, gameplay-FPS or cold-first-play improvement is claimed.

The frozen original pool function is retained as a differential test reference.
Synthetic ascending, descending and shuffled lists, fragmented declared
allocations, corrupt links/counts/owners and read failures compare original and
current acceptance. Existing kernel allocator, lifecycle, mapping and file
completion suites remain separate requirements.

The helper is a sequential proof under its caller's existing ownership boundary,
not an atomic RAM snapshot. Ordinary reads preserve device coherence callbacks.
The single guest CPU does not execute another MM instruction during the
synchronous hook; final context, epoch and transaction-serial checks reject
reset/load replacement. All mapping, alias and cancellation checks remain.

The timing corpus uses a restored private checkpoint with fixture ancestry and
warm persistent seeds. Full fresh-boot gameplay, positive CHD targets, accepted
reference-hardware shader baseline and cold-first-play recovery remain
unqualified. Renderer and CPU/DSP baseline issues remain open.

A separate private transition/save, fresh-process Vulkan and OpenGL restores
(zero RAM differences), and requested-recompiler transition passed. The Fast I/O
OFF case was interrupted before checkpoint loading when RetroArch appeared;
the guard stopped only the private child. That OFF case remains unqualified,
and the user's session was not altered. Option logic is unchanged.
