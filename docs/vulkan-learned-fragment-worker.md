# Learned native fragment preparation prototype

This private candidate is based on `8d82c1a`. Cold-first-play smoothness remains **BAD and regressed**. CPU owner and architecture checks do not qualify physical GPU correctness, latency or recovery. OpenGL is unchanged.

## Demand and compatibility

Seed section 4 contains version-1 records with explicit actual-native-draw provenance, complete fragment state/options and SPIR-V/compiler target flags. Section 3, cover expansion, speculative worker requests and prepared family/sibling requests are not converted into native demand. A record is captured only after an emitted guest draw resolved to an ordinary exact native fragment owner. Prepared fragment owners, failed routes and ordinary pipeline draws are excluded. The bounded table holds 64 records; duplicate draws on the same immutable owner take an identity check. Existing seed sections retain their schemas. Older readers ignore the new section.

The prototype reads locally learned section-4 records only. Bundled dictionaries without explicit demand provenance are not expanded. It does not create all possible 49 fragment keys. A seedless unknown state still takes the existing correct synchronous path.

## Owners and worker publication

The existing eight immutable request slots and compiler worker are reused. The render thread constructs the exact key in the final request slot and snapshots device, descriptor layout, generation and immutable host feature flags. Publication carries only a slot pointer. The worker obtains the existing referenced final SPIR-V/layout owner and synchronously creates a raw unlinked `VkShaderEXT`. Create-info borrows source words, entry-point text and the retained descriptor layout through the driver call; no stack pointer survives that call.

The worker never mutates module-cache nodes, identity counters, uniform storage, render bindings or GPU retirement lists. READY publishes handle/result/word ownership. The render thread validates the original device, layout and generation before installing metadata with the existing final uniform/layout allocation. Exact negative cache entries decline only optional preparation without poisoning global native mode. Duplicate exact resident owners win; unused raw handles are destroyed on their original device. Cache pressure retains a bounded READY result without an eviction walk and continues servicing other completion kinds; adoption resumes only when more than three entries are free. Partial/failing objects are destroyed and the exact ordinary fallback stays available.

The existing module refs, recorded-use pins, submission serials and slot fences retain adopted owners through their last GPU consumer. Shutdown first cancels queued jobs, waits for the bounded in-flight owner count, and destroys unused results before descriptor/device teardown. The driver call itself has no cancellable or bounded wall-clock guarantee. A hung driver can still delay teardown; no timeout frees live borrowed state.

## Draw behavior and remaining costs

A learned pending/failed fragment uses the exact ordinary shader-state key. It bypasses sibling/pending substitution and does not synchronously duplicate native fragment creation or wait for optional preparation. The dirty-free pending path reads its demand phase and existing dirty predicate; the clean native path uses its retained binding as residency evidence. Disabled/empty demand checks avoid record/key construction and hashing. Route revalidation repairs the fragment pointer to the freshly captured state before admission.

The ordinary fallback can synchronously create classic shader modules and pipelines. The initial switch also recaptures the ordinary shader state. These remain explicit draw-path violations and allocation/copy work; this prototype does not meet the no-draw-compilation or no-gameplay-allocation targets. Metadata adoption, SPIR-V compilation, driver resource creation and seed persistence retain existing allocations. No latency or smoothness improvement is claimed.

## CPU validation

`test-vk-native-fragment-worker.py` extracts actual production provenance, service, transfer, cleanup, quiescence and full bind bodies. Vulkan creation, compiler, LRU and ordinary module/pipeline boundaries are mocked. Its separate counters report classic module and pipeline creation boundaries, native creation and explicit compile waits. They do not measure driver work or certify GPU output.

The fixture checks target/provenance rejection, resolved draw admission, disabled/empty checks, 8-slot saturation, duplicate draw/adoption, worker-only native creation, render-only metadata, failure/partial handles, device/layout changes, queued cancellation, active-create teardown and no-worker teardown. Thirty thousand unchanged pending/failed/native draws add zero state capture/hash/creation. Fifteen executable controls must fail independently. Linux x86-64 UBSan, Windows x64 UBSan-trap, emulated Linux AArch64 UBSan and nonrecovering Clang ASan/UBSan pass. Existing shader-object ownership/fence controls, pre-module worker controls and prepared-fragment owner controls also pass.

`test-vk-shader-object-owners.py` checks the actual raw create-info and adoption helpers, including descriptor/push-range ABI, source/layout refs, partial failures and GPU retirement. Production shaders/glsl/draw objects compile. Repeated cold/warm gameplay, fresh-process GPU restore, renderer changes and native driver timing remain **unqualified**. The private candidate must not be published as recovery evidence.

## Current-target retention follow-up

A real-file fixture confirmed that the generic union merge admitted all 64 disk records before applying the cap to new records. A full old-target section could therefore permanently exclude genuine observations for a changed compiler target, despite those old records being rejected by the renderer loader.

Only newly observed actual native draws mark the current-target table dirty. Shutdown requires a known title and refills the table from that title's validated current-target disk records before atomically replacing section 4. This covers observations before title identification or initial seed service and late normal seed loading. Existing observations and valid history are deduplicated exactly, with the established 64-record cap and admission order; unbounded per-target storage is not introduced. A full valid current-target table continues to decline additional entries. Older-target records may be replaced when a current-target observation is written. Sections 1-3 and unknown unrelated sections remain byte-identical through the existing streamed rewrite. An unchanged session makes no native-section write, and failure leaves dirty state set for a later attempt.

`test-vk-native-fragment-seed.py` executes the actual parser, merge, stream writer, demand loader/capture and write helper against temporary real files. Its file-map boundary reads owned test storage; production mapping behavior is not inferred from that fixture. It reproduces the old-cap failure, checks unknown-title/partial-table/late-load histories, write-failure retry, unchanged no-write, current-target saturation, real temporary-file replacement, and unrelated sections. Six executable faults protect those behaviors. CPU-only functional evidence does not change the prototype's unqualified GPU/performance status.
