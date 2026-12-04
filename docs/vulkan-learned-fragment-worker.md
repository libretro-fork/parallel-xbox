# Learned native fragment preparation prototype

This private adaptation is based on word-publication commit `4158f0520ed`, itself on `9e919abb7ff`. It reconciles the earlier `6caa20d1` demand/retention prototype and `e42ed477` metadata adoption with the current renderer; no DOA3 timing code is included. Cold-first-play smoothness remains **BAD and regressed**. CPU owner and architecture checks do not qualify physical GPU correctness, latency or recovery. OpenGL is unchanged.

## Demand and compatibility

Seed section 4 contains version-1 records with explicit actual-native-draw provenance, complete fragment state/options and SPIR-V/compiler target flags. Section 3, cover expansion, speculative worker requests and prepared family/sibling requests are not converted into native demand. A record is captured only after an emitted guest draw resolved to an ordinary exact native fragment owner. Prepared fragment owners, failed routes and ordinary pipeline draws are excluded. The bounded table holds 64 records; duplicate draws on the same immutable owner take an identity check. Existing seed sections retain their schemas. Older readers ignore the new section.

The prototype reads locally learned section-4 records only. Bundled dictionaries without explicit demand provenance are not expanded. It does not create all possible 49 fragment keys. A seedless unknown state still takes the existing correct synchronous path.

## Owners and worker publication

The existing eight immutable request slots and compiler worker are reused. The render thread constructs the exact key in the final request slot and snapshots device, descriptor layout, generation and immutable host feature flags. Publication carries only a slot pointer. The worker obtains the existing referenced final SPIR-V/layout owner and synchronously creates a raw unlinked `VkShaderEXT`. Create-info borrows source words, entry-point text and the retained descriptor layout through the driver call; no stack pointer survives that call.

The worker never mutates module-cache nodes, render identities, ordinary/GPU module refs, installed uniform storage, render bindings or GPU retirement lists. It prepares the single final metadata/uniform owner privately from immutable layouts. READY publishes that uninstalled owner; the render thread validates device/layout/generation and assigns identity/live accounting without another allocation. Exact negative cache entries decline only optional preparation without poisoning global native mode. Duplicate exact resident owners win; unused raw handles are destroyed on their original device. Cache pressure retains a bounded READY result without an eviction walk and continues servicing other completion kinds; adoption resumes only when more than three entries are free. Partial/failing objects are destroyed and the exact ordinary fallback stays available.

The existing module refs, recorded-use pins, submission serials and slot fences retain adopted owners through their last GPU consumer. Shutdown first cancels queued jobs, waits for the bounded in-flight owner count, and destroys unused results before descriptor/device teardown. The driver call itself has no cancellable or bounded wall-clock guarantee. A hung driver can still delay teardown; no timeout frees live borrowed state.

## Draw behavior and remaining costs

A learned pending/failed fragment uses the exact ordinary shader-state key. It bypasses sibling/pending substitution and does not synchronously duplicate native fragment creation or wait for optional preparation. The dirty-free pending path reads its demand phase, remembered slot publication and existing dirty predicate; the clean native path uses its retained binding as residency evidence. Disabled/empty demand checks avoid record/key construction and hashing. Route revalidation repairs the fragment pointer to the freshly captured state before admission.

The ordinary fallback can synchronously create classic shader modules and pipelines. The initial switch also recaptures the ordinary shader state. These remain explicit draw-path violations and allocation/copy work; this prototype does not meet the no-draw-compilation or no-gameplay-allocation targets. Private metadata preparation on the worker, SPIR-V compilation, driver resource creation and seed persistence retain existing allocations. No latency or smoothness improvement is claimed.

## CPU validation

`test-vk-native-fragment-worker.py` extracts actual production provenance, service, transfer, cleanup, quiescence and full bind bodies. Vulkan creation, compiler, LRU and ordinary module/pipeline boundaries are mocked. Its separate counters report classic module and pipeline creation boundaries, native creation and explicit compile waits. They do not measure driver work or certify GPU output.

The fixture checks target/provenance rejection, resolved draw admission, disabled/empty checks, 8-slot saturation, duplicate draw/adoption, worker-only native creation, render-only metadata installation, failure/partial handles, device/layout changes, queued cancellation, active-create teardown and no-worker teardown. Thirty thousand unchanged pending/failed/native draws add zero state capture/hash/creation. The foundation had fifteen executable controls; the adoption follow-up below extends that contract. Linux x86-64 UBSan, Windows x64 UBSan-trap, emulated Linux AArch64 UBSan and nonrecovering Clang ASan/UBSan pass. Existing shader-object ownership/fence controls, pre-module worker controls and prepared-fragment owner controls also pass.

`test-vk-shader-object-owners.py` checks the actual raw create-info and adoption helpers, including descriptor/push-range ABI, source/layout refs, partial failures and GPU retirement. Production shaders/glsl/draw objects compile. Repeated cold/warm gameplay, fresh-process GPU restore, renderer changes and native driver timing remain **unqualified**. The private candidate must not be published as recovery evidence.

## Current-target retention follow-up

A real-file fixture confirmed that the generic union merge admitted all 64 disk records before applying the cap to new records. A full old-target section could therefore permanently exclude genuine observations for a changed compiler target, despite those old records being rejected by the renderer loader.

Only newly observed actual native draws mark the current-target table dirty. Shutdown requires a known title and refills the table from that title's validated current-target disk records before atomically replacing section 4. This covers observations before title identification or initial seed service and late normal seed loading. Existing observations and valid history are deduplicated exactly, with the established 64-record cap and admission order; unbounded per-target storage is not introduced. A full valid current-target table continues to decline additional entries. Older-target records may be replaced when a current-target observation is written. Sections 1-3 and unknown unrelated sections remain byte-identical through the existing streamed rewrite. An unchanged session makes no native-section write, and failure leaves dirty state set for a later attempt.

`test-vk-native-fragment-seed.py` executes the actual parser, merge, stream writer, demand loader/capture and write helper against temporary real files. Its file-map boundary reads owned test storage; production mapping behavior is not inferred from that fixture. It reproduces the old-cap failure, checks unknown-title/partial-table/late-load histories, write-failure retry, unchanged no-write, current-target saturation, real temporary-file replacement, and unrelated sections. Six executable faults protect those behaviors. CPU-only functional evidence does not change the prototype's unqualified GPU/performance status.

## Bounded READY adoption follow-up on 6caa20d1

Physical attribution of the earlier diagnostic showed that nine of eleven learned-path ordinary graphics pipeline creations already had their exact native handle published before lookup. A raw handle was still unusable until render metadata adoption, which ran only at later service points. Aggregate native-create reduction therefore did not establish recovery: seeded runs also introduced ordinary module/pipeline work. That earlier evidence remains qualified by diagnostic logger perturbation.

The existing compiler worker now allocates the same final metadata/uniform owner after successful native creation, from immutable referenced layouts. It never receives renderer state or changes module identity, ordinary module refs, GPU pins or live-object accounting. Consuming the word/source reference on the worker retains the immutable layouts in the final private metadata. The request slot owns this single uninstalled owner with zero identity and ordinary/GPU refs until READY is acquired. Failure/partial creation keeps original raw/source ownership; cancellation after preparation keeps the private owner until render cleanup on its original device.

A separate render-owner service at `pgraph_vk_process_pending` visits at most the eight existing request slots and handles only native READY completions. It does not call the general word/request drain, compile, create driver objects, evict globally, enlarge storage or allocate metadata. Render installation assigns identity/live accounting, and the existing module/binding/GPU refs and retirement fences retain the installed owner. Duplicate, failed, negative-cache and wrong-context results are cleaned only at a non-draw owner boundary; a three-slot reserve defers optional installation.

An exact dirty lookup can install only its matching already-prepared slot. An unchanged waiting ordinary binding uses a bounded record-to-slot index plus immutable request record identity to detect publication in O(1), without repeated state copies/hashes. A successful phase edge then takes the normal fresh-state capture: a dynamic ordinary binding may cover a different live program. Out-of-range/stale slot indices, unrelated kinds, wrong key/hash, unfinished phase, wrong device/layout/generation and saturation retain the existing correct fallback. Slot mappings are cleared on completion and initialized for each new demand record; no guest pointer or second shader payload crosses publication.

The matching fragment transfer performs no metadata allocation, driver creation/destruction or global drain. Worker metadata allocation still exists and may contend with gameplay; this is not allocation-free gameplay. Unknown native states, unfinished preparation, vertex/geometry gaps and ordinary fallback misses can still create synchronously. Physical GPU correctness/cold-warm timing/fresh-process GPU restore of this follow-up remain unqualified; cold-first-play is still BAD/regressed.

`test-vk-native-ready-adopt.py` scopes this contract using actual git ancestry and invokes actual request/bind bodies. The fixture covers 14 exact/collision/phase/kind/context/status/reserve cases, isolated service, duplicate ref release, delayed publication after an initial classic bind, stale/out-of-range slot rejection, dirty-free live A-to-B revalidation and cancellation after private allocation. The raw/layout/GPU owner fixture checks private preparation/discard and install with an unchanged allocation counter. Twenty-seven request/bind faults and twenty-five owner/admission faults protect these behaviors. Historical replay retains the corresponding older revision's complete executable contract; advertised or previously introduced missing coverage fails.

## Current adaptation checks and namespace repair

The current fixture executes the actual `pgraph_vk_process_pending` prefix in
the native READY boundary cases; a new fault removes its native service call
and must reach the expected metadata-install assertion. The adjacent word
completion boundary is mocked here and retains its separate actual-SPSC suite.
This closes a helper-only coverage gap without making a physical GPU claim.

The inherited prototype selected ordinary fallback bindings using
`enabled && !ordinary_lookup`, but ready binding queries, materialization keys
and proven-hit use still consulted only `enabled`. They now share the effective
route. An exact native owner must not satisfy the ordinary fallback namespace,
and the ordinary fragment key must use native kind zero. The native-LRU suite
retains its original 4096 schedules and expands to 16384 with capability and
ordinary-lookup combinations; two additional faults restore the wrong query
namespace or wrong native fragment key. The route suite checks native to
ordinary fallback to native with identical guest bytes/hash and retained A/B/A
owners. Older source replays retain their own executable contracts.

Windows production shader, GLSL, renderer and draw translation units compile
with the real core Makefile. The compiler reports existing ARRAY_SIZE,
shadowing and staging-mask warnings; no whole-core link, GPU correctness,
latency or fresh-process GPU restore is inferred from this object build.
Current Windows UBSan-trap, Linux nonrecovering Clang ASan/UBSan and emulated
AArch64 request/owner checks pass; native field/pipeline call boundaries remain
mocked. Repeated parent/pinned-reference compiler CI and cold/warm physical
qualification are still required. Worker metadata allocation and ordinary
fallback native creation remain open costs.
