# Vulkan seed word publication

This candidate adapts the private final-input and FIFO-dispatch work to
`9e919abb7ff`. It changes completion service, not shader text, module keys,
cache schemas, native owner creation or the correct synchronous fallback.
The shader/PSO performance gate remains FAILED and cold first play BAD/open.

## The missed service points

The parent releases `vk_seed_pending` immediately after submitting its final
state. The worker may finish later. `vk_seed_step` then returns before draining
that result, so an exact module lookup can emit SPIR-V again even though the
worker already published its words. The candidate services outstanding word
credits before this return. Native pre-raster adoption remains separate, so
the late-input path does not call `vk_pre_service` a second time.

Guest flips also do not necessarily occur between worker publication and the
next ordinary draws. Shader-object mode now offers completion service from
`pgraph_vk_process_pending`, before its pending work and subsequent methods.
This is the render/PFIFO owner, under the existing PFIFO lock and DSP borrow;
it is not a new consumer thread or a draw-side wait.

Each invocation accepts at most twelve complete module records and four
completed state tails, further limited by existing free ready slots. It does
not evict or unreference a ready owner under that lock. Full ready storage
defers optional work to the existing full drain, whose eviction policy stays
intact. The cap is per invocation: the outer PFIFO loop may invoke pending
service more than once. State-tail handling still uses the existing linear
1024-entry tracker, up to 4096 probes for four tails (4090 in the fixture's
last-four-slot case). This is bounded traversal, not a constant-time lookup.

The consumer borrows a complete SPSC record, copies its one or two wrapped
spans directly into its final free ready slot, publishes the ready count,
then ends the queue lend. No additional record-sized staging owner is used
on this hook. A nonempty short lend is explicitly abandoned with zero
consumption. Producer fallback publication now uses the queue's all-or-zero
pair writer, including across wrap, so a failed publication cannot leave a
partial pointer/key record. Failed publication returns its source reference.

The immutable queue record owns its referenced `ShaderSource` until the ready
table accepts it. The exact hash plus full key transfer that reference to the
module initializer; collisions do not transfer the wrong source. Existing
clear/quiesce/finalization releases outstanding owners. Empty, disabled,
classic-route and finalized pending hooks perform no queue read. The hook
does not create native resources, invoke a compiler, allocate, wait, scan a
cache file or change guest time.

## Verification and limits

The extracted tests use the current production key/source layouts, actual
SPSC implementation, actual FIFO prefix and completion/take functions.
`test-seed-completion.py` covers eight delayed final batches, split final
states, 258 exact source owners and six exact failure markers.
`test-seed-dispatch.py` covers one-to-three-stage FIFO progress, caps, partial
and wrapped records, single final-owner copies, saturation, lifecycle and
thirteen exact failure markers. Historical applicability checks refuse a
missing implementation or fixture after introduction; older revisions that
never introduced the feature report that fact explicitly.

Native Windows UBSan-trap, Linux ASan plus fail-fast UBSan, and emulated
AArch64 UBSan-trap passed both new suites and their fault controls. Existing
Windows producer and full-drain suites retain 20000 publication schedules,
196608 concurrent producer records, 1024 drain schedules and 393216 concurrent
drain records. Existing pre-module ownership/backpressure controls also pass.
MinGW has no ASan runtime here: the first unconfigured ASan link attempt
failed, and Windows ASan is unqualified rather than counted as a pass.

Prior private physical evidence applies to its exact historical binaries,
not this adaptation. Final-input service alone changed sixteen menu ready
lookups from zero hits to eight hits, while all sixteen native creations
remained. Seven remaining exact keys had been published before their lookups
but had no intervening guest-flip service. That motivated this bounded hook;
its later physical comparison was deferred and is not a measured zero-miss
result. Current whole-core build, CI compiler/last-known-good comparisons,
fresh-process restore and repeated physical cold/warm gameplay remain
unqualified until run on this exact candidate. No latency recovery is claimed.

## Remaining draw-critical work

The ordinary module initializer still calls `vk_module_spirv` on an uncovered
word miss and then creates a `VkShaderModule` or shader object. A word-ready
hit avoids emission, not `vkCreateShaderModule` or `vkCreateShadersEXT`.
The classic pipeline path still creates missing GPL pre/fragment libraries
and final graphics pipelines synchronously (`gpl_get_pre`, `gpl_get_frag`,
ordinary pipeline miss). OpenGL likewise retains uncovered compile/link and
generator-completion waits. Utility and unsupported family paths remain part
of the same open audit. Native preparation needs exact live-state admission,
ready owner publication, generation/lifetime checks and independent physical
qualification. The separate learned-native follow-up is documented in
`vulkan-learned-fragment-worker.md`; word publication itself does not broaden
the prepared shader family or provide native-ready ownership.
