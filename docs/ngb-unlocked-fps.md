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
3. What the game counts in whole runs, or takes for granted about a
   run, would go wrong. Code in the unused end of the XBE header's page
   (0x10c00, `patches/ngb/xemu-ngb-fps-code.asm`) keeps a flag that is
   set on the runs that complete a sixtieth (every second run at 120,
   two of three at 90), and places of the game are rewritten to go by
   it, to do without a shortcut, or to read a constant that fits the
   run.

| place | what |
|---|---|
| 0x30e1e1, 0x30ca04 | where the pads are read, before each run of the tasks: the flag is worked out here, and the pads are read (0x30d990) on the runs it is set. The two calls after it still run, so a button is newly pressed on one run only, and that is a run the characters act on |
| 0x30ca49 | the scheduler, at each task: the task of the game's events (0x2df590: who comes in when) and the task that steps a cutscene (0x1dbee0, there while one plays) are run when the flag is set, and not counted down otherwise. A cutscene's first cut came after 103 sixtieths at 120 where it comes after 205, with its voices at their own pace |
| (0x30ca49, the code's `held` and 0x25ea21) | a third task is run on whole runs: what a level has happen (0x297250: for each thing that is going on, its count of frames at 0xd6a220, 0x297580, and its routine, 0x297760, by the table at 0x442a48 - the engine room of state 24 blowing up is one, with a count of its own at 0x907ce4). The counts went by the run: what a level has happen happened twice as soon at 120. |
| (0x30e1e1, 0x30ca04: the pads' routine) | while a cutscene plays (the cutscene's task in use: bit 0 of the byte at 0xd21c40), and while there is no play to pace - the play's task at 0x320e0 not in use (the title, the game over screen) or standing still for a menu, a map, a shop or a message (bit 0 clear or 0x20 set in its flags, the byte at 0xd21c80) - the game runs as it does at 60: every run is a whole sixtieth at the game's own speed (speed 1.0, 60 runs a second, the game's fall constants), and a run is not begun before the vertical blank it is due at (the game's count at 0xd21738; two blanks a run at 120, two and one in turn at 90), so the picture stays up for the frames between. The first run after it the rate's speed, runs a second and fall words are put back. Its code has things happen on the frame its count (0xdb9ad0) is at, in parts that run every frame; with the count held between two sixtieths those happened twice. One scene (state 57) takes 400 of a pool of 511 handles at its frame 0xf1 (0x287581): taken twice, the game stopped in the pool's own trap (0x2988b0, a jump to itself). The screens without play draw as they run and count their own frames (a held direction's repeat, the game over screen's fade in): run every frame they went at the rate, held to whole runs their frames between were black, and the game over screen, drawn by neither way on every frame, flickered. The first such run is due as many blanks after the last run of the rate's as it is worth, and what that run left owed of a sixtieth is dropped: it came the frame after, half a sixtieth early at 120. A movie (the task at 0xd21de0 held, the draw task with it) is shown a frame every other blank of the game's sixty, as his death is: a run of it is worth 3 blanks at 90 and 4 at 120 (the routines at 0xd3e61, 0xd5741 and 0xd5ab1, in the padding after functions, called by the code). It was run every sixtieth, twice for each frame of the movie. The wait for the blank a run is due at is slept (the game's SleepEx(1, 0) at 0x32b013, by the routines at 0xf7e01 and 0xd8f81, in the padding too): the code turned on the spot till the blank came, which kept the game's other threads from running for most of every frame of a movie, and the game stopped when the movie was over. |
| 0x29680 | the note of where a character was (+0xc40 of its object, taken from the character before each run): taken every run, as the game does. (For one on a path laid out for it, state 0xff at +4 of its object, it was once taken on whole runs only, which let the riders land but cut their leap short: 65 % of the way at 120, a third of the height. What kept them from landing is at 0x191532) |
| 0x46765 | the camera's step along a path laid out for it (0x435a0, one of the ways the camera's task at 0x466c0 works: a level's opening shot): taken when the flag is set. The shot was over after 60 sixtieths at 120 where it lasts 120, and the place was shown without the player until the events caught up. The other ways (the camera that follows the player) run every run |
| 0x1fdfe2 | how long the essence counter's flash has lasted (the HUD's update at 0x1fda60): the game takes it as 120 less what is left of a count it starts at (runs a second * 120 + 30) / 60; it is worked out as the runs since the count began, in sixtieths. At 120 the flash started 130 steps out, covering the picture, its fade wrapping round every ten frames |
| 0x23171f | a prompt (what a button does here, as over a body): the events' task asks for it each time it runs and the HUD's task (0x2316e0) takes it down on a run nothing asked for it (the word at 0xbce04c). With the events held to 60 runs a second it was taken down and put up again every other frame at 120, never past the start of its fade: the frame without its words. The look is taken when the flag is set. |
| 0x1ebe1a | how far a piece of the screen's text is into its fade or move (a count of runs at +0x24 of the piece, stepped by the text's update at 0x1ebdc0): stepped when the flag is set |
| 0x2af77 | is the character hit (0x15fb0, asked in what is done for each character before its action, 0x298f0 by way of 0x2aeb0): asked when the flag is set, as the action of the one who hit is run; between, it is not hit. Asked every run, a grab that landed between two sixtieths put the one grabbed into its motion half a sixtieth before the grabber went into its own; the two motions then ended a tick apart, the bite's loop began again just before the grabber let go, and the player stayed on the ground losing health with nobody on him. (0x32152, the call of 0x298f0 itself, was held to those runs first and is kept as a place that calls straight on: the rest of 0x298f0 sets up the pose that is drawn, and without it every other frame at 120 showed the player in another pose.) |
| 0x29307 (0x252841), and 0x2af77's routine (0x252ab1, 0x255041) | who hit the character. What the hits found in a run (0x146af6 of the task at 0x151150 writes who, at +0xd0 of the 0x210 bytes a character has at 0x58a3a0, and takes it out again the run after) is read into the character's object the run after (0x2a750, called at 0x29307: +0x600 is 2 for a hit, +0x608 who) and read over every run; what is done about it comes of the question above, which is asked on whole runs. A hit read on a run between two was read over before anything asked: at 120 that was every hit found on a whole run, half of them, and at 90 a third, his and theirs alike, with nothing to show for a blade going through. Between whole runs a hit just read is marked now (the byte at +0x606 of the object, which the game does not use), and the read of the whole run after leaves a marked one where it is and takes the mark off. (Asking between runs instead would bring the grab above back.) |
| 0x2af6b (0x257a71) | what a character that is not his decides (0x112f0, called for each before the question above: it empties what the character asks of itself, at +0x7a0 of its object, and runs the character's script of when to do what, 0x11840, over the words at +0x7dc; the script counts its waits in them once each time it is run, and takes its chances by the difficulty, 0x1393e, each time): on whole runs. Run every run, an enemy's waits were over in half the time at 120 and it took each of its chances twice a sixtieth: they came at him, guarded and got out of the way twice as readily. Between whole runs what it asked of itself the run before stands. |
| 0x2af61 (0x258991) | the motion a character goes on in when one is over, or when its script names the next (0x2b280: it asks, 0x15fb0 with 1, and puts the character in the answer). It follows 0x2af5c, which puts the character in the motion it waits in and is run on whole runs; asked on the run between, before that, the answer was the motion before the one that ended. Getting up from the ground (0x495, from lying in 0x487, at the press of A) ended in lying down again, every time. On whole runs. |
| 0x47b2e, 0x47b36 | what the right stick turns the camera round the player by in a run, and tilts it (the follow camera, 0x479b0: the stick's curve times the constants at 0x4152ac and 0x41492c): times the speed. It turned 2.17 degrees a sixtieth at 60, 3.25 at 90 and 4.3 at 120; walking goes by the camera, so the player turned sooner too. |
| 0x4fa3c | the same through his eyes (0x4f800): the factor of turn and tilt, times the speed |
| 0x4f821 (0x2941f1), 0x4f9a4, 0x4f9d4 (0x295b21) | through his eyes (R3, then the right stick: 0x4f800): how far the look stick has come is eased to where it is by an eighth of the way left (0x4f90d) and the width of the view to the narrow or the wide by a quarter (0x4f9a4, 0x4f9d4, while the bow is drawn), every run: the eighth and the quarter the speed's part of them. Looking up for 40 sixtieths in state 1 the view had turned 39.5 degrees in 30 sixtieths at 120 where it turns 35.6 at 60 |
| 0x40f21, 0x41065 (0x25e571) | the camera's shakes (0x429b0, called by the camera's two ways of following: six of 0x40 bytes at +0x1f4 of the camera, 0x4b3810, each with a length in frames, a count of them, a period, and a turn stepped by 65536 over the period, with a new chance drawn each time round). Stepped every run, a shake was over in half its time at 120 and shook twice as quick. On whole runs. |
| 0x2cb1a1 | the step of what a level has that moves by itself (0x29c9f0, one of the calls the task at 0x2cb080 makes for each: a swinging spiked ball, as in the second state 52): taken when the flag is set; it was taken once a frame, so the balls swung twice as fast at 120. The whole task was held to those runs first: the call after it (0x29f500) sets up how the room is lit, and left out on the last run before a message stopped the play, the walls and floor were drawn with a light on and came out black for as long as the message was up (state 54). |
| 0x152a9e | the way an arrow (or what else is shot or thrown) flies in a run (0x1598d0, called for it in flight by 0x152a30 of the task at 0x1516b0, moves it by what its motion gives a sixtieth): from where it was, the speed's part of that. An arrow flew 1.5 a frame, 3 a sixtieth at 120. Its step is made shorter and not left out between two sixtieths: what it hits and what comes of the hit go from one run to the next both ways, and taken apart from each other the arrow went through the player, or hit and flew on. Not in the run its script goes on to its next part (the word at 0x277c of the character no longer the one at 0x277e): that run it is put where it starts from. A fireball (state 69) was put half the way up from his hand, 0.5 where it is 0.9, and flew in under the boss it was thrown at. |
| 0x2af5c | a character whose motion is over is put in the motion it waits in (0x2b770), and then asked what it does next (0x15fb0, on whole runs: see 0x2af77): both on whole runs. Done every run, a motion that ended between two sixtieths left the character drawn waiting for a frame before its next motion began (the boss of state 63 between every two of hers). |
| 0x2930c | what a character counts of frames since it was last aimed at, or no longer is (0x2a950, called for each by 0x29140: the words at 0x1f8 to 0x1fe of its object, which what it does next waits on, read at 0x1816f to 0x184ee): on whole runs. Counted every run, an enemy's waits of so many frames were over in half the time at 120. |
| 0x1965c0, 0x1965d0 | a fall keeps its last step and adds to it, and the step is kept no longer than 0.5: the speed's part of 0.5, a step being the speed's part of a sixtieth's. Left as it was, a long fall went on gaining speed to twice as fast at 120. (From the code: no state here has a fall long enough to measure it.) |
| 0x32117 | what the play keeps of the pads from run to run (0x32770 and 0x32a50, called by the play's task at 0x320e0 before the characters): where the stick was the last 30 runs (turns and flicks are looked for in the last 22 and 10), how long it has been where it is, how long a press is still taken (a count down from 12 at 0xdb9f82), how long each button is held (0xdba04a on) and how long ago each press before was. In the runs the pads are read in, the whole ones: stepped every run, all of them were half as long at 120. |
| 0x32121 | which way the play takes the pads (0x32ec0, the next call of the play's task): it counts how long it has taken them the way it does (0xdb9cbc, which an enemy's next move can wait on, read at 0x180d6) and counts down from 30 after the stick is pushed (0xdb9cbe). In the whole runs, as the pads: both went twice as fast at 120. |
| 0x1fac82, 0x1fba84 | what pulses in the HUD: ten phases at 0x8db10c, each stepped where it is drawn (0x1fa990's two callers). On in whole runs: a frame's step is the patch's `whole` (0 or 1) and no longer 1. Their two routines (12 and 11 bytes) are in the padding after two functions, at 0x1fa2e2 and 0x1fa982, the header's page being full; they are places like the others, the game's bytes there 0xcc. |
| 0x1483c0 | a character is pushed out of what its shapes are in (0x148590 gives how far, 0x149380 makes the push of it, added to where it is at 0x1483fb) once a run, by all of it. Where one push does not get it out - lying on stairs, each step pushing it on to the next - it goes on by a push a run: down the stairs of state 65 2.74 where it is 0.64 at 60. The push is the speed's part of how far (the routine, 13 bytes, is in the padding at 0x15fa1). Against a wall the rest follows in the next runs. With it the wall is still what he touches in the run after a turn, and he runs on from it as at 60 (0x72; it was 0x71, 0x86, 0x87 since the tenth). |
| 0x14e6ef (0x25a0a1), 0x14e6e7 | how long a character's shape has touched the same thing: four counts a character at 0xdb5e44 (and the thing, before each), one more each run it is still the same and 0 when it is another (0x14e650, of the task at 0x151150). The size the shape is taken at grows by the count over a number of frames the shape names (0x14e720: from its first size to its second), so it grew twice as fast at 120. One more on whole runs; the count put to 0 and the thing noted are in shorter forms at 0x14e6e7 to make room for the call. |
| 0x199efd, 0x199f5d, 0x199f8a | one that flies to a place (the boss of states 63 and 69 across her hall: 0x199df0, for the states 0x19 and 0x1a of an object with a place set at 0x5a0) gains speed a run up to its fastest and slows as it comes there, the step kept at 0x5c0 of its object. 0x3bb60 gives the fastest and the gain: the speed's part of the one and its square's of the other, and of the fastest once more where it is what a run slows by. As they were she flew the same way in half the time at 120. |
| 0xf0a79 | how long an effect has been going. The forty at 0x5b6930 (0x180 bytes each: what a ninpo, a hit or a pickup shows, and what it sets off when) are gone through once a run by 0xf0320 of the draw task, each by the routine of its kind, and the word at 0x15c of each counted up after it: what the routine does when, how far it has faded and when it is over all go by that word. Counted in whole runs. At 120 an effect was over in half its time: the one that carries the fireball of Art of the Inferno (0x62f80) was gone before the fireball left his hand, so no flame was drawn on it and nothing came of what it hit. The routines themselves still run every run, as they draw what they are of: a step one of them takes by itself a run (a fade it counts down) is taken twice a sixtieth at 120, and what one sets off on the run its count comes to a number it sets off on the run after too, the count being the same. |
| 0xf82a7 | how long a timed thing has been going (the twenty at 0x5b67a0, gone through by 0xf8260 of the draw task: the stop of the play after a hit is one, kind 0x63, 12 long): counted in whole runs. |
| 0xf8eb7 (0x260481) | the effects that are routines of their own: those of 0x1a0 bytes at 0x5ba540 (as many as the word at 0x5eeee0), each gone on a frame by 0x327b10 in 0xf8e80 of the draw task - smoke, the fire of a blast. The routine steps where the effect is, how big and how bright by itself, so all of it went twice as fast at 120 and was over in half the time. On whole runs; the effect is drawn from what its routine left (the matrix at +0x160), every run. |
| 0x191532, 0x1916cd, 0x1918cc (0x2634d1) | what a motion's script has for the time reached (0x188e70, called by the three kinds of character after the motion's time is stepped: sounds, effects, when it may be left, its end): looked at on whole runs. It takes what is due up to the time plus a half, rounded down, which at whole sixtieths is the time; on a run between, the half made the next sixtieth's due, a run early, and a motion ended before its last step was taken. A horse's leap over the wall (80 sixtieths) ended at 79.5 without the step that brings the ground within reach, and horse and rider stayed 2.3 above it |
| 0x202dd, 0x20310 (0x260ff1) | no longer rewritten. How far under and around a character the ground is looked for (0x20040, every run) is the motion's own reach and what the character falls and goes in a frame (+0x30 of its object, a smoothed step); one version divided a run's step by the speed, for the reach of 60. The ground was then met a run sooner than the character comes to it: a jump was over after 40 sixtieths where it takes 41, and the riders land without it. A state saved with that version is known by what it wrote there (`ngb_fps_gone`) |
| 0x1fbe8 (0x265081) | how long a character has stood where its motion may be left for the next: the word at +0x1e6 of its object, counted up by 0x1fb60 every run the script has it there (2 at +0x27ac of the character) and asked for by what may follow (0x128b5, 0x178ab, 0x178d3). The whole run's flag is added. After one sword stroke it stood at 62 at 120 where it comes to 31 |
| 0x29215 (0x265491), 0x29231 (0x26a0f1), 0x2926b (0x26c931) | three counts down that 0x29170 keeps for each character before its turn, a run each: a byte at +0x654 of its object, the frames left of what a motion's script gives it for a time (the flag at +0x180 with its frames at +0x182, set by 0x18c1a) and five frames at 0x494b32 for one in state 0xbd. The whole run's flag is subtracted (the byte is read as none between). None of the three was met counting in the states here |
| 0x3ffdd (0x272271), 0x3fff0 (ease) | the camera's eye and aim follow what they are after (0x3ff70: the way left beyond a slack, over an ease of 8, at most 0.2), and its angles turn after theirs (0x3fff0: the same in 16-bit angles, at most 291): every run, a run's step a sixtieth's. The step is the speed's part of it; for the angles the ease is over the speed and the most times it. Running sideways in state 1 the eye had come to its end 60 sixtieths in at 120, where at 60 it was still 0.08 short |
| 0x1996e0 (0x274b91, 0x27c6e1) | a character's turn by the angle its state asks (half the way left, at most the motion's most, or a state's own rate; 26 places call it): taken on whole runs, a run between turning by none. A turn about at 120 came round in 2 sixtieths where it takes 4 |
| 0x19893e (0x283711) | a character's turn towards a mark while its motion turns it (0x1988b0: the angle left over 8): the speed's part of a sixtieth's |
| 0x1fbd0 (0x286c91) | the records of what a character touched (0x1ffa0: the newest at +0x440 and +0x4a0 of its object, the one before at +0x460/+0x4c0, the one before that at +0x480/+0x4e0), moved down one each run: moved on whole runs. What a character may do next asks for the one before (0x16f6b, the byte at +0x4c2); moved every run, at 120 it was half a sixtieth old, and cleared again before the whole run that asks. Turning about to run on after a landing came at its third sixtieth at 60 and was missed at 120: the turn went on its 6 to the motion after it |
| 0x48ae9, 0x48bed, 0x48cca (0x28f901), 0x48b12 (0x290841), 0x48c0d, 0x48e1b, 0x48e48 (0x2924a1) | what the camera that follows the player is after (0x48920, called by that way of the camera, 0x46910, before it moves): where its eye and aim are to go, each eased there by an eighth of the way left beyond a slack (a 128th in one case) every run: the eighths and the 128th the speed's part of them. Taken whole every run, the aim ran ahead of the player by up to 0.28 when running sideways at 120. The version before worked it out on whole runs only (0x46926, 0x28a431, the game's own again): in a fight, where it is after what moves by the run, it went half as far a sixtieth and the aim was 0.75 behind 60's after a second (state 64) |
| 0xf04d0 (0xeb872) | an effect that is a run of pictures (the spark of a hit, kind 0x4b) is stepped on to its next when its time comes to one of every so many (0xf04c6 of 0xf0320: the time over the number at 0x423984 of its kind leaves nothing). Its time staying the same for the runs of a sixtieth, it was stepped on on each of them: two pictures at once at 120, and over in half its time. Stepped on on a whole run only. The routine is in the padding after a function, the header's page being full. |
| 0xe055d (0xf3791), 0xe0549 (0xf45b2) | what the dead leave (the essence of state 32: the list at 0x5aa2b0, gone through once a run by 0xe0480 of the draw task). Each counts the runs it has been there in the word at 0x5c, fades by that and is taken in when the count is past 240 (120 in one kind of place), and its picture is stepped on every fourth count. The count and the fade go on a whole run, where the game's own word for them (0x4235cc) lets them; the picture is stepped on on the run that brought the count there. At 120 they were gone in half the time. Both routines are in the padding after a function. |
| 0xde70a (0xdd661), 0xde725 (0xdff71), 0xde447 and 0xde52e (0xe78b1), 0xde6a2 (0xe3ce1), 0xde6cf (0xe57e1), 0xde62c (0xe6951) | the essence in the air (the thirty at 0x5a2140, 0x3b0 bytes each, gone through once a run by 0xde560 of the draw task, which draws them too). A run's worth of each was a sixtieth's: the two waits before the next piece is let go to him (the words at 0x5a212c and 0x5a8fe8, counted down), where a piece goes and how fast (0xdde70: its speed is taken down by a part and added to its place), its two counts of its time, what it bobs by, and its trail moved on every so many counts. All are a whole run's now; pieces came to him twice as fast one after another at 120, and one in the air drifted twice as far. The count at 0x388 of a piece is left a run's: the game weighs it against its own runs a second (0xdb9ada). The six routines are in the padding after functions. |
| (0x30e1e1, 0x30ca04: the pads' routine) | his death too is run as a cutscene is (the frames of it counted at 0x424050, not -1): GAME OVER is written over it by the events, held between sixtieths, and was there every other frame. The game shows a frame of his death every other blank; a run of it is due twice the blanks. With it the three places of his death above have whole runs only. |
| 0x312d05 | how far a fade of the screen is (the float at 0xc06000, stepped by 0x312ca0 for each frame drawn and each left out): the speed's part of the step. |
| 0xfe070, 0xfdf88 | his death: the game counts the frames drawn of it at 0x424050 (in what 0xfdeb0 has drawn each frame), fades the screen from the 60th and is over at the 180th. The count goes on on whole runs, and what is done at 60 is done on a whole run, once, the count standing there for more than a run. Counted every frame the game was over in half the time at 120. |
| 0x1949df | the way one that flies (a bat) goes forward in a run (a case of the collision step at 0x193f70: its speed, the word at +0x594 of its object, made a vector by 0x1996e0 and 0x1999b0): times the speed. Taken as it stands every run, a bat covered some 1.4 times the way at 120. |
| 0x32192 | a character's action (0x29d30, called for each of the 64 by the task at 0x320e0): the ticks of its state (four words at +0x1e0 of its object, which the events of a motion are compared with), its events, what it decides. Run when the flag is set. A jump left the ground after 7 runs instead of 7 sixtieths |
| 0x188ad7, 0x191667, 0x191866 | a character's ticks in its motion (word at +0x14 of its state; some 80 comparisons read it) |
| 0x18e8e3, 0x191717, 0x191916 | the ticks left of a hit's stop (word at +0x2644) |
| 0x18ee95, 0x18f192, 0x18f1b5, 0x18f3e5, 0x18f4d2, 0x18f4f5, 0x18f635, 0x18f822, 0x18f845 | a pose is worked out again each time (nine `je` over the work, NOPs). See below |
| 0x192a69, 0x192aad, 0x192ab7, 0x192b82, 0x192bbf, 0x192bc8 | what a fall adds to a step (0.006, 0.03 or 0.012 by the character's state): read from the patch's data, where it is times the speed squared. A fall keeps the last step and adds to it, so with steps of 60/rate the addition is that squared |

### A pose between two frames

A motion's frame is a float; the pose at 4.5 is the pose at 4 and the
pose at 5 mixed (0x18f4c0 and its two likes, 0x18f180 and 0x18f810). A
pose worked out for a whole frame is kept in one of three buffers (the
frame it is for at +0x400) and used again while the frame is asked for.

A motion that carries the character with it (the climb at the start of a
wall run, the run, a vault) moves the character by what its root has
moved: each run the task at 0x191d40 adds the root's offset in the pose
to what it has already taken (three floats at +0x940 of the character,
0x198044) and the pose is worked out with that subtracted (0x18f9b0). A
kept pose has what was taken when it was worked out subtracted, not what
is taken now. At whole frames that never shows, a new pose being worked
out every run. Between frames a kept pose and a new one were mixed and
the character took the difference as movement: up a wall it went 0.9,
0.6, 0.3, -0.05, -0.4 a run where the game goes 0.9, 0.3, 0.2, 0.15 a
sixtieth. With a pose worked out again whenever it is used, each is
against where the character is now.

The patch keeps nothing outside the guest: every frame, between two
slices of the processor, the rate the game is at is read back from it
and brought to the setting (the code is not changed while the processor
is inside a place that is rewritten). The game setting its speed again
(a new scene) and a state loaded from another rate are the same case.

Earlier versions of the patch wrote less: the first 152 bytes of code and
seven places with the flag worked out at 0x30ca19, the second all of the
places above but the scheduler's and the note of where a character was,
the third all but that note. A state saved with one has that in it;
it is known by those bytes and taken back to the game's own before
anything else, whatever the option is set to. (One version wrote three places that later ones leave alone: they stay
in the list with the game's own bytes, and what it wrote is kept beside
it.) (The places are kept in the
order they were added, so a version is the first so many of them.)

## Measured

From two of the reported states, with the pad scripted and the motions
read from the character (the word at +0xcb0 of its object is the motion,
the word above it its ticks):

| | 60 | 120 | 90 |
|---|---|---|---|
| jump at a wall: start and climb (0x117) | 16 | 16 | 16 |
| run up the wall (0x132), jump pressed again | 14 | 14 | 14 |
| jump to the facing wall (0x128), to its landing | 36 | 34 | 34 |
| Y (0x1af), X pressed 15 sixtieths later | 15 | 15 | 15 |
| X (0x1d3), Y pressed 15 later | 26 | 25 | 26 |
| Y in the air (0x3d1) | 61 | 61 | 60 |
| fall after it, depth after 28 sixtieths | 12.95 | 13.08 | 13.12 |
| cutscene (state 37): its first cut | 205 | 206 | 205.3 |
| the cutscene of state 57: its count 400 sixtieths in (it stopped at 164.5 at 120 before) | 477 | 477 | 477 |
| the same: its end, sixtieths in | 1603 | 1603 | 1603.5 |
| a level's opening shot (the second state 37): the cut to play | 120 | 120 | 120 |
| riders (state 38): over the wall after | 150 | 150 | 150 |
| brightest frame while essence is picked up (state 32), of 255 | 52 | 53 | 53 |
| a prompt over a body (state 39): its glow 30 sixtieths in, of 1 (not shown at all before) | 0.121 | 0.129 | 0.121 |
| the map (state 51): black frames of four in a row | 0 | 0 | 0 |
| the map: pages turned by one press of Next | 1 | 1 | 1 |
| a grab (from state 52): ticks the one grabbed is ahead of the grabber | 0 | 0 | 0 |
| a grab: let go of when the grabber lets go | yes | yes | yes |
| a sword hit takes from a rider, with the above | 80 | 80 | 80 |
| an enemy's blow on its way at the load (state 64): his health 30 sixtieths on (1160 at 120 and at 90 before: it went through him) | 1010 | 1010 | 1010 |
| the shake of the camera as the room blows up (state 24, 360 frames long): its count, and its turn, over 20 sixtieths (40 and 0x1c70 at 120, 30 and 0x1554 at 90 before) | 20; 0xe38 | 20; 0xe38 | 20; 0xe38 |
| the same state: the count of what the level has happen (0x907ce4) over 40 sixtieths (79 at 120, 60 at 90 before) | 40 | 40 | 40 |
| the same state: the fire's brightness (the mean of the middle of the picture) 46, 54, 62 and 66 sixtieths on (163, 145, 112, 93 at 120 before: it was going out) | 153, 157, 160, 162 | 151, 156, 160, 163 | 147, 151, 156, 156 |
| the same state: how far a puff of the smoke has gone in 70 sixtieths (1.74 at 120 before) | 0.745 | 0.757 | 0.790 |
| a shape that touches the same thing (state 64): its count over 10 sixtieths (20 at 120 and 15 at 90 before) | 10 | 10 | 10 |
| on the ground (state 72), A pressed: the motions after (0x487 again at 120 and 90 before, 26.5 and 27.3 sixtieths on: he could not get up) | 0x495 for 27 sixtieths, 0x110 for 31 | the same | 0x495 for 28, 0x110 for 32 |
| the same state: an enemy's own clock (a word its script counts up, +0x7ec of its object) over 240 sixtieths (480 at 120 and 360 at 90 before) | 240 | 240 | 240 |
| the same state, six fights of 450 sixtieths with X pressed at six paces: hits read that something came of (48 of 93 and 61 of 99 before; the rest are parried) | 69 of 79 | 57 of 70 | 72 of 81 |
| the camera with the right stick over (state 47), degrees a sixtieth | 2.17 | 2.17 | 2.17 |
| swinging balls (the second state 52): pictures 20 to 120 sixtieths in | the same | the same | the same |
| a body looked at (the second state 54): the room behind the message, of 255 | 43 | 43 | 43 |
| arrows (state 49): their way a sixtieth in flight | 1.5 | 1.5 | 1.5 |
| the boss of state 63: her motions 0x42, 0x45, 0x46, sixtieths | 86, 37, 223 | 86, 37.3, - | 86, 37.5, 224 |
| frames she is drawn in the waiting motion between two | 0 | 0 | 0 |
| an enemy's count of frames since it was aimed at (state 32), a sixtieth | 1 | 1 | 1 |
| a jump (state 1): in the air, sixtieths; highest | 35; 2.316 | 35.3; 2.313 | 36; 2.315 |
| a press is still taken for (state 1), sixtieths | 12 | 12 | 12 |
| a button held 20 sixtieths is counted as held | 19 | 20 | 20 |
| the play's count of how long it has taken the pads one way, a sixtieth | 1 | 1 | 1 |
| a phase of the HUD's pulse, a sixtieth | 1 | 1 | 1 |
| down the stairs on his back (state 65): how far, from where he is thrown | 0.64 | 0.88 | 0.99 |
| the same before | | 1.70 | 2.74 |
| the run after a turn (state 1) begins with | 0x72 | 0x72 | 0x72 |
| the boss of state 69 slowing into her place: sixtieths until she is there | 7 | 8 | 8 |
| GAME OVER over his death (state 72): frames it is missing from | none | none | none |
| a fireball of state 69: how high it starts | 0.91 | 0.93 | 0.93 |
| an arrow's first step (state 49) | 1.7 | 1.7 | |
| three effects the cast of state 69 sets off (kind 0x58): sixtieths they last | 31 to 33 | 31 to 33 | 30 to 32 |
| the same before | | 16 to 17 | 20 to 22 |
| the fireball's effect asks what it touches (0x63441), of the runs it flies | all | all | |
| the same before | | none | |
| essence left of 48 (state 32) 60 and 90 sixtieths on | 33, 6 | 35, 6 | 35, 6 |
| the same before | | 6, none | 6, none |
| a movie (state 62): frames of the game's a sixtieth, and the sixtieth it ends at | 0.5, 2205 | 0.5, 2202.5 | 0.5, 2205.3 |
| the same before | | 1, 2196.5 | 0.75, 2198 |
| essence taken in (state 32): sixtieths at which the glow of each of five pieces begins | 20, 41, 49, 59, 71 | 21, 42, 49, 60, 71 | 21, 41, 49, 59, 71 |
| the same before | | 19, 40, 44, 50, 55 | 20, 40, 45, 52, 60 |
| a piece in the air (state 32): how far it rises in 16 sixtieths | 0.113 | 0.116 | 0.116 |
| the same before | | 0.183 | |
| the spark where it lands (state 69): pictures every 8 sixtieths | 1 | 1 | 1 |
| the same before | | | 2 |
| the stop of the play when it lands (state 69): sixtieths | 12 | 11 or 12 | 12 or 13.3 |
| the same with a cutscene's first run not waited for | | 10.5 to 11 | 11.3 to 12 |
| the same before | | none | none |
| casts of state 69 that hurt the boss, of those that let it fly (X and A from 60 to 95 sixtieths after the load, every 5) | 2 of 3 | 5 of 8 | 3 of 4 |
| his death to the game over screen (state 64), sixtieths | 162 | 163 | 163.3 |
| the game over screen: frames in a row that differ | none | none | none |
| an arrow's hit takes from the player | 120 | 120 | 120 |
| bats (state 32): the way of nine of them a sixtieth, over 300 | 0.100 | 0.105 | 0.110 |
| the player's pose in a held move (state 53): frames of eight in a row in another pose | 0 | 0 | 0 |
| a rider's charge takes from the player | 100 | 100 | 100 |
| being dragged: 50, 11 times 5, then 230, the 5s apart by | 12 | 12 | 12 |
| a sword hit takes from a rider | 80 | 80 | 80 |
| riders: the horse's height at the end (the ground is -53.26) | -53.26 | -53.26 | -53.26 |
| riders (the first state 38): the horse's leap, how far along at its end (-30 to) | -23.99 | -23.99 | -23.99 |
| the same: its height at the top | -48.95 | -48.95 | -48.95 |
| the same before (the note kept between whole runs): of the way | | 65 % | 76 % |
| the same: on the ground (-53.26) after, sixtieths | 183 | 183 | 183.3 |
| a jump (state 1, A every 12): the motion of the jump, then the next jump | 41, 49 | 41, 49 | 40.7, 48.7 |
| a sword stroke (state 1): the most its count of standing where it may be left comes to | 31 | 31 | 31 |
| the same before | | 62 | 46 |
| X every 12 (state 1): second, third stroke, the first again | 13, 29, 94 | 13, 29, 94 | 12.7, 28.7, 94 |
| a turn about (state 1, stick back at 10): the angle, sixtieths after it | -44, -48, -50, -51, -52 | -44, -48, -50, -51, -52 | -44, -50, -52 (every two) |
| the same before | | -44, -50, -52, -52 | -44, -51, -52 |
| running sideways (state 1): the camera's eye along x at 60 sixtieths (it ends at 21.43) | 21.353 | 21.371 | 21.368 |
| the same before | | 21.437 | 21.409 |
| landing on the ledge (state 1, A at 20 and 51, stick held): the turn about after it, sixtieths, then | 3, run | 2.5, run | 6.3, next part (as at 60 after a cling) |
| the same before | | 6.5, next part, run | |
| the same with the ground looked for as far as a sixtieth's step goes | | 40, 48 | 40, 48 |
| running sideways (state 1, stick from the 5th sixtieth): the camera's eye along x at 60 sixtieths | 21.327 | 21.319 | 21.327 |
| the same: its aim along x | 18.703 | 18.692 | 18.717 |
| the same before | | 21.366, 18.889 | 21.359, 18.849 |
| the same, with the pad a sixtieth later at 120 and 90: the aim on 60 while running, most | | 0.023 | 0.034 |
| the same before | | 0.28 | 0.18 |
| a run sideways and a jump (state 1, stick from 5, A at 41; at 120 and 90 a sixtieth later): the motions after landing on the ledge (0xab ends at 128), sixtieths | 0x71 22, 0x88, 0x89, 0x72 | 0x71 22, 0x88, 0x89, 0x72 | 0x71 22, 0x88, 0x89, 0x72 |
| the same before | | 0x71 8, 0xb3 (0x72 22, 0x97, 0x71, 0xa8, the fall, before that) | |
| a fight (state 64, no pad): the camera's aim on 60's over 56 sixtieths, most | | 0.09 | 0.06 |
| the same before (worked out on whole runs only) | | 0.75 | 0.35 |
| through his eyes (state 1, R3 at 10, the right stick up from 20 for 40): degrees up, 30 sixtieths after the stick is first taken | 35.6 | 33.5 | 34.0 |
| the same before | | 39.5 | 38.0 |
| the same: the stick's ease, 20 sixtieths after | 0.939 | 0.929 | 0.933 |
| the same before | | 0.996 | 0.984 |
| bats (state 32, nine of them, no pad): the ground they cover in 240 sixtieths | 236.5 | 236.4 | |

Before, the climb lasted 8 sixtieths at 120, and the fall was 22.3 deep
after 30 sixtieths where 60 is 13.2 after 28.

## Not done

- A black screen (or the game stopped) at the end of a movie from a
  savestate (states 61, 62, 63) was not this option: with it off it is
  the same. The game copies a level's data from the DVD into the HDD's
  cache (partition Y here: tln_a_14.afs through that movie, 64 KB at a
  time) and reads it back when the movie is over (the boss's, from
  chr_aruma.afs); the core emptied X, Y and Z at the load after a
  session that did not close, and a frontend killed for a game that had
  stopped is one. It empties them no more (ui/libretro.c,
  hdd_session_begin). With state 62's cache built again as its kernel
  knew it (the directory in its memory, the files from the DVD) the
  movie ends in the fight at 60, 90 and 120; with the caches empty the
  screen is black from the movie's end. States made before the caches
  were emptied go on only once the game has built its cache again (its
  own save loaded from a boot).
- The play stops for 12 sixtieths when a fireball lands (state 69), for
  11 or 12 at 120 and 12 or 13.3 at 90, by which run of a sixtieth the
  hit comes in: the run after it is still one of the rate's, and at 90 a
  cutscene's first run waits two blanks where a sixtieth is one and a
  half.
- Whether the fireball of state 69 hurts the boss is not the same from
  cast to cast at any rate (she is not where she was, and it flies
  straight): 2 of 3 at 60, 5 of 8 at 120, 3 of 4 at 90 is all that was
  counted.
- An effect's routine of the forty at 0x5b6930 runs every run (see 0xf0a79; those of 0x5ba540 do not, see 0xf8eb7): what it steps by
  itself goes twice as fast at 120, and what it sets off when its count
  comes to a number it sets off twice (its run of pictures apart, see
  0xf04d0). The effects of state 69 were as
  many at 120 as at 60 at every sixtieth looked at.
- Other counts of the draw task's effects (0xe7cd0) go a run: the
  things set off after a wait (0x5b6124, counted at 0xf7a79: only waits
  of 1 were met), the fifteen at 0x5b0bd0 (0xe0b15: none was in use in
  a state here), and those at 0x13b35f and 0x13b58f, which were not
  looked into.
- The part of its motion a character goes on to (0x346e0, at the tick the
  motion names) is looked at every run, so a jump leaves the ground half a
  sixtieth early at 120. Held to whole runs it was on time, but the first
  stroke after three came 15 sixtieths late: left as it is.
- The camera on a laid-out path steps 60 times a second at any rate.
- The code begins 0x100 before 0x10c00 now, in the zeros the page has
  after the header (0x10af6 on); 5 of those 256 bytes are free
  (0x10bdb), and after them 7 (0x10da5), 11 (0x10db1), 3 (0x10dfd) and
  the 8 after the rest. A routine of up to 12 bytes fits a place of its
  own in the padding after a function (937 runs of 14 or 15 bytes of
  0xcc in .text).
- A cutscene is shown 60 pictures a second at any rate.
- What the three tasks held to 60 runs a second move (a cutscene's camera,
  what its script places) is stepped 60 times a second at any rate.
- The essence counter's flash and a count of ten runs beside it
  (0x1fdd99) are stepped or counted per sixtieth and per run.
- Running sideways in state 1 the camera's eye stops 0.28 from its aim,
  which stops within its slack (0.02) of where it is after: there the
  camera ends some 4 degrees from where it ends at 60 (both ways of it,
  by how the aim came into the slack), as it did before at 120 the other
  way.
- In a fight (state 64) the aim of the camera is up to 0.09 off 60's at
  120 and 0.06 at 90, and comes back.
- The game does not skip frames by the time one took: a run of its tasks
  is one frame at every rate (two in the scenes it sets to 30 a second).
- The step a bat's pose gives it (0x197e00, the case of 0x197f36) is
  taken as it stands every run; the nine of state 32 cover as much ground
  at 120 as at 60 (236.4 and 236.5 in 240 sixtieths).
- Through his eyes the stick is taken by the view half a step later at
  120 (the camera's two runs of a sixtieth come together, the stick read
  between them) and a sixtieth later at 90; the view turns some 2 degrees
  less in 30 sixtieths of the stick held.
- The other cases of the collision step that make a step of a speed
  (some twenty calls of 0x1999b0 and its like) are taken every run as
  they stand; which characters go through them is not known.
- The jump from wall to wall lands two sixtieths early at 90 and 120, a
  tenth of a unit higher.
- The pads are read on 60 runs a second, so a press is acted on up to one
  frame of the higher rate later than it could be; against 60 the latency
  is still lower by about a sixtieth.
- The counts of the table at 0x47acf0 (128 of 0x2e0 bytes, one a group
  of enemies: a word counted up and one counted down at +0xa and +0xc,
  by 0x1c380, called once a run at 0x32142) go by the run. Nothing read
  them in 400 sixtieths of the fight of state 64.
- The other counters kept in whole runs. There are some 500 places that
  add or take one from a counter in memory: enemy AI timers (the word at
  +0x21c of an enemy is counted in some 20 places), effects, the rest.
  Each has to be looked at.
- The camera, cloth and particles, where they are not scaled by the
  speed. Seen so far: after a second of running to the left the camera
  has turned slightly less at 120 than at 60. The warnings at boot scroll
  twice as fast at 120.

## Method

- Health is the word at +0x194 of a character's status (0x58a3a0, 0x210
  bytes each, the player's first).

- Counters of runs are found by comparing the system RAM after N and N+1
  frames, and their writers with a write watchpoint on the address.
- A change is measured at equal game time: OFF after 5+n frames against
  120 after 5+2n and 90 after 5+3n/2, from the same state and with the
  same pad held.
- A counter of runs inside a character shows when the character's memory
  is recorded after every frame at 60 and at 120 with the same pad: it is
  the word that grows twice as fast.
