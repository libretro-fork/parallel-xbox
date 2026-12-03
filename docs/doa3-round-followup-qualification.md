# DOA3 round transitions and Y+B throws

This follow-up targets the verified USA executable and the user's slot40,
plus a matched-input training case for Retropad Y+B. It does not claim that
every cinematic, throw or physical presentation path has identical samples.

## KO investigation

Slot40 starts in KO phase2 with gate5/cache5 and an already-cleared display
clock (-1 remaining, zero elapsed). Its KO patch sites are native despite a
120 FPS game rate. The original dispatcher therefore does not reconstruct
that already-finished event when the state is loaded, including with OFF.
No guessed display resurrection is added.

A fresh process using2366175 advanced the same state through another fight.
The next KO constructed354 sixth-ticks, advanced by3 per actual120Hz Present,
and expired normally after119 positive-clock callback observations. Twelve
source-executed reconstructions at60/90/120 also passed. Original normal Start
skip paths publish a different UI gate before the next KO; executing those
reset instructions and the dispatcher from stale kind5 correctly reconstructs
the next display. A new repeated-KO failure has not been reproduced.

The DLL remains loaded until RetroArch exits. An updated file on disk does not
identify a previously running instance, so testing a new build requires a full
frontend restart. Slot40 alone cannot establish the version that cleared its
clock. This is a provenance limit, not a claim about the user's session.

## Winner Start presses and replay

The reproduced input defect is in winner phase3. Its native-countdown task
occasionally waits two high-rate draws, while the input producer publishes
Start as a one-draw edge. A valid50ms press can disappear between task turns.
At90/120, the tested first timing phase passed and the adjacent phase failed.

The retained wrapper splits only those double waits into two native yield1
calls and checks the original routed-human/partner Start conditions between
them. A valid edge returns to the original task's skip and cleanup path.
Otherwise both waits complete. No gameplay pad/history fields are changed.

The corrected candidate accepts all four timing-phase cases on the actual
pressed edge. Unskipped winner duration is exactly the predecessor's449 guest
Presents at90 and598 at120, with no repeated native-rate fallback. A first-split
save accepts Start immediately on fresh120 restore; restoring it with OFF
stays native and finishes the countdown. Both architectural split return PCs
are checked against actual scattered CALL+5 addresses in execution tests.

Replay phase4 uses a separate eligibility gate and ordinary one-draw waits.
In slot40, that gate opens within33–50ms at all rates and a matched later Start
press is accepted at OFF/90/120. No separate delayed replay gate was reproduced.

The initial unpublished a60 prototype used the following fragment's instruction
label instead of the second CALL's architectural return address. It fell back
to native repeatedly and shortened winner timing. That prototype is rejected;
its files remain separate. The corrected source and execution negative control
detect the original return-address error.

## Camera and publication

The Y+B case performs startup312 and throw132/133, using the generic mode3
camera VM for68 native frames. The previous fighter/action whitelist omitted
it. Admission now follows the guarded common battle VM contract. The existing
120Hz period correction and90Hz native scripted-camera fallback apply to it.
See `doa3-throw-camera.md` for matched-clock and actor-relative focus results.
No terminal clamp or new camera-history state is added: the small final eye
difference is the original publication of a legitimate intermediate work sample.

## Ownership and checks

Fresh winner admission first prepares510 immutable legacy-helper bytes at
native cadence, then publishes the complete598-byte high-rate upgrade. The
aggregate counts the wait's actual excess over522 inside the existing305-byte
camera/KO scene ceiling. Its8191-byte bound and16384-slot index are unchanged.
The combined regression exercises both native preparation and high publication,
alongside map/alias failures and full proposed-source validation.

All907 retained helper intervals pass payload, source,16-byte predecessor and
overlap checks. Source/ABI controls, original-executable mutations and sanitizer
checks cover both saved return PCs, retained OFF and staged ownership. The
existing renderer cold-first-play regression remains BAD/unqualified; these
gameplay correctness checks do not certify its recovery or physical scanout.
