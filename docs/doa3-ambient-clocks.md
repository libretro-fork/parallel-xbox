# Aquarium and forest animation clocks

The verified USA patch adjusts the aquarium's independent fin and bob clocks
and the forest's random leaf rotation steps. Aquarium spline travel retains
the existing duration correction. The stage and selected guest cadence own
each change, including temporary native timing during transitions.

The bob phase retains eight fractional bits. Its native tick advances the fin
age, preserving the game's discrete fin poses. Forest rotation keeps two
random draws per particle update, with the original distribution scaled to
the selected guest cadence. Particle translation retains its existing timing.

OFF and stage changes restore the original callers. Installed helper bodies
remain in verified alignment padding until the executable reloads, allowing
a suspended guest return address to complete safely. Executable fingerprints
accept original padding or the exact installed helper. Unknown code declines
the patch. Reads and writable RAM mappings are validated before any write,
and ordinary executable writes invalidate translated code.

Private Windows Vulkan captures from unchanged slots 5 and 6 exercised both
90 and 120 FPS. Aquarium fin age advanced 180 ticks over approximately three
seconds in each capture. Bob phase advanced every guest draw. Temporary
native cadence uses the original clock. Leaf rotation captures preserve the
native mean rotation per second while scaling individual high-rate steps.
These observations cover the sampled stage routines and restored saves.

The ordinary timing suite checks installed helper and caller mutations.
Its optional private USA XBE input validates the executable fingerprints and
caller restoration forms. Physical scanout, whole-game performance and
shader cold-first-play recovery remain unqualified by these captures.
