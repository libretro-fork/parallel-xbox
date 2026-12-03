# DOATEC tank animation lifetime

The extra Kasumi model in the DOATEC tank is a separate actor at `4BCF80`,
not either foreground fighter. Its animation clock already advances by the
selected timestep. The stage35 controller instead decremented its independent
`890BC4` lifetime once per rendered update, and recreated motion790 every120
updates. Actual eight-second captures and complete original stage/controller
CPU execution reproduced reset clocks80.3346 at90 and60.5013 at120, versus
119.001 at native cadence.

The retained constructor/countdown owner uses exact sixth-native ticks.
Bit15 of the existing private lifetime word marks a constructor-established
owned epoch; the remaining15 bits contain120/180 native ticks multiplied by6.
The consumer subtracts6/4/3 at60/90/120 and saturates expiration to zero.
Its original zero test and zero initializer remain valid. No other consumer
uses this word. Both replaced instructions remain single instructions of the
original6/7-byte lengths, and the helpers remain installed through OFF.
The countdown preserves registers, x87 state and native DEC flags, including
its preserved carry flag. The constructor preserves its input AX and flags.

An older save's unmarked countdown is not reconstructed from an already
inconsistent animation clock. It retains one original partial cycle until the
next genuine constructor creates the owned epoch. This can leave one last
short restart after loading such a save; all subsequent stage lifetimes use
native time. No guest counter is converted at an arbitrary suspended solver.

Validation before integration:

- `python3 libretro/tests/test-doa3-tank-execution.py`:25,944 actual i386
  constructor/countdown ABI contexts, all three rates, carry0/1, both epochs,
  terminal values0..1080, registers, stack, x87 and arithmetic flags.
- `CFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" python3
  libretro/tests/test-doa3-tank.py --xbe <private-USA-XBE>`: exact265-byte
  packet ceiling, complete native/owned source identities, per-byte source and
  helper corruption, mixed caller rejection, retained OFF and idempotence.
- Private execution of the complete original stage11278E and clone98330
  paths using the frozen Dec3 state33 RAM: steady lifetime periods120/180/240
  updates at60/90/120 after the legacy partial cycle.

Physical candidate playback and full proposed-image integration still need
qualification. This does not qualify shader cold-play performance, fog,
foreground cloth, or every extra actor's animation.
