# Ninja Gaiden Black - Unlocked FPS

Patch Manager > Unlocked FPS (Experimental), for the USA release (title
0x5443000D): OFF, 90, 120.

## How the game keeps time

The frame loop is at 0x30e145. Each frame it reads the pads, runs the
task scheduler (0x30c9d0) and draws. The scheduler runs every task (18
slots of 0x20 bytes at 0xd21c00, each a fiber) `step` times, `step` being
the dword at 0xd21e70: 1 where the game shows 60 frames a second, 2 where
it shows 30 (the presentation interval is switched with it, 0x16b420 and
0x16b440). A run of the tasks is a sixtieth of a second.

What a run moves is scaled:

| | |
|---|---|
| 0xdb988c | float, 1.0: the speed. 141 places read it (animation advance is `frames += rate * rate2 * speed`, 0x188ae3 and 0x18e8ec; 17 places divide by it) |
| 0xdb9ada | byte, 60: runs a second, for what is timed in seconds. 110 places read it |

Both are set in one place (0x167330), to those constants.

## What the option does

1. The frontend is asked for the rate and the console's vertical blank
   runs at it (the cadence code Dead or Alive 3's option uses).
2. The speed is set to 60/rate and the byte to the rate. A run of the
   tasks is then 60/rate of a sixtieth, and everything the game scales
   keeps its pace.
3. What the game counts in whole runs would go rate/60 times too fast.
   Those counters are held to 60 counts a second: code in the unused end
   of the XBE header's page (0x10c00, `patches/ngb/xemu-ngb-fps-code.asm`)
   keeps a flag that is set on the runs that complete a sixtieth (every
   second run at 120, two of three at 90), and each counting place is
   rewritten to call a routine that counts when the flag is set.

Held so far:

| place | what |
|---|---|
| 0x30ca19 | the scheduler, before each run of the tasks: the flag |
| 0x188ad7, 0x191667, 0x191866 | a character's ticks in its motion (word at +0x14 of its state; some 80 comparisons read it) |
| 0x18e8e3, 0x191717, 0x191916 | the ticks left of a hit's stop (word at +0x2644) |

The patch keeps nothing outside the guest: every frame, between two
slices of the processor, the rate the game is at is read back from it
and brought to the setting (the code is not changed while the processor
is inside a place that is rewritten). The game setting its speed again
(a new scene) and a state loaded from another rate are the same case.

## Not done

- The other counters kept in whole runs. There are some 500 places that
  add or take one from a counter in memory (71 `inc word`, 214 `inc
  dword`, more through a register): enemy AI timers (the word at +0x21c
  of an enemy is counted in some 20 places), effects, the rest. Each has
  to be looked at: a counter of runs is held like the ones above, an
  index or a reference count is left alone.
- The camera, cloth and particles, where they are not scaled by the
  speed. Seen so far: after a second of running to the left the camera
  has turned slightly less at 120 than at 60.
- Input is read every run, so its latency is shorter at the higher rates
  (a run started by the stick begins some two sixtieths earlier at 120);
  windows that the game counts in the ticks of a motion are held.

## Method

- Counters of runs are found by comparing the system RAM after N and N+1
  frames, and their writers with a write watchpoint on the address.
- A change is measured at equal game time: OFF after 5+n frames against
  120 after 5+2n and 90 after 5+3n/2, from the same state and with the
  same pad held.
