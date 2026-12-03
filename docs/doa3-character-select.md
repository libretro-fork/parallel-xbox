# DOA3 shared blend timing

The supported USA build shares8C650 between character previews and combat.
This owner controls both its preview branch and its rounding instruction;
command/controller patches do not compete for8C6A6.

Character select is top-level state0, menu3. The ordinary path clears local
elapsed time each draw; half/two-thirds steps then truncate to zero forever.
The verified slot23 preview stayed at source pose80 with countdown10. For
this menu, the single two-byte66 90 NOP enables the existing fractional path
and its action-owned4BC348 residual. Other menus retain the native JE.

Combat's fractional path originally adds0.5 before integer conversion. That
rounding can consume the first half-step early and shorten a command-related
blend freeze. Epsilon fixes the verified unit-speed controller, but globally
changing this operand also changes native rounding for special-speed actors.
A retained per-actor helper therefore replaces the six-byte FADD with one
six-byte CS CALL. It preserves all general registers and arithmetic flags.

The helper selects the existing epsilon only at effective90/120 with the
owned fractional flag1, actor index0/1 and actor speed exactly1. Preview also
requires state0/menu3/group0. Combat requires state1/group2 or3, animation
speed1 and controller rate1. Groups96/98, other indices, rates, flags, scenes
or nonunit factors execute the original FADD0.5. No controller speed is
rewritten and no command window is narrowed. The source FTOL call remains
unchanged immediately afterward.

Three coherent forms are accepted: native JE plus native FADD, native JE
plus scoped helper, and preview NOP plus scoped helper. Preview NOP with
native FADD and the older private two-NOP encoding are refused. Native,
90/120 and OFF have equal instruction boundaries at both seams. Native PAL
retains original arithmetic. The helper is installed in29 guarded original
RET/alignment blocks and remains immutable through OFF so suspended PCs and
return addresses continue to name valid code. OFF restores native JE/FADD;
no extra VMState field, actor residual, allocation or guest pointer is added.
All changed ranges are reserved as ordinary writable RAM before executable
stores, which invalidate translated code. This instruction-boundary property
does not substitute for the shared safe-adoption checkpoint when changing
live guest clock domains.

The focused real setter fixture checks660 scene/rate/ownership transitions,
every mapping failure, aliases, ROM/device/short mappings, idempotence,
retained helper ownership, OFF and fresh-load restoration. Optional original
USA code checks reject798 independent guard mutations and run identity
through the actual page-bounded RAM reader. GCC, Clang nonrecovering ASan/
UBSan and emulated ARM64 run the same wrapper fixture.

The public freestanding i386 execution test runs the actual owned helper
and CS CALL with no game bytes or32-bit C runtime. Its9,216 cases cover
actor/group/rate/three unit-factor combinations, preview/native scoping,
x87 result, flags, registers and stack. Three deliberately broken controls
must fail. It also runs with Clang and qemu-i386. The separate objdump check
requires native/high saved-PC boundary sets to match and rejects two NOPs.
Whole-core command/preview qualification of this joint candidate remains
pending; the earlier preview-only captures do not certify its combat scope.
