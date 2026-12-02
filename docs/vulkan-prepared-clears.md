# Prepared Vulkan masked color clears

The existing opt-in prepared Vulkan vertex option also admits two optional
shader-object utility owners when the renderer has enabled its complete
shader-object and dynamic-rendering feature set. Defaults are unchanged.

The vertex and fragment words are the existing immutable full-screen and solid
white SPIR-V modules. Each word lend ends when native creation returns. Each
successful stage owns one bounded startup ShaderModuleInfo allocation and one
native object. Both stages must be ready before publication; failure releases
the partial owners and leaves the classic masked-clear path available. There
is no utility job queue, source clone, cache schema change or draw-time utility
creation. Full-color and depth/stencil-only clears retain their existing
attachment-clear route.

A partial-color clear binds a complete stage set, including null geometry and
tessellation stages where supported. Its independent dynamic state preserves
the existing constant-color/alpha blend and exact channel write mask. It
disables depth/stencil draw writes; requested depth/stencil clears still execute
as attachment clears. The existing surface owner supplies attachment views and
layout transitions. The clear rectangle and blend constants remain in the
existing clear caller.

Dynamic and classic scope changes close the preceding scope. Utility binding
invalidates ordinary dynamic/vertex-input snapshots and requests complete stage
rebinding. Unsupported admission and subsequent ordinary-route fallback retain
the correct classic utility path, including its explicitly tracked synchronous
PSO misses.

Each recorded utility use takes the existing intrusive GPU reference for the
next submission serial. Renderer publication is a separate reference. Releasing
publication cannot destroy recorded/submitted consumers; existing settled
serials and slot fences retire their references. Reset/unload uses the existing
renderer finalization and reference retirement, without a new wait primitive.

## Executable evidence

The classic image fixture remains intact: 768 workloads, 1,548,288 exact
channel/depth/stencil comparisons and 336 counted classic PSO creations.
The prepared fixture reuses that image matrix and imports production startup,
binding, dynamic rendering, clear selection and intrusive retirement functions.
It also executes the actual ordinary shader-object binder using distinct native
test owners and a deterministic modeled guest-register caller. Ordinary shader
translation, descriptors and guest gameplay are outside this fixture.

The matrix covers every RGBA mask and Z/S flag combination, RGBA8/BGRA8 color,
D32_FLOAT_S8_UINT depth, 1x/2x/4x resolution scales and clipped rectangles. These
scales are not native multisampling. It executes ordinary -> clear -> ordinary,
first/second startup-stage failure cleanup, repeated clear reuse, publication
release while recording and fence retirement. The prepared path records zero
classic PSO creations and no post-startup shader-object creations.

Required faults reject widened masks, wrong clear color, lost ready selection,
lost GPU owner retention, lost complete clear stage binding and failed startup
publication. Every fault requires its exact assertion marker; a generic crash
or validation message does not count.

Run:

    python3 libretro/tests/test-vulkan-masked-clear.py . gcc
    python3 libretro/tests/test-vulkan-prepared-clear.py . gcc

The native fixture requires shader objects and dynamic rendering. Missing
features are unqualified, not a software substitute or passing skip. --keep
retains generated sources, binaries, stdout/stderr and JSON evidence. A
validation-disabled native hardware result is distinct from a validation run.

## Qualification limits

This bounded utility removes one draw-reachable creation family only when its
ready opt-in route is admitted. Other shader-object demand creations and
classic fallback misses remain open. No allocation-free whole-game or
cold-play recovery claim follows from these work counts.

A separate instrumented DOA3 boot/first-fight investigation recorded no masked
color pipeline requests. This utility therefore does not explain that scene's
hitches. Repeated matched cold/warm gameplay, fresh-process restoration,
lifecycle qualification, compiler CI against both required references and
allocation/tail-latency measurement remain required before runtime delivery.
The shader/PSO cold-play status remains BAD/open.

## Current-main first-use and ownership controls

Current main 2e6d7531bed still reaches create_clear_pipeline from begin_pre_draw
on the first masked-color clear cache miss, where vkCreateGraphicsPipelines is
synchronous. Renderer sources remained unchanged from the earlier 71f1 prototype;
this isolated candidate completes that earlier utility design rather than adding
new combiner admissions or attributing DOA3 hitches to an unobserved clear path.

The new CPU gate imports actual startup, pre-draw selection, clear binding and
intrusive reference/retirement functions and links the real immutable SPIR-V.
Typed API captures check 8070 enabled/disabled/failure/feature/mask/scale/reuse
cases. Ready clears request no post-startup shader objects, owner allocations or
classic pipeline creation. Each ready clear retains both native owners once for
the recording serial; releasing publication leaves them alive until the settled
serial retires their last consumer. Seven faults fail exact expected assertions:
partial publication, incorrect first-use fallback, lost GPU reference, widened
mask, absent fragment stage, stale ordinary state and premature retirement.
Native ASan/UBSan and emulated AArch64 UBSan pass these controls without loading a
Vulkan driver. The CPU fixture models classic pipeline/render-pass helpers and
does not substitute for the separate real Vulkan image/validation fixture.

The existing ordinary shader-object state/admission/owner tests remain required.
No shader text, SPIR-V word, shader-state key/schema, default opt-in policy or
classic fallback algorithm changes. Actual performance, driver allocation,
startup cost, physical image validation and cold/warm gameplay cannot be inferred
from CPU API counters. Parent/verified-LKG compiler comparisons and the existing
failed/unqualified regression ledger remain open until separately measured.

## Source-bound native validation

An independent reviewer ran the exact frozen candidate on an RTX 5090 with
Khronos validation enabled. Clean reference 2e6d753 and candidate classic paths
each passed 768 workloads and 1,548,288 exact color/depth/stencil comparisons,
336 classic PSO creations and zero validation errors; all eight classic faults
returned their exact assertion with exit 1. The candidate prepared path passed
the same 768 workloads and 1,548,288 comparisons, zero classic PSOs and no
post-startup shader-object creations, with zero validation errors and all six
required numerical/ownership faults. Production ordinary shader-object binding
and dynamic scope execute around the utility; the ordinary guest-register
caller remains explicitly modeled. These are native fixture results, not
whole-core gameplay, latency or complete draw-critical compliance.

The initial attempt failed before workloads because the validation layer was
not discovered. Another classic production matrix passed, but its intentional
wrong-mask process printed the expected marker and hung during Windows _Exit
DLL teardown. Both attempts remain rejected/unqualified in the retained ledger.
The shared test assertion now flushes stderr and uses TerminateProcess only on
Windows failure; other platforms retain _Exit. Native runners retain captured
stdout/stderr and a timeout marker before raising TimeoutExpired. A timeout is
never counted as a passing control. All updated reference/candidate controls
exited 1 normally through this explicit test failure path.

Provenance is retained in work/clear-native-qualification.json, SHA256
97087a0ea2095ee09de845982c63db4a82fad7f84b188eb27ced4f877b330ae0.
It records compiler, private layer discovery/path/hash, exact source hashes,
production counts, fault outcomes and the rejected initial attempts. The
private layer was explicitly selected with VK_LAYER_PATH; no validation-disabled
run is substituted. Four live objects per native oracle configuration include
the utility pair and a distinct test-only ordinary pair. Cumulative startup
creation attempts include intentional partial failures and are not separately
reported as a two-object total.

Shader CI now runs the actual prepared image oracle in its software utilities
job for introduced candidate revisions. Unsupported shader-object/dynamic
rendering capability fails as unqualified rather than becoming a passing skip.
CPU/native contracts use fixture and recursive runtime-advertisement scope,
including relocated selectors and missing fixtures. Git history rejects removal
of previously introduced coverage; historical pre-feature revisions still run
their classic oracle. The scope test preserves 258 existing cases and adds 384
relocation/partial/fixture cases plus an introduced-coverage deletion control.
Compiler/PSO comparison against parent and separately verified accepted LKG,
allocation/first-use latency, restore and repeated cold/warm gameplay gates
remain distinct and open. The enabled performance status remains FAILED.
