# Changelog of the libretro core

## Unreleased

- All renderers: asking whether the game wrote to a texture or to vertices only looks, and writes nothing, when it did not, which is nearly always. Each draw asks for all it uses, and the answer took several locked operations of the processor. With Vulkan a whole draw takes the GPU thread some 5% less in two Dead or Alive 3 fights.
- Direct3D 9, 11 and 12, Metal: a draw finds its textures by the words of the console's state that they are made from. Each draw worked out the texture's shape, place, length and sampler from them again. Together with the above, binding its textures takes a draw with Direct3D 12 a third to a half less time in the two fights.
- Direct3D 9, 11 and 12, Metal: samplers are set when they change, no longer at each draw.
- Tests: `test-texture-words` changes every bit a texture could depend on, and `test-d3d-rebind` has textures and samplers let go of while they are remembered.
- All renderers: a light or matrix that a game sets again as it was is not new to the shaders. Dead or Alive 3 sets a model's lights with each model, mostly the same, and every such write had all tables of lights copied and compared for the next draw: for 33 to 42 of 100 draws in two fights, now for one or two, and the constants around them for 12 where it was 37 to 46. Working out a draw's shader values takes the GPU thread about a third less time with Direct3D 12 in the heavier fight.
- Vulkan, Direct3D 11 and 12: the lights that are off no longer go to the GPU. There is room for eight, 1.6 KB, and that was copied for each draw whose constants had changed; one fight has one to three lights on. Copying a draw's vertex constants takes a little over half the time there.
- Together these make a whole draw some 6 to 7% cheaper for the GPU thread with Vulkan in the two fights.
- Tests: `test-marked-writes` writes every word of the methods that set matrices, lights and fog, and `test-vsh-lit-reads` compares what is copied with what a stage with so many lights reads.
- All renderers: the GPU thread reads the game's commands faster. A Dead or Alive 3 fight has up to 37,000 in a picture, and reading them and keeping the state they set is about a third of what that thread does there. Each was read in two passes, one for the command and one for its parameters, with all that may interrupt the thread looked at in both. One pass does now when the parameters are there, as they nearly always are. Commands other than draws take 11 and 15% less time in two fights.
- All renderers: a game's interrupt routine wakes the GPU thread once and not three times. The kernel keeps the GPU from going on while it sees to an interrupt, and the thread was woken to find that out twice before it was let go on. More than half of its wakes in the two fights were these. Each costs the emulated CPU's thread a call to the system.
- Direct3D 12: a draw looks for its pipeline state once. It did twice when its state had changed.
- Tests: `test-pfifo-pusher` stops anywhere in a command buffer, `test-nv2a-guest-wakes` counts an interrupt's wakes and `test-d3d12-draw-thread` the searches.
- All renderers but OpenGL: a draw that changes its shaders finds them by some forty words of the console's state. It made a description of 2.6 KB, hashed that and parts of it up to seven times and compared all of it with the one found. The few tens of descriptions that a scene goes back and forth between are kept with what they were made from, and more than 99 of 100 are found so. Such a change of shaders takes the GPU thread about a quarter of the time with Direct3D 12. With Vulkan, finding a draw's shaders takes a third to a half less, which in the heavier of two Dead or Alive 3 fights is some 7% of a draw.
- Tests: `test-shader-words` changes every bit a shader could depend on. `test-vk-shader-object-owners` and `test-back-lighting`, which the patch that sets only changed shader values had broken, pass again.
- All renderers: a draw with another texture keeps its shaders when they do not depend on what is other about it. A texture in another format, of another size, with other mipmaps or another filter had the draw describe its shaders in full, hash that and look it up, only to find the same ones: in two Dead or Alive 3 fights that was the case for six to seven of ten such searches. Draws that search are down from 22 to 8 of 100 in one fight and from 38 and 67 to 14 and 25 in the other. Finding a draw's shaders takes the GPU thread about half the time or less with Direct3D 12 and a third less with Vulkan.
- Tests: `test-shader-texture-dirty` changes textures at random and compares the shaders kept with those the registers ask for.
- Direct3D 11 and 12: a draw like the one before it no longer binds its vertices anew. Each draw's are copied to another place in one large buffer, and every array was bound again for that, thirteen of them with Direct3D 12 in Dead or Alive 3. They are laid out so that the draw says where it starts instead. In two Dead or Alive 3 fights 91 and 99 of 100 draws find their arrays bound.
- Direct3D 9, 11 and 12, Metal: the viewport, the scissor and the index buffer are set when they change, which is for 3 draws of 100 at most; it was at each.
- Together these leave 2.3 to 3.4 commands for a draw with Direct3D 12 where there were 6.3 to 7.3. The GPU thread takes some 1,000 processor cycles less for each draw, about a tenth, and the thread that hands the commands to the driver works 27 to 43% less.
- Tests: `test-d3d-arrays` has draws of all layouts read their vertices from a device that only has what was set on it.
- All renderers but OpenGL: a draw gives its vertex shader the constants the game wrote since that shader last had them, of those it reads. All 192 of them, 3 KB, were compared whenever one was new, and a Dead or Alive 3 draw writes ten or eleven. A model's material no longer has all the small values around it worked out again with it.
- Direct3D 9, 11 and 12, Metal: values a shader has a name for and does not read are left alone. Most pixel shaders had the sizes of their textures among what their values are made of, so that in two fights two to four draws of ten worked all of them out again for a texture of another size; it is fewer than one of a hundred now. Together, setting a draw's shader values with Direct3D 12 takes 38 and 46% less time in the two. With Vulkan a whole draw takes some 3.5% less.
- Windows: looking for written constants, matrices and lights at each draw takes a tenth of the time. The C library there goes through such marks one by one.
- Tests: `test-uniform-rows` has nine shaders that read other constants drawn in any order and compares what each has with the console's state.
- Direct3D 9, 11 and 12, Metal: a draw that changes nothing its shaders are made from no longer makes their description anew. What tells that nothing changed was never reset with these renderers, so every draw described its shaders in full, hashed that and looked it up, 2,900 to 3,900 processor cycles each time. In two Dead or Alive 3 fights one draw in four still has to.
- Direct3D 9, 11 and 12, Metal: textures that were not written to are found without reading them. Their place in a table was taken by another so often in one fight that 740 KB of textures were read again for each picture; it is 6% of that now. Together with the above, a draw with Direct3D 12 takes the GPU thread an eighth less time in one fight and a quarter less in another, uploads aside.
- Tests: `test-d3d-rebind` has draws change registers, textures and shaders still being built at random, and checks that what is bound is what they ask for, and that nothing is looked up without need.
- CPU, both cores: a game's writes to data that shares a page with its code cost a quarter of what they did. For each, some 150 a frame in a Dead or Alive 3 fight, the page was locked and its thirty or so translated blocks gone over for one that was hit, and next to none ever was. The page knows now where its code is. The emulated CPU's thread works about 1% less there.
- Tests: `test-tb-code-map` compares what the map lets go with the bytes of blocks that come and go.
- CPU: sines and cosines (FSIN, FCOS) are the core's own and take a fraction of the time. The C library's save the processor's floating-point control register, which waits for everything under way, and on Windows they are the x87's, 100 cycles each; a Dead or Alive 3 fight has up to some 3,000 a frame. On Linux the emulated CPU's thread works 3.4% less in one fight and 1.3% less in another with Direct x86. The results are as exact as before, the same on Windows and Linux, which they were not, and the same as before once the game stores them as floats.
- Tests: `test-x87-trig` measures how far off they are and holds every host to the same bits.
- Dead or Alive 3, Unlocked FPS: the check every frame that the patch still fits the game no longer works everything out again in each frame of a round's start and end. The countdown the game runs there has a new value in every frame, and the check took each for something new: about 0.5 ms more on the emulated CPU's thread in some 200 frames of 5,000 of two fights, now in 16 to 18. On average the check takes a quarter to a half less, 0.01 to 0.04 ms a frame.
- CPU Core Direct x86, Linux: a page of memory that takes writes again after a renderer looked at it has its protection changed. It was mapped anew each time, three or four times a frame, and the processor had to look it up again: some 15% of what that costs.
- Tests: `test-doa3-adoption` shows for every place the countdown is compared at that only its side matters, and `test-xd-host` counts the mappings.
- Tests: the Direct3D 9 test of a lost device no longer fails now and then. The device it takes away was reported as lost only once, and the frontend's side missed that when two pictures were finished before it looked. Now it stays lost until there is a new one, as a real one does.
- Vulkan, Direct3D 9, 11 and 12, Metal: the GPU thread spends less time on a draw, with Vulkan 7 to 10% less in two Dead or Alive 3 fights. All of a pixel shader's values, and those of a vertex shader's that are no matrix or light, were worked out from the registers and compared at each draw, and came out the same in 99 and 83 to 92 of 100. A shader now keeps the words of the console's state that its values were made of, and has nothing done while they are the same. And of the console's 192 constants only the written ones are copied. With Direct3D 12 this step takes half the time it did.
- Tests: `test-uniform-inputs` changes every bit of the console's GPU registers and state in turn: whenever a shader's values come out otherwise, the words kept have to differ. Each of them left out has to be noticed.
- Vulkan: the driver gets a fifth to a seventh of the commands it did. Whenever anything changed between two draws, the pipeline, the viewport and all the states kept outside of it, some twenty commands, were set again; in a Dead or Alive 3 fight that was up to three draws of four, 27,000 commands a picture. Each is now set when its own value changes, and vertex buffers, constants and descriptor sets the same. The indices' buffer is bound once, and each draw says where in it to start. With a driver that takes its time over each command, Mesa's software one, the GPU thread takes half as long for a picture; how much it is on a graphics card depends on its driver.
- Tests: `test-vk-draw-binds` checks what draws of any order have bound, and `test-vk-shader-object-state` and `test-vk-texture-pipeline` that a draw which sets only what changed has the same states as one that sets them all.
- Vulkan, Direct3D 11 and 12: a draw no longer hands the GPU constants its shader does not read. A vertex shader has all 192 of the console's constants and the lighting tables in its block, some 5 KB, and one of Dead or Alive 3's reads a few matrices of them. The core now looks into each shader for what it can read, and copies that. In two heavy fights that is 54 and 58% less for all draws together, and with Vulkan a draw's constants and textures are set up in 15 to 30% less time, which is 1 to 2% of the GPU thread's. A shader that picks its constants as it runs gets all of them as before.
- Tests: `test-spv-reads` has shaders with known answers, modules of the core's own generators and 27,000 broken ones for what a shader is found to read.
- CPU Core "Direct x86": returns and other computed jumps cost less. The jump no longer puts the game's flags back only for the next block to put them aside again, and the table it looks the next block up in has the places of near addresses side by side, where each took a line of the processor's cache for itself. In Dead or Alive 3's fights the direct core spends 1.30 times as long on getting from block to block as on the game's own instructions, where it was 1.47: about 6% less time in all in the game's code.
- Tests: two tests of the direct core compared its code with that of an old commit; they compare it with the same code without the rule they are about, and need no Git history.
- CPU Core "Direct x86": the game's hottest code no longer ends up in the slow recompiler for a whole session by bad luck. An instruction that faulted three times on a page of RAM was left to the recompiler for good, even when the page trapped only for a moment because a surface of the renderer's or old code was in it. In Dead or Alive 3 that happened to Direct3D's writes to its push buffer in about one start of three, depending on the GPU thread's timing: some 2,600 calls a frame then left the direct core and stored and loaded the floating-point state each time. Such an instruction is now tried again after a while, and after twice as long each time it fails. The emulation thread takes 14% and 9% less processor time in two fights where it had happened.
- CPU: a hardware interrupt no longer sets RF in the EFLAGS it pushes, as a fault does; it pushes RF as it is, as the processor does. The game came back from every interrupt with RF set, at a place in its code that was new nearly each time, and the direct core does not take such a block: about two blocks a frame were translated by the recompiler to run once. Translation in a fight takes a third of the time it did. `rom/interrupt-rf.asm` has an interrupt between instructions, after an IRETD that set RF and inside a REP, a fault and INT n, under both cores.
- Audio processor (DSP JIT): flags take less work after each of the DSP's operations: whether a sum overflowed is looked at once, by a jump that is nearly always taken, and three of the four flags of a result come out of a table. And the sound program's transfers of 24-bit samples to and from the console's memory go two at a time, without a division each. The DSPs take 9 to 10% less processor time in a Dead or Alive 3 fight, which is about 2% of the emulation thread's. The same changes apply on ARM64.
- Tests: the DSP transfers' test splits an interleaved transfer in the middle of a row too, and has the two sides overlap at each offset; it did neither.
- Vulkan: the core no longer aborts when a frame uses up the buffer its shader values go into (16 MB), or 4096 sets of textures, before it is submitted. The frame goes on in a new submission, as it was meant to, but its next draw took its textures from a set of the old one. A scene twice as heavy as a Dead or Alive 3 fight could get there.
- Vulkan: draws that go back to textures the frame had before use the set of them written then: half as many sets are written in a Dead or Alive 3 fight. And a draw whose vertices the GPU can read as they are finds that out in half the time. With the next change the GPU thread works about 5% less there.
- All renderers: the GPU thread reads the game's command buffer with fewer steps for each word.
- Savestates, Dead or Alive 3: loading a state right after the start could still be refused, about one time in five on a slow GPU driver. The game waits for its first picture by asking over and over, and the core let it ask through all the frames it allows for this while its GPU thread was still waiting for the driver's first frames. Each of these frames now waits for that thread, and that for the driver.
- Vulkan: a frame of a Dead or Alive 3 fight copies 1.0 to 1.5 MB of vertices where it copied 3.1 to 3.8. What the game had written once while the GPU was reading it was copied again in frame after frame, changed or not: with frames always under way, the renderer never took the buffer it reads from as free again. It now knows for each page which submission reads it last. And a copy no longer starts at the beginning of a vertex array when the draw reads the end of it. The GPU thread spends half as long on vertices.
- CPU Core Direct x86: a game's returns and computed jumps ask the block lookup a third as often in a Dead or Alive 3 fight. The core forgot every jump it remembered whenever one of the other translator's blocks went, four or five times a frame, and remembered none while the Unlocked FPS patch kept a breakpoint.
- CPU Core Direct x86: FYL2X (logarithms, some 400 a frame there) runs on the host's own instruction with CPU Boost, as FPATAN does, and without the floating-point state's way through memory. Its last bit is then the host processor's. Together with the jumps the emulation thread takes 5% less processor time in one fight and 2% less in another.
- Audio processor (DSP JIT): the code made for a game's sound program takes 0.9 MB where it took 1.7, so that more of it, and of the rest of the emulator's, stays in the processor's fast caches. What it works on is within reach of short instructions on x86-64, and a block of code in a loop looks once whether the loop ends in it, no longer after each instruction. The emulation thread takes 2 to 4% less processor time in a Dead or Alive 3 fight; on ARM64 only the loop's part of this applies.
- Tests: three of the four DSP instruction suites and the DSP cache test pass again. They still counted two clocks for instructions that have taken one since that was corrected. The test of mipmaps with Force Texture LOD0 looks in the middle of each picture, no longer at the frame it changes in.
- Dead or Alive 3 with Draw Ahead of the Flip (Vulkan and Direct3D 12): the game could freeze in a fight, with the picture standing still and the sound going on. It changes a command it handed over long ago to have the GPU wake it; the thread that had drawn ahead looked at that command a moment before it let the game see how far it was, and a change in between was missed. The game then slept for good, in about one run of twenty of half a minute.
- CPU Core Direct x86: a block of code that ends only because its page does is no longer left to the other translator. The guest's registers and floating-point state went over to that and back each time it ran: up to 40% of such trips in a Dead or Alive 3 fight.
- Tests: `test-ngb-expansion` passes again. It counts the places that ask about a pending handover, and loading states early had added one.
- Savestates, Dead or Alive 3 with Fast I/O: a state can be loaded at any time. For the first seconds after the game was started it was refused, as the game's start could not be replaced halfway, so a frontend that loads the last state by itself never could. The core lets the game get there first, unseen, which takes a second or so. A state also loads before the first frame now, with every game (not with OpenGL).
- Dead or Alive 3, Unlocked FPS: the check every frame no longer works everything out again for each value of the round timer whenever something else moved. Later in a fight that was up to every third frame.
- Vulkan: less work for each draw: the copies of vertices in use are found by their page, no longer by going over all 512, and handing a shader its values takes no divisions. The thread that draws works 2 to 3% less.
- CPU Core Direct x86: sines, cosines and arc tangents no longer take the whole floating-point state through memory for one number. A Dead or Alive 3 fight has some 3,000 of them a frame. The results are the same to the bit. With the next change a frame of a fight takes about a tenth less time where the processor is what it waits for.
- Dead or Alive 3, Unlocked FPS: the check every frame that the patch still fits the game knows the few bytes that move while a game runs, and works everything out again only when others do. It was meant to before, but in a running game some byte it had read moved in nearly every frame: it takes 2 to 4% of the emulated CPU's thread now instead of 4 to 9%.
- Tests: the upscaler's scenarios count the guest's frames too, and so do the last ones of the Direct3D renderers. On one busy core the guest is fifty frames behind, and the picture was looked for before it was drawn.
- Audio: the console's encoder DSP (EP) runs on the emulator's own thread, as the GP does. Its thread took over 38 us of work each eighth audio frame, and that cost as much again: waking it, waiting for it at nearly every sound register the game read, and watching the pages of memory it might write, which the game's own accesses then went the slow way to. The thread is gone with all that guarded the rest of the core from it: checks at every device access, timer, disk completion and GPU command. The emulated CPU's thread works less for it; the 8% first given here was measured in a game that mostly waited for a slow software GPU, and is less in one that runs.
- The emulated CPU's thread works less in a Dead or Alive 3 fight at Unlocked FPS 120, with every renderer. (The 30% first given here was measured in a game that mostly waited for a slow software GPU. In one that runs, this and the encoder DSP's change together are up to 10% of a frame.) Three things did it:
  - Audio: the voices are mixed on the emulator's own thread until there are 16 of them. A game plays two or three at most times, a few microseconds of work, and waking a Voice Processor Thread for it 1,500 times a second cost several times that.
  - Code that shares a page with data the game writes all the time is no longer thrown away and translated again at each write, twenty times a frame. That was a fault and two changes of memory protection each.
  - Dead or Alive 3, Unlocked FPS: the check every frame that the patch still fits the game compares what it read the last time instead of working everything out again.
- Windows: the DLL is 9 MB smaller, 14 instead of 23. The memory that starts as zeros was in the file.
- The parts of QEMU that no Xbox has are out: of the processor everything after the Pentium III (AVX, x86-64, virtualisation, x2APIC), PCI Express, IOMMUs, memory hotplug, other accelerators, plugins and debuggers, option parsing and JSON, and what only served those. That is over 100,000 lines and about 400 of QEMU's files, and a megabyte of the core. The processor's identification is a fixed Pentium III's, as it was in effect. Savestates of older versions load, and a test keeps their sections as they are.
- Tests: the texture quality scenarios count the guest's frames, not the frontend's. On a busy machine with a software GPU the guest is behind at 4x, and the test looked before the picture was there.
- Tests: the harness for Direct3D 12 no longer crashes in one run of thirty. vkd3d can leave a queue asleep that waits for another's fence; after ten seconds the harness let go of memory that was still to be written. It wakes the queue now, and a frame of the core's that does not come fails the run.
- Direct3D 12, Dead or Alive 3: the CPU's work and the GPU's overlap, as on Vulkan: the next frame is drawn while the console's GPU would wait to show the last one (`docs/draw-ahead.md`). Where the GPU is not what a frame waits for it takes about a fifth less time. The pictures are the same to the pixel.
- Direct3D 12: the last draws of a frame go to the GPU at its end. They could stay behind until the next picture was handed to the frontend.
- Sound: when two voices ended in the same 32 samples the game was told of the second alone at first, and a command it wrote just then could take the place of what it was to be told.
- Tests: on GitHub's Mac the core itself draws the GPU test ROM with Metal, with and without Metal's validation. Every library, pipeline state and call Metal refuses is written into the run's annotations with Metal's own words, and a core that took another renderer fails the run.
- Shaders for Metal: integers become floats and the other way round by Metal's own functions (`air.convert.*`), as Apple's compiler writes it, no longer by LLVM's instructions. Metal takes either.
- Tests: a stand-in for Metal on Linux, which runs the shaders' own AIR and refuses what Metal would, for the Metal renderer: `make HAVE_METAL=1`, then `libretro/tests/run.sh` and `make HAVE_METAL=1 metalbacktest`.
- macOS: a Metal renderer, for RetroArch's `metal` video driver, with Core Options > Video > Graphics API on Auto or Metal. It draws on the frontend's device and queue and hands its frames over without a copy; shaders and pipeline states are made by threads of their own, never by the one that draws. Its pictures in the tests are Vulkan's. That is on a stand-in for Metal: it has not been run on a Mac yet (`docs/metal-renderer.md`).
- Shaders for Metal: the bias of a texture's level of detail and a border of any colour, for which Metal's samplers have no place, are done in the pixel shader.
- Direct3D 12, 11 and 9: the vertex arrays of one draw are never split by the vertex buffer starting over, once every 16 MB of vertices. The arrays put there before it did were read from where others were being written.
- Tests: a workflow that waits for GitHub's Macs keeps one run waiting for each branch, not all of them.
- Vulkan, Dead or Alive 3: the CPU's work and the GPU's overlap, and a frame of a fight takes a fifth to a quarter less time. The console's GPU waits at a flip for the picture to be shown, and the game then waits for it to draw the next one, so the two took turns. The GPU's thread now draws the next frame during that wait, unseen by the game: what it would be told is told when the flip is done, and what it writes until then is still what is drawn. The pictures are the same to the pixel. **Draw Ahead of the Flip** in the video options switches it for other games (Auto: games it was tested with).
- Sound: small holes of 0.7 ms, a click each, that no counter of the frontend's shows. When the sound chip's next 32 samples came due while the game was changing a voice, that voice was left out of them; when they came due before the game had answered that a sound had ended, all of them were silence. They wait for the game now, a few microseconds and never more than 0.7 ms, which what is queued covers: nothing is heard later. The more often a game goes over its voices, as at Unlocked FPS 120, the likelier it was. Found reading the code; not confirmed in a game yet.
- Vulkan: the thread that draws no longer waits for the GPU in the middle of a frame. Twice a frame it handed work over early while the GPU still had the work before it, and then stood still until that was done. The busier the GPU, by a high internal resolution or the frontend's upscaler, the longer: with a simulated GPU that takes 16 ms a frame, one of Dead or Alive 3 took 24 ms on a slow machine and now 17.
- Vulkan: vertices a game changes while the GPU still reads the old ones no longer empty the whole pipeline when the 64 MB for their copies are full, every 14 frames in Dead or Alive 3, which is eight times a second at 120 fps. The two halves of it now take turns.
- Tests: a workflow translates the dictionary's shaders to AIR, compares what they compute with a software Vulkan driver, and asks a Mac's Metal to take them.
- Shaders for Metal: the core can write its shaders in Metal's binary format, AIR, with the geometry stage Metal lacks worked into the vertex stage. Nothing uses it yet: there is no Metal renderer to choose (`docs/metal-shaders.md`).
- Direct3D 12: the shader translator's walk over a shader is a file of its own (`d3d/spv-llvm.h`), for a second translator to share. What Direct3D 12 is given is the same to the byte.
- macOS: the Vulkan renderer gives its inline vertex buffers' sizes in Vulkan's own type. The one they had is as wide there but another, and newer compilers refuse that.
- Vulkan: vertices a game writes every frame no longer make the emulated CPU fault at every page of them, every frame, for the renderer to see that they changed: such pages are compared with what they held instead. In a Dead or Alive 3 fight at Unlocked FPS 120 that was 160 faults a frame, now 13, and a frame takes 17% less time on a slow machine.
- Temporal upscaler, Vulkan and Direct3D 12: a HUD, hair and leaves have motion vectors of their own. What is blended over a scene left the scene's, so health bars were taken to move with the camera behind them, and smeared.
- Temporal upscaler: draws a game sorts by their distance (hair, leaves) are told apart by what they draw, not only by their place in the frame. When the order changed they got one another's place in the last frame, and vectors of a hundred pixels.
- Tests: `test-vk-shader-object-owners` builds again.
- Temporal upscaler, Vulkan and Direct3D 12: motion vectors pointed the wrong way. `libretro.h` described them backwards until RetroArch's correction of 24 December, and the core had followed it, so DLSS, FSR and XeSS looked for everything that moved on the wrong side of it. They now go from where a pixel is to where it was in the frame before.
- Temporal upscaler: the jitter goes over as many offsets as the amount of upscaling needs, 32 in a Performance mode, instead of always 16. Direct3D 12 keeps a frame's jitter with its surface, for games that draw the next frame before one is shown.
- `libretro.h` synced with RetroArch.
- Direct3D 12: the thread that draws makes no calls into Direct3D for a draw any more. It writes down what is to be done, and a thread of its own makes the command lists and gives them to the GPU: the runtime's and the driver's share was half of all it did. In a Dead or Alive 3 fight at Unlocked FPS 120 it takes 7 ms a frame on a slow machine where it took 16, and where Vulkan takes 12.
- Temporal upscaler, Direct3D 12 and 11 and Vulkan: less work a draw for the motion vectors. Draws that share their constants keep them once for the next frame, and take the last frame's once.
- Closing: the process could stay behind for good after the content was closed. Windows ends every other thread before the core's exit handler runs, and that handler waited for a lock the RCU thread may have had at that moment. It does not take it any more when no other thread is left.
- Dead or Alive 3, Unlocked FPS: checking every frame that the patch still fits the game takes a quarter less time. Each of its reads looked the page up twice.
- Direct3D 12, 11 and 9: the thread that draws works a third less for a frame. Every draw compared the vertex program's 192 constants one by one and copied them three times, a draw that changed textures hashed the whole of the next one again, and each texture of each draw went through every surface. In a Dead or Alive 3 fight on the beach it took 19 ms a frame on Direct3D 12 on a slow machine and now 13, where Vulkan takes 11; whole frames now take as long as Vulkan's there, the GPU's own work left out.
- Direct3D 12, 11 and 9: the log says at shutdown what a game's frames took: how far apart they were, what the thread that draws worked, how long it was held for the GPU, and on Direct3D 12 what the GPU worked.
- Direct3D 12: the draw thread compiles nothing any more. A new scene, a loaded savestate, a picture drawn only once and the renderer's own passes still had it make shaders and pipeline states (22 in one session of Dead or Alive 3, the longest 78 ms). Such a draw is now kept, and handed to the GPU in its place among the others when a worker has what it needs; all workers build a scene's missing ones at once, and the last picture stays until they are there.
- Direct3D 12: constants, vertices and indices are in the graphics card's memory where the system allows it (Resizable BAR and a recent Windows and driver), as on Vulkan. Every draw read them over the bus.
- Direct3D 12: the GPU is given a frame's drawing in parts as it runs out of work, as on Vulkan, not all of it at the flip.
- The two signed blend equations, which add a pixel's bytes to the surface's or take them away as numbers from -128 to 127: they were done as ordinary ones, whose result is another for any byte above 127 (the white and blue specks on the step edges of the palace floor in Dead or Alive 2 Ultimate, Scaler's shadow). On every renderer.
- The graphics chip's colour space conversion: a draw whose colours and textures are Y, Cb and Cr comes out RGB. Its video was right before, but fog and constants a game gives as YCbCr were taken for RGB (WWF Raw's videos in the arena came out green with a red flash).
- Fog on what a vertex program draws without writing any: vertices the fixed function drew before it leave theirs too (the pale patch that follows the cars in V-Rally 3).
- Vulkan, OpenGL and Direct3D 11 and 12: the GPU can leave out what is hidden behind something nearer before it shades it, where every hidden pixel was shaded until now: 44 of 100 in a Dead or Alive 3 fight. The picture is the same to the pixel. How much faster depends on the GPU and its driver; the more so the higher the internal resolution.
- Fog on what a vertex program draws without writing any (Blade II's character shadows): it takes the fog the vertices before it left, as the console's graphics chip does, not that of no distance. One value a draw, the mean of the last six vertices', where the chip has one for each.
- Indexed triangles, quads and strips a game draws one after another with nothing in between are one draw, as ranges of vertices already were. For scenes of many small pieces.
- Cylinder wrap: a texture coordinate a game asks to have interpolated the short way round, over the seam of a texture that repeats, is. Without it the whole texture is squeezed into the strip at the seam (the bands over the sea in Yager). On every renderer but Direct3D 9, which has no geometry stage.
- Both CPU cores: RCPSS, RCPPS, RSQRTSS and RSQRTPS give the Pentium III's 12-bit results, not the exact quotient. A game that replays recorded inputs through its physics (Colin McRae Rally 3's Super Special Stage) goes another way with any other. They are faster, too.
- Vertex state programs, which some games compute constants with (NBA Jam's player shadows), have their address register, which always read 0, and `r11` and `r12`; one that used `r12` crashed the core.
- A comparison, stencil operation, polygon mode or cull face the console's graphics chip does not know leaves the last one in place, as there. It was taken as some other one, or ended RetroArch.
- The video beam a game can read counts a 720p mode's 750 lines and a 1080i one's 1125, not always 525: Soulcalibur II waits for line 720 at 720p.
- Direct3D 12: the driver may optimize the pixel shaders' arithmetic. All of it was marked to be computed exactly as written, which keeps a driver from fusing, reordering or folding any; now only what the depth, or a value the generators call precise, is made from.
- Direct3D 12: colour and depth surfaces are made with the value games clear them to (black, the far depth). A driver needs it named for its fast clear, which matters most at a high internal resolution.
- Direct3D 12: pipeline states made in case are made while a game loads, and seldom while it plays. In a Dead or Alive 3 fight some 60 were compiled of which none was drawn with; now 7.
- Direct3D 12: a game held at a flip goes on as soon as the GPU is through, instead of when something else next wakes the renderer.
- A disc image whose name has a `%` in it could garble the message that it does not open, or crash.
- Direct3D 12: no draw of a running game waits for the driver to compile, with Smooth First Play on. A draw whose shaders or pipeline state are not there yet goes with similar ones, or is left out of the picture for the frames until they are; only a picture a game draws once waits for them. Up to 8 threads compile instead of one, first what draws ask for, then what the game's files list. On a driver made to take 100 ms for each, a first Dead or Alive 3 fight stood still for 4.2 seconds in all; now nothing after its first frames.
- Direct3D 12: characters, stages and effects the shader dictionary and the seed file do not have no longer stall the draw thread the first time they are shown. A draw waiting for its own pipeline state goes with other shaders, and those got theirs on the draw thread; the worker now makes them ahead for the cull modes and stencil tests the game uses. A Dead or Alive 3 fight with a character that is not in the dictionary made 14 at its draws from character select on, 10 of them in one frame; now 3 or 4, one at a time in the fight.
- Direct3D 12: the pipeline states of the renderer's own passes are made ahead in a first play too, for a game with an entry in the dictionary. From Dead or Alive 3's start to frame 5000, 12 are made at a draw instead of 52, all before the game's title is known.
- Direct3D 12: a game no longer runs ahead of the GPU until the renderer's memory for constants is full and then stands still in the middle of a frame. It is held at its flips, as on Vulkan and OpenGL, and without blocking. A Dead or Alive 3 fight of 1500 frames at 2x Internal Resolution on a software GPU had 159 such waits; now none.
- Direct3D 11 and 12: surfaces cross between RAM and the GPU at the Xbox's size and are stretched or shrunk by the GPU; the cost grew with the square of the internal resolution. In the same fight the ones from RAM took 253 ms, the longest 47; now 8 in all. One that a clear is about to cover is not sent at all.
- Direct3D 12: the stencil of a surface the CPU reads comes back also where the system cannot copy the stencil plane.
- Direct3D 12: Dead or Alive 3's entry in the shader dictionary has pipeline states too, so a first play makes them ahead: 21 instead of 46 are made at a draw in the first 2200 frames from its character select. States that differ only in what has no effect are one.
- Direct3D 9, 11 and 12: decoding a texture allocates no memory of its own at the draw.
- Direct3D 9, 11 and 12: the log says when the content is closed what the draw thread spent on surfaces, textures, shaders, pipeline states and waits for the GPU, with the longest of each.
- Direct3D 11 and 12, Vulkan: Dead or Alive 3 has an entry in the shader dictionary, so its first play builds its shaders ahead. On Direct3D 12 8 states are compiled at a draw in its first 5000 frames, from 18 to 22 in its first 4000. Entries for console games go by title ID, since their images can have any name; `libretro/tests/seed-title.py` makes one from the seed files a game's play has left.
- Direct3D 12: textures are placed in blocks of memory a worker makes ahead, instead of each asking the system for memory at the draw that first samples it. Of 979 textures in Dead or Alive 3's first 5000 frames 30 still do.
- Direct3D 9, 11 and 12: a game's seed file has the states it drew with and no longer also the stand-ins some were first drawn through.
- Direct3D 12: frames are handed to RetroArch without a copy. The core asks for version 2 of its Direct3D 12 interface, which reads the renderer's texture where it is; version 1 copied the whole frame on the core's thread, 5760x3840 pixels at 8x Internal Resolution. A frame the frontend still reads is never drawn into, with either version, and a frame is waited for at its own fence value instead of at whatever the renderer had submitted since.
- Direct3D 12: the pipeline states a game was drawn with are kept in its seed file (`shader_seeds/<game>.seed`, with Smooth First Play on) and made on the workers when it is played again. They were made again at the draws that first needed them in every session, which stutters. From Dead or Alive 3's start to frame 4000: 48 made at a draw in the first play, 9 in the second and 2 in the third.
- Direct3D 12: a surface without alpha that is sampled as a texture is read as it is, with an alpha of one, instead of being drawn into a copy first.
- Direct3D 12: a texture or surface let go of is reused for the next of the same size and format instead of asking the system for memory at a draw.
- Direct3D 9, 11 and 12: no memory and no read-back texture is set aside for each frame slot unless frames are handed over through memory: 88 MB of each a slot at 8x Internal Resolution.
- Direct3D 12: draws whose shader constants stay the same from frame to frame (menus, the HUD, anything still) were drawn with other draws' constants after a while: at another size or place, with the wrong texture scale, or not at all. Dead or Alive 3's character select showed a magnified piece of itself over the screen above 1x Internal Resolution and nearly nothing at 1x. The renderer puts constants in pages it starts over once the GPU has read them, and a buffer that was not written again went on pointing into its old page; each constant buffer now keeps what it holds and is put in a page again when its page has been started over.
- Direct3D 9, 11 and 12: a surface a game binds swizzled and not by turns (the depth buffer of a cube map's faces in Dead or Alive 3) was read back to RAM and sent up again at every change, and each trip waited for the GPU: some 1500 waits in that game's first five thousand frames, now 11, with a third fewer command lists submitted. Such a surface stays on the GPU, as it does on Vulkan and OpenGL.
- Direct3D 12: shaders a worker has built are also compiled by the driver on that worker, through a pipeline state made there for it, instead of in the first pipeline state a draw makes with them. In Dead or Alive 3's first play 24 pipeline states are still made at a draw with shaders not compiled yet, from 36.
- Direct3D 9, 11 and 12: when the content is closed the log says how many surfaces were read back to RAM because another took their place, and on Direct3D 12 also how many command lists were submitted, how often and why the renderer waited for the GPU, and how many pipeline states were made at a draw and ahead.
- `system/parallel-xbox/` is made when content is loaded, also when the BIOS is not there yet and the load ends at the message naming it; it was made only with the hard disk, after the BIOS was found.
- The core's folder in RetroArch's system directory is `system/parallel-xbox/`, no longer `system/xemu/`: the boot ROM, the BIOS, the EEPROM, the hard disk, the Chihiro files and the shader seeds are read from and written to it. Nothing is read from `system/xemu/` any more; move its files over, the hard disk included, or the games' saves on it are not found. The log says so when the old folder still has a hard disk.
- Direct3D 12: the picture was black on real hardware. The driver refused every pipeline state of a game (`pipeline state refused (0x80004005)` in the log): the shaders the core writes for Direct3D 12 declared the front face as a boolean, and their signature and resource tables were not laid out as the DirectX Shader Compiler's validator requires. They now pass that validator.
- Direct3D 11 and 12: a vertex program a game uses for the first time is drawn through a prebuilt vertex stage that runs any program while its own shader is compiled on the worker, instead of compiling its vertex shader at the draw. A draw that needs a pixel shader nothing has compiled yet still compiles it there.
- Windows: content failed to load when Core Options > Video > Graphics API named another API than RetroArch's video driver draws with (Direct3D 11 chosen, `d3d12` driver) and the driver does not switch. The core now starts on the driver's own Direct3D in that case, also with RetroArch's driver switching disabled, where Auto did not find the driver's API either.
- Direct3D 9, 11 and 12: a shader stage is compiled once and shared by every state that has the same one, instead of once per state. A game's first play compiles fewer shaders at draws (Dead or Alive 3's first fight on Direct3D 11: 26, from 37) and the worker has a third of the work for an arcade game's dictionary states.
- Direct3D 9: a lost device (a lock screen, another application's full screen, a driver reset) left the picture frozen until the content was restarted. The renderer starts over on a new device as soon as one can be made.
- Direct3D 9, 11 and 12: the arcade games the built-in shader dictionary covers have their shaders built ahead from the first play, as on Vulkan and OpenGL, instead of from the second.
- Vulkan: support RetroArch's temporal upscaler (DLSS Super Resolution on the `vulkan` driver), as Direct3D 12 does. While it is on, each frame comes with motion vectors, depth and sub-pixel jitter, and is rendered at the whole multiple of the Xbox's resolution nearest the size the upscaler asks for, whatever Internal Resolution says. It needs a GPU with independent blending; nothing changes while it is off. Turning it on or off while a game runs restarts the renderer, a short pause. See `docs/vulkan-upscaler.md`.
- Direct3D 11 and 12: quads were not drawn at all. Their geometry stage calls a function with `out` parameters, which the shader translators refused, so every quad draw was dropped. They take such parameters now.
- Direct3D 9: a flat shaded quad has its last vertex's colour in both its triangles, and a flat shaded triangle list the last vertex's where the NV2A is set so.
- Direct3D 9, 11 and 12: the shader states a game draws with are kept in its seed file (`shader_seeds/<game>.seed`, with Smooth First Play on) and built on a worker thread when the game is played again, instead of at the draw that first needs them. In Dead or Alive 3's first minutes on Direct3D 9 that is 59 shader builds at draws on the first play and none on the second.
- Add a Direct3D 9 renderer for Windows, for hardware with no Direct3D 11 (it needs shader model 3): Core Options > Video > Graphics API > Direct3D 9, with RetroArch's `d3d9_hlsl` video driver, and what Auto picks with that driver. It is the Direct3D 11 renderer's front over a Direct3D 9 device of its own, with shaders written as shader model 3 bytecode in the core. No geometry stage (lines one pixel wide, flat shading from the first vertex), no temporal upscaler, the stencil is not read back by the CPU, and a shader state is built where it is first met. See `docs/direct3d9-renderer.md`.
- Direct3D 11 and 12: a 24-bit depth texture (a shadow map) was sampled through an integer sampler from a texture of floats, and its texels above half the range were decoded as negative: comparisons against it came out wrong. It is sampled as the floats it is. The shader translators now refuse an integer image instead of reading one as floats.
- For the Direct3D 9 renderer: the core writes shader model 3 bytecode from the shader generators' SPIR-V, with no HLSL and no compiler DLL, and the generators have a mode for what shader model 3 lacks. See `docs/direct3d9-shaders.md`.
- Direct3D 11 and 12: show the video overlay (PVIDEO), so movies games play through it are seen: placed, scaled and colour keyed as on the other renderers.
- Vulkan: the video overlay (PVIDEO) was mirrored top to bottom, in its place on screen and in its picture, so a movie played through it came out upside down; it is now where its registers put it, as on OpenGL. On Vulkan and OpenGL a stopped overlay also stayed on a picture nothing drew to afterwards.
- Direct3D 12: a shader state's pipeline state is made on a worker thread while its draws go out with the canonical sibling's shaders, instead of at the draw that first needs it.
- Direct3D 12: with the temporal upscaler on, frames are rendered at the height it asks for (any size, not only whole multiples of the Xbox's) and textures take its LOD bias; Internal Resolution applies again when it is off.
- Direct3D 12: support RetroArch's temporal upscaler (DLSS Super Resolution on the `d3d12` driver). While it is on, each frame comes with motion vectors, depth and sub-pixel jitter: the vertex stage is run a second time with the constants the same draw had a frame earlier. See `docs/direct3d12-renderer.md`.
- Direct3D 11 and 12: points are drawn at their size and point sprites are drawn at all (Dead or Alive 3's were missing): a point goes as an instanced quad whose corners are the sprite's texture coordinates.
- Add a Direct3D 12 renderer for Windows: Core Options > Video > Graphics API > Direct3D 12, with RetroArch's `d3d12` video driver, and what Auto picks with that driver. It is the Direct3D 11 renderer's front over a Direct3D 12 device layer, with the shaders translated to DXIL in the core (no HLSL, no compiler DLL); frames are handed to RetroArch as textures on its own device with no copy and no wait. See `docs/direct3d12-renderer.md`.
- Graphics API gains Auto and defaults to it: the core renders with the API of RetroArch's video driver (Vulkan, OpenGL, or Direct3D 11 on Windows) instead of making RetroArch switch drivers, and with Vulkan when the driver is one it has no renderer for. A saved choice of Vulkan, OpenGL or Direct3D 11 is kept. On Windows this makes the new Direct3D 11 renderer the one used with RetroArch's `d3d11` driver.

- Add a Direct3D 11 renderer for Windows: Core Options > Video > Graphics API > Direct3D 11, with RetroArch's `d3d11` video driver. The shader generators' output is translated to DXBC in the core (no HLSL, no compiler DLL). The renderer draws on a device of its own and hands frames to the frontend's as shared textures, so neither waits for the other. It is a first version: Vulkan stays the default, and the video overlay, the texture quality options and the prepared-shader paths are not in it yet. See docs/direct3d11-renderer.md.

- Update libretro-common to RetroArch's current copy (only the files the core builds or includes). BIOS, MCPX ROM and EEPROM images and the OpenGL shader list are now read through one mapped open each instead of separate size, open and read calls; behaviour is unchanged.

- Fix Ninja Gaiden Black freezing when an enemy hit selects common motion after Expansion RAM relocation. The animation reader now resolves the completed upper-memory resource while file partitions keep their native boundaries. Valid allocated version 5 saves remain supported without rewriting the save or guest asset.

- Keep legacy Fast I/O, ready-motion transaction and early lifecycle regression fixtures connected to NGB RAM dispatch and state preflight. Existing ordering and failure controls remain, with explicit NGB handler/pending adapters; runtime behavior is unchanged.

- Repair Direct CPU recovery and TCG hook regression fixtures for NGB Expansion RAM. The tests now execute the current NGB predicates, distinguish exact hooks from Direct-blocked ranges, and check empty/native ownership adapters without changing runtime behavior.

- Add Ninja Gaiden Black > Enable Expansion RAM (Restart Content), default Auto with 128 MB on the guarded USA release. A native upper-memory common-motion owner frees 700 KiB of the ordinary game bank without duplicating mapped ISO data. OFF and 64 MB retain native placement; Fast I/O remains independent. Typed state and generation-bound NGB/DOA3 title-switch checks preserve separate owners. Auto-to-OFF retirement uses an explicitly empty version 6 kernel state; allocated states remain refused while OFF. Atomic loaded-RAM proofs precede owner publication. OpenGL content reload still requires a full frontend process restart. CPU/sanitizer and bounded state/lifecycle controls passed; full-game, reference-hardware and loading-time improvements remain unqualified. Version 5 saves reuse the attested resource-table observation instead of reading it twice; separate lifetime/context checks protect state publication. Net latency effects remain unmeasured.

- Reduce repeated DOA3 upper-RAM ownership metadata reads by interleaving its native free-page lists. Existing ownership, corruption and reset/load checks remain enforced with the same bounded reader. Controlled loading timings remain within run-to-run variation; no FPS or loading-time gain is claimed.

- Extend DOA3 Fast I/O's guarded native completion to the verified Kasumi and Koryu character-data reads during Time Attack Tag loading. Original reads, resource processing and loading yields remain intact, with fresh ownership checks for each native buffer. RAW functional, OFF and fresh-process restore checks passed; loading-time gains remain unqualified.

- Add Ninja Gaiden Black > Fast I/O Enhancements, enabled by default for the guarded USA executable and validated archive media. Native DVD readers and explicit installation bypasses replace bulk HDD installation; OFF after restart keeps native caching. Custom Z/T paths retain their original semantics. Start can skip supported story, gallery and scripted FMVs, including first-view story movies after the original input delay, using native cleanup. CPU source and ownership tests and a limited fresh-boot chapter-one smoke passed; full-game and loading-time improvements remain unqualified.

- Extend DOA3's guarded native file completion to 35 source-table-qualified fighter-sprite entries, including the verified 6 KiB class. Exact selector and destination bindings remain required. Live coverage is limited to the documented profiles; no general loading-time or FPS gain is claimed.

- Repair the Fast I/O entry regression fixture for native file-completion dispatch, with explicit ordering and early-exit checks. Existing startup and motion controls remain; runtime behavior is unchanged.

- DOA3 Fast I/O can service two verified small archive completions earlier in the native loading worker on the supported 128 MiB USA layout. Original reads, completion code and final yield remain in use. RAW functional checks passed; positive CHD coverage and loading-latency benefits remain unqualified.

- Repair QCOW2 read-view and frontend checkpoint test adapters for the current transport and non-DOA3 timing branch, and install the shader contract tests' SPIR-V headers in CI. Existing cancellation, ownership and cadence checks remain enforced; runtime behavior is unchanged.

- Repair regression-test adapters for shader-cache recency, disc-media invalidation and invalid translation-block flags. Existing assertions remain enforced; runtime behavior is unchanged.

- DOA3 Fast I/O extends verified Time Attack Tag motion reads to CHD using the decoder's existing request buffers. Decoding starts before the original loading yield; incomplete or failed batches use the native read path. No new asset cache or RAM reservation is added. CHD loading gains remain unqualified.

- CI fixtures now include DOA3's transient motion-read state and the renderer's unlocked-work ownership helpers. Existing migration, FIFO notification and OpenGL flip checks remain in place; runtime code is unchanged.

- Matched warm DOA3 Time Attack Tag measurements show shorter loading portions with mapped motion reads: about 183 ms initially and 66 ms for the next opponents. These are controlled-fixture results, not full-transition, FPS or cold-first-play qualification.

- DOA3 Fast I/O can complete verified Time Attack Tag motion reads from a mapped RAW ISO into the existing Expansion RAM banks. The native loading yield and motion fixup remain in use; other reads keep the native path. Full-transition and cold-load benefits remain unqualified.

- The Direct x86 learner regression fixture now includes the retained-motion hook state and checks that recovery preserves those callbacks. This repairs a CI test compilation failure; runtime behavior is unchanged.

- Direct x86 now reaches DOA3's retained-motion read and fixup hooks when Expansion RAM owns that layout. These three entry points use the existing recompiler callbacks; other code keeps its normal execution path.

- CI fixtures now follow the current Vulkan pipeline-reuse/clear routing and DOA3 reset fields. Existing numerical checks remain, with real LRU recency and complete reset-state assertions; runtime behavior is unchanged.

- DOA3 retained-motion validation now allows the existing Blink fix in unused loader padding, while preserving all loader instructions and owner checks. This fixes a save-state refusal after that helper is installed.

- DOA3 Expansion RAM can retain the first player's verified main motion in TimeAttack Tag for later roster reuse, using the existing single slot. Other admission rules, memory usage and save-state formats are unchanged; loading-time benefits remain unqualified.

- Vulkan sampler reuse now distinguishes cubemap and texture-border shapes, preserving their LOD/filtering exclusions when other settings match. Only an in-memory key changes; persistent formats and cache capacity are unchanged. Rendered-image qualification remains pending.

- Vulkan reuses the current graphics pipeline across texture-image or sampler-only changes while still refreshing descriptors and validating shader, attachment and vertex state. Native performance qualification is pending.

- Direct CPU cross-page regression tests now locate Git metadata in ordinary checkouts and linked worktrees, including relative gitdir paths and Windows paths under WSL. Runtime behavior is unchanged.

- Direct CPU regression tests now compare only defined IMUL flags while retaining CF/OF, result and invalid-flags checks. Cross-page fetch, ownership, execution and boundary-cache fixtures run in the standard test suite; runtime behavior is unchanged.

- Direct x86 can translate one supported instruction that straddles two executable RAM pages, preserving ordinary TCG fetch fallback and both pages' code invalidation. Fixed targets use the existing generation-checked jump cache only when their already borrowed first-page bytes prove an incomplete instruction prefix; legal one-page and unknown targets keep their original exits. Cache misses keep the ordinary spill/lookup; frame-time and throughput gains remain unqualified.

- Shader seed lifetime regression tests now cover both classic and shader-object renderers across repeated renderer shutdowns. This repairs a test compilation failure caused by missing fragment-service fixtures; runtime behavior is unchanged.

- Direct x86 can reconsider an integer-context handoff promotion when a later floating-point chain reaches it through a computed lookup or a fixed-exit callback. Fault and I/O promotions remain authoritative, and the old target is retired before retrying translation. Performance gains remain unqualified.

- Direct x86 remembers when an integer block runs in a floating-point chain, so a later integer-only visit does not move that block to the recompiler merely for frequent handoffs. Integer-only and fault-based learning remain unchanged. Frame-time improvements remain unqualified.

- Direct x86 retires cached TCG targets when their translated code is invalidated. This fixes stale computed-jump targets after self-modifying code with CPU Boost enabled; Direct-owned entries keep their existing exact retirement path. Only TCG blocks that have published a computed target retire its generation; never-published blocks leave the cache warm. Publication and invalidation use paired checks to reject racing stale targets.

- Prepared Shaders (Vulkan) prepares two fixed shader objects for masked color clears, avoiding per-mask graphics-pipeline creation while drawing. Clear colors, channel masks, depth/stencil operations and attachment synchronization retain the classic path's behavior. Failed optional preparation keeps the classic renderer. The option remains disabled by default; this closes a utility coverage gap and does not establish DOA3 cold-play recovery or a frame-time improvement.

- DOA3 Expansion RAM can retain one verified motion asset for another character bank requesting the same source. Eligible DVD reads go directly to final upper storage; each bank keeps a separate mutable index. The additional slot is bounded to the largest supported asset and is never evicted during a session. New v4 states validate the retained source before resuming; earlier v3 states keep their original 8 MiB layout. Avoided reads and fixups are verified; loading-time, FPS and cold-play improvements remain unqualified.

- DOA3 Fast I/O again bypasses the bulk HDD-cache copy with Expansion RAM on Auto at 128 MB. Waiting for the motion-bank constructor no longer suppresses the one-shot startup patch; savestates still wait for construction to finish.

- **Dead or Alive 3 - Enable Expansion RAM:** Auto moves four character motion buffers into 8 MiB of upper RAM, recovering 8 MiB for ordinary game allocations in the supported original USA build. This works with RAW ISO and CHD independently of Fast I/O; the additional CHD sector cache still requires Fast I/O. New motion-layout states describe both allocations and validate their ownership before resuming. No loading-time or FPS improvement is claimed.

- DOA3 expansion RAM serves fully cached DMA reads across a cache-block boundary through two pinned spans with one provider completion. Generic/PIO reads retain their contiguous-source path. No gather buffer, extra request slot or guest RAM is added.

- DOA3 expansion RAM distributes 1 MiB CHD asset blocks across the existing 16 MiB working set to reduce repeat-read collisions. Earlier direct-mapped states keep their original cache layout; unsupported mapping markers fall back to ordinary DVD reads. No additional guest RAM is reserved.

- DOA3 expansion RAM avoids recopying immutable sectors already present when a larger CHD read partially misses the working set. Cache ownership notifications and dirty ranges cover only the needed replacements; deferred DVD completion and borrowed-view lifetimes remain unchanged.

- Raw ISO savestates use the native format with Enable Expansion RAM on Auto, so older native checkpoints remain loadable. Earlier raw-ISO expansion wrappers remain readable in their original mode. CHD expansion-memory layout checks remain strict.

- **Dead or Alive 3 (original USA release) - Enable Expansion RAM:** Auto uses a bounded 16 MiB guest-owned CHD asset working set plus 64 KiB metadata when actual System Memory is 128 MB and Fast I/O is enabled. A guarded in-memory boot extension supplies a private upper-RAM allocator for the supported kernel; BIOS/disc files and ordinary MM/GPU allocation policy remain unchanged. Unsupported profiles fall back; mapped ISO reads need no extension/cache. Restart content to apply. Cache-v2 states validate mode, disc and MM ownership; older native states require OFF. Native boot/reset and RAM-exact save/load passed; cold gameplay and performance remain unqualified.

- **Dead or Alive 3 (USA) - Fast I/O** defaults to ON: read the three startup archives directly from DVD instead of building large utility-HDD copies. Works with 64MB or 128MB System Memory; restart content after changing the option. OFF retains the original startup path.

- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: looking through his eyes (R3, then the right stick) turns the view as at 60. How far the look stick has come was eased an eighth of the way every run, so the view started turning twice as fast at 120 and went some 4 degrees further for the same hold. The eighth is the speed's part of it now, as is the quarter the width of the view goes by when the bow is drawn (read from the code: no state here draws the bow).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the camera in a fight goes where it goes at 60 again. What the following camera is after was worked out on whole runs only since the last change; in a fight it is after what moves by the run, so it went half as far a sixtieth and the aim was 0.75 off 60's after a second. It is worked out every run again, its eases (an eighth and a 128th of the way left) the speed's part of them: running sideways the aim stays within 0.03 of 60's, in a fight within 0.09, and the run sideways and jump to a ledge goes as at 60 at 120 too.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the camera that follows the player goes where it goes at 60. Where its eye and aim are to go is eased by an eighth of the way left each time it is worked out, and it was worked out every run, so it moved twice as fast at 120: running sideways the aim was up to 0.28 ahead of 60's, and after a run sideways and a jump to a ledge the turned camera sent the player off the ledge where at 60 he runs on. It is worked out on whole runs (0x46926); the aim is now within 0.01 of 60's at 120 and 0.02 at 90, and the run and jump go as at 60 at 90.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the records of what a character touched move down one a sixtieth again. The game keeps the newest, the one before and the one before that, and what a character may do next asks for the one before; moved every run, at 120 that one was half a sixtieth old and cleared before the whole run that asks. Turning about to run on after landing on a ledge with the stick held came at the third sixtieth at 60 and was missed at 120, where the turn went on for its six. They are moved on whole runs (0x1fbd0).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the camera and a character's turning go by the sixtieth. The camera's eye, aim and angles follow what they are after a step at a time, a sixtieth's step each run: they caught up twice as fast (running sideways in state 1 the eye had come to its end 60 sixtieths in at 120, where at 60 it was still 0.08 short). Each step is now the speed's part of a sixtieth's. A character's turn by the angle its state asks (half the way left, at most a motion's most: turning about, standing up after a fall, running round) was taken every run and came round in half the time; it is taken on whole runs. And the turn a motion makes towards a mark is the speed's part of a sixtieth's.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: four more counts go by the sixtieth. How long a character has stood where its motion may be left for the next (the word at +0x1e6 of its object, which what may follow asks for) was counted every run: after one sword stroke it stood at 62 at 120 where it comes to 31. And three counts down kept for each character before its turn (0x29215, 0x29231, 0x2926b): a byte at +0x654, the frames left of what a motion's script gives it for a time (+0x180, +0x182), and five frames for one in state 0xbd. They ran out in half the time at 120; none of the three was met counting in the states this was measured with.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: a jump lasts as long as at 60 again. The change that made the riders land also looked for the ground under and around a character as far as its step of a whole sixtieth goes (0x202dd, 0x20310), on the reasoning that a run's step is shorter. The ground was then met a run before the character comes to it, and a jump was over after 40 sixtieths where it takes 41 (and the next could begin a sixtieth early). The game's own reach is back; the riders land without it, at 183 sixtieths at 120 as at 60. A state saved with the version between is known by what it wrote in those places and taken back to the game's own bytes like any earlier one.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: enemies that ride in leap the whole way over the wall and land. A motion's script (its sounds and effects, when it may be left, its end) takes what is due up to the motion's time plus a half, rounded down; on a run between two whole sixtieths the half made the next sixtieth's due, so everything in a script came a run early and a motion ended before its last step. A horse's leap ended without the step that brings the ground within reach, and horse and rider stayed 2.3 above it. The script is looked at on whole runs now (0x191532, 0x1916cd, 0x1918cc). The riders had been made to land before by keeping the game's note of where they were between whole runs, which cut the leap to 65 % of the way at 120 and a third of its height: the note is taken every run again, as for everyone else.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120, three things that went by the run and go by the sixtieth now. What a level has happen (its own events: each counts its frames and does things at them) happened twice as soon at 120. The effects that are routines of their own (smoke, the fire of a blast) moved, grew and went out twice as fast: the fire of the engine room blowing up was going out 46 sixtieths on where at 60 it is still growing at 66. And the camera's shakes were over in half their time and twice as quick.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: how long a character's shape has touched the same thing is counted in sixtieths. The size the shape is taken at grows by that count, and it was counted every run, so it grew twice as fast at 120.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: he gets up from the ground. The motion a character goes on in when one is over was asked for every run, and on a run between two whole sixtieths it was asked before the motion he waits in had been put: the answer was the motion before, so getting up (A) ended in lying down again, every time. It is asked on whole runs.
- The hard disk's cache partitions are never emptied for a session that did not close. They still were when the session was cut off within 600 frames of a write to them, and Ninja Gaiden Black writes its cache as it plays, through a movie too (it copies the next part's data from the DVD): a frontend killed there had X, Y and Z emptied at the next load, and every savestate made before showed a black screen from the movie's end on, with Unlocked FPS on or off, at every load after. Nothing a guest wrote is lost when the frontend dies, on either kind of image, so there is nothing to protect a game from. States made before the caches were last emptied go on once the game has built its cache again: start the game without a state and load its own save.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: enemies decide as often as at 60. What an enemy decides (when to come at him, to guard, to get out of the way) was run every run: its waits were over in half the time at 120 and two thirds of it at 90, and each chance it takes by the difficulty was taken twice a sixtieth at 120. It is run on the runs that are whole sixtieths.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: hits land as at 60. The game reads who hit a character every run and has forgotten it by the next, and what it does about a hit is done on the runs that are whole sixtieths: a hit read on a run between two was gone before anything was done about it. At 120 that was every hit found on a whole run, about half of them, and at 90 a third; a blade went through an enemy, or an enemy's through him, and nothing came of it. A hit read between whole runs now waits for the next one. A state saved with the option on at an earlier version is taken to this one at its load, as before; the versions with 77, 80 and 82 places were not known as earlier ones and are.
- A savestate goes on after a session that did not close. The core emptied the hard disk's cache partitions X, Y and Z at the load after any session that ended without closing (a crash, the frontend killed), against a game cut off partway through writing its cache. A game that reads its cache as it plays (Ninja Gaiden Black reads a level's data from it) then stopped at its next read of it from every savestate made before, the frontend was killed for that, and the caches were emptied again at every load after: Ninja Gaiden Black stopped at the end of a movie, with Unlocked FPS on or off. The caches are emptied now only when the session was cut off within 600 frames of writing them; cut off with them at rest they are kept, and the log says which. States made before the caches were last emptied go on once the game has built its cache again (boot it and load its own save).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the game no longer stops when a movie is over. While the play stands still the game is run a sixtieth at a time, and the wait for the frame each run is due at was a loop that turned on the spot: the game's other threads did not run while it did, which through a movie was most of the time. The wait is slept now (the game's own sleep of a millisecond). The test of the code ran none of what came after a cutscene's first run since that run was made to wait: it runs it all again, the wait with a sleep that counts the frames, so a wait that does not sleep never ends and fails it.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: a movie is run as at 60, a frame of the game for each of its own. The game shows a movie every other sixtieth; with the option on it was run every sixtieth, twice for each frame of the movie. In state 62 the game runs 0.5 frames a sixtieth through the movie at 60, 90 and 120 now (1 at 120 before).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: essence comes to him as at 60. The pieces in the air were moved, slowed, bobbed and let go to him one after another once a frame, so at 120 they came twice as fast and drifted twice as far. A sixtieth's worth of all that is done in the frame that completes one. In state 32 the glow of five pieces taken in begins 20, 41, 49, 59 and 71 sixtieths on at 60 and 21, 42, 49, 60 and 71 at 120 (19, 40, 44, 50 and 55 before).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the essence the dead leave stays as long as at 60. Each piece counts the frames it has lain there, fades by the count and is taken in when it is up; at 120 it was up in half the time. The count goes on in the frames that complete a sixtieth. Of 48 pieces 33, 20 and 6 are left 60, 75 and 90 sixtieths on at 60, and 35, 20 and 6 at 120 (6 after 60 and none after 90 before).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the spark of a hit goes through its pictures as fast as at 60. An effect that is a run of pictures is stepped on to the next when its time comes to one of every so many sixtieths; with two frames to a sixtieth it was stepped on on both, two pictures at once, and was over in half its time. Where the fireball of Art of the Inferno lands the spark shows one picture every 8 sixtieths at 60, 90 and 120 (two at 90 before).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the play stops as long after a hit as at 60. While it stands still (a hit's stop, a menu, a cutscene) the game is run a sixtieth at a time, each run due the frames after the last that a sixtieth is worth; the first of them came the frame after the last run of the play, with what that run had left of a sixtieth still counted. It is due a whole sixtieth after it now. The 12 sixtieths the play stops for when the fireball of Art of the Inferno lands were 10.5 to 11 at 120; they are 11 or 12 (12 or 13.3 at 90).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: effects last as long as at 60. Each of the game's forty effects (what a ninpo, a hit or a pickup shows) counts the frames it has been going, and what it does when and when it is over go by that count: at 120 an effect was over in half its time. The one that carries the fireball of Art of the Inferno was gone before the fireball left his hand: no flame was drawn on it, and the play did not stop when it landed. The count goes on in the frames that complete a sixtieth, as does that of the game's timed things (the stop of the play after a hit). Three effects the cast sets off last 31 to 33 sixtieths at 60, 90 and 120 (16 to 17 at 120 before). An effect's own steps are still taken every frame: see Not done in `docs/ngb-unlocked-fps.md`.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: a fireball (Art of the Inferno) starts as high as at 60. What is shot or thrown is first put where it starts from and then flies by its motion; the step of a frame is the speed's part, and the first, which is no step, was halved too: the fireball started 0.5 up from his hand where it is 0.9 and flew in under the boss. An arrow's first step is the game's as well now. Whether the boss is then hurt by it still differs from 60 (see the notes).
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: a boss flies from place to place as fast as at 60 (she crossed her hall in half the time at 120: the fastest she goes and what she gains a frame were a frame's, not a sixtieth's), and GAME OVER no longer flickers over his death, which is run as a cutscene is now, at the frame of every other blank the game shows it at.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: thrown down on stairs he no longer slides most of the way down them (2.7 units at 120 where it is 0.6 at 60; 1.0 now, 0.9 at 90). A character is pushed out of what it is in once a frame, by all of the way; where one push does not free it, as lying across steps, it went on by a push a frame, twice as fast at 120. The push is the speed's part of the way now. He also runs on after a turn as at 60 again, which had changed with the enemies' motions being held to sixtieths. A state saved with the version before is brought back to the game's bytes first.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: what pulses in the HUD pulses as fast as at 60. Its ten phases were stepped each time the HUD was drawn, every frame; they go on in the frames that complete a sixtieth. The two routines for it are in the padding after two of the game's functions, the patch's page being full. A state saved with the version before is brought back to the game's bytes first.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: two more counts of the play go at 60 a second: how long the play has taken the pads the way it does, which an enemy's next move can wait on, and a count down of 30 frames after the stick is pushed. Both were stepped every frame. A state saved with the version before is brought back to the game's bytes first.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the windows of the pads are as long as at 60. The play keeps where the stick was the last 30 frames, how long each button is held, how long ago the presses before were and how long a press is still taken (12 frames); it stepped all of that every frame, so at 120 a press was remembered for 6 sixtieths, a button counted as held twice as fast and a turn of the stick had to be made in half the time. It is stepped in the runs the pads are read in, 60 times a second. A state saved with the version before is brought back to the game's bytes first.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: enemies wait as long before their next move as at 60. Each character counts the frames since it was last aimed at (and three counts like it), and what it does next waits on those; they were counted every frame, twice as fast at 120, and are counted 60 times a second now. A fall's step is kept no longer than the speed's part of the game's 0.5, so a long fall no longer ends up twice as fast at 120 (from the code; not measured in a game). A state saved with the version before is brought back to the game's bytes first.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: an enemy goes from one motion to its next as at 60. A character whose motion is over is first put in the motion it waits in and then asked what it does next; the first was done every frame and the second 60 times a second, so a motion that ended between two sixtieths left the enemy drawn waiting for a frame (a boss between every two of her motions). Both are done on whole runs now.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the game over screen no longer flickers, and his death takes as long to get there as at 60. Without play to pace (the title, the game over screen, and a menu, a map, a shop or a message the play stands still for) the game now runs as it does in a cutscene, every run a whole sixtieth at the game's own speed and not begun before its vertical blank: those screens draw as they run and count their own frames, so a held direction repeats as fast as at 60 too. The game counts the frames drawn of his death, fading the screen from the 60th and ending at the 180th; they are counted on whole runs (the game was over in half the time at 120), what is done at the 60th is done once, and the fade steps by the speed's part.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: arrows fly as fast as at 60. What an arrow's motion moves it by a sixtieth was taken every frame, 3 a sixtieth at 120 where it is 1.5, and an arrow shot from close by could be past the player before a hit was asked for. Its step is the speed's part of that now (1.5 a sixtieth at 60, 90 and 120; a hit takes 120 from the player at each). The patch's code begins 0x100 earlier in the header's page, in the zeros after the header, the rest of the page being full; a state saved with the version before is brought back to the game's bytes first. `libretro/tests/rom/ngb-fps.asm` runs the routine.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the room no longer goes black behind a message (looking at a fallen ninja). The task that steps a level's moving obstacles was held to 60 runs a second whole; it also sets up how the room is lit, and with that left out on the last frame before the message stopped the play, the walls and floor were drawn with a light on and stayed black until the message was closed. Only the obstacles' step (0x2cb1a1) is held now; the swinging balls keep their pace. A state saved with one of the two versions before is brought back to the game's bytes first. `libretro/tests/rom/ngb-fps.asm` has the task run every frame and the step 60 times a second.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the game no longer stops in a cutscene. A cutscene's code has things happen on the frame its count is at, in parts that run every frame; the count was stepped 60 times a second, so between two sixtieths those happened twice. In one scene that is taking 400 handles of a pool of 511, and the second time the game stopped in the pool's own trap. While a cutscene plays, every run is now a whole sixtieth at the game's own speed and the frames between are waited out with the picture kept: a cutscene is shown 60 pictures a second at any rate and takes exactly as long as at 60. The rate comes back with the first frame after it. `libretro/tests/rom/ngb-fps.asm` and `test-ngb-fps.py` have the cutscene's runs and the way back.
- **Ninja Gaiden Black - Unlocked FPS** at 120: the player does not flicker between two poses. The fix for the grab held all of what is done for each character before its action to 60 runs a second, and part of that sets up the pose that is drawn: in some moves (a held move with the flails) every other frame showed another pose. Only the question whether the character is hit is held now (0x2af77); grabs still end when the grabber lets go and a sword hit takes what it takes at 60. `libretro/tests/rom/ngb-fps.asm` fails on the earlier code: it counts that the rest runs every run.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: bats fly nearly as fast as at 60. The way one that flies goes forward was taken from its speed once a frame as it stands, so a bat covered some 1.4 times the way at 120; it is the speed's part a run now: nine bats cover 0.100 a sixtieth at 60, 0.105 at 90 and 0.110 at 120 (the rest is the step their pose gives them, not scaled yet). A state saved with the version before is brought back to the game's bytes first.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: a level's moving obstacles (the swinging spiked balls) keep their pace. The task that steps them (0x2cb080) ran once a frame, so they swung twice as fast at 120; it is run 60 times a second with the tasks of the events and cutscenes.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the right stick turns the camera as fast as at 60. What the stick turns and tilts the camera by was taken once a frame as it stands (2.17 degrees a sixtieth at 60, 4.3 at 120), and since walking goes by the camera the player turned sooner with it: the game seemed to speed up when the camera was panned. It is taken times the speed, round the player and through his eyes. The game was looked at for frame skipping and has none by time: a run of its tasks is one frame at every rate.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: a grab (a ghoul's bite) ends when the enemy lets go. What a hit does to the one it lands on was worked out every frame while the one who hit decides 60 times a second: a grab that landed between two sixtieths put the player into his motion half a sixtieth before the grabber went into its own, the two ended a tick apart, and the player stayed down losing health after the enemy had gone, until he died. It is worked out on the same runs now; a sword hit still takes what it takes at 60. `libretro/tests/rom/ngb-fps.asm` counts the runs.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the map, the menus, the shop and message boxes do not flicker. They are drawn by the task of the game's events as it runs, and that task is held to 60 runs a second so that events keep their pace: every other frame at 120 (one in three at 90) had nothing drawn and came out black. While the play stands still for such a screen the task is run every frame and the pads are read every frame; one press is one step, as at 60. `libretro/tests/rom/ngb-fps.asm` runs both.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: the prompt for a button (as "Interact" over a body) shows its words. The game's events ask for a prompt each time they run and the HUD takes it down on a run nothing asked for it; with the events at 60 runs a second the prompt was taken down and put up again every other frame at 120 (two of three at 90), so its frame was drawn and its words never got past the start of their fade. The HUD looks for the asking on the runs that complete a sixtieth, and the fades and moves of the screen's text, counted in runs, are stepped on those runs too. A state saved with the earlier version is brought back to the game's bytes first, as before. `libretro/tests/rom/ngb-fps.asm` runs both routines; `test-ngb-fps.py` has the two places and the fifth version's restore.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: no white screen when essence is picked up. The flash of the essence counter is timed by what is left of a two-second count that the game keeps in frames of the rate, and its code took the count to start at 120: at 120 frames a second the flash began 130 frames out instead of 10, a white quad over the whole picture that faded in and wrapped round every ten frames. The time it has lasted is worked out in sixtieths from the count at any rate. From the reported state the picture's brightest frame is 53 of 255 at 90 and 120 (52 at 60; 219 before at 120). The flash moves in sixtieths at any rate. Also measured, nothing changed for it: a hit takes the same from the player at 60, 90 and 120 (100 for a rider's charge; 50, eleven times 5 twelve sixtieths apart and 230 for being dragged) and a sword hit takes the same 80 from a rider.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: a level's opening shot lasts as long as it does at 60. The camera's step along a path laid out for it (0x435a0, one of the camera's ways of working) was taken every frame, so the sweep that shows the level's name was over in half the time and the game then showed the place without the player until the rest caught up; the step is taken 60 times a second. From the reported state the cut to the play's camera comes after 120 sixtieths at 60, 90 and 120 (60 before at 120). The camera that follows the player is not touched.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: enemies that ride in end on the ground. Before each run of its tasks the game notes where every character is; for a character on a path laid out for it (state 0xff of its object: the riders coming over the wall) that note is now taken 60 times a second, as what steps along the path expects. At the end of their path the riders stayed 2.3 above the ground; from the reported state the horse now ends at -53.26 and its rider at -51.56 at 60, 90 and 120 alike. A state saved while they already hung in the air keeps them there. A state saved with the third version of the option is taken back to the game's own code first, like the earlier ones.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: cutscenes and scripted events run at their own pace. The task that steps a cutscene (0x1dbee0) and the task of the game's events (0x2df590: who comes in when) ran once a frame, so at 120 a cutscene's cuts came in half the time while its voices played at theirs, and enemies rode in after half the wait; the scheduler runs these two tasks 60 times a second. Measured from the reported states: the first cut of the cutscene after 205 sixtieths at 60, 206 at 120, 205.3 at 90 (103 before at 120); the riders at the wall after the same 150 at all three. What these two tasks move is stepped 60 times a second at any rate. A state saved with the second version of the option is known by what it wrote and taken back to the game's own code first, like the first's. Not done: the enemies on horseback still end their ride-in 2.3 above the ground at 90 and 120 (the step down at the end of their path is not taken), the white flash of the essence counter, the jump from wall to wall that lands two sixtieths early.
- **Ninja Gaiden Black - Unlocked FPS** at 90 and 120: moves keep the timing they have at 60. A character's action (the ticks of its state and the events they set off, 0x29d30) ran once a frame, so a jump left the ground and a hit of a combo came out after half the time at 120; it is run 60 times a second now, on the same frames the pads are read (a press is seen once, by the frame that acts on it). A motion that carries the character with it (a climb up a wall, a run along one, a vault) threw the character up and down between two of its frames: the game keeps a pose it has worked out for a frame, and a pose kept from before the character was moved was mixed with one from after; a pose is worked out again each time it is used. A fall added a sixtieth's acceleration every frame and came down too fast; it adds what the frame is worth. With the Y, X, Y combo and a jump up a wall, along it and off to the next from two of the reported states, every motion lasts as many sixtieths at 90 and 120 as at 60, to within one. A state saved at 90 or 120 before this is taken back to the game's own code first, whatever the option says now (a newer build did not know the older one's code, and OFF left it in). Not done yet: the white glow when many orbs are picked up at once, a jump from wall to wall that lands two sixtieths early, and the rest of what the game counts in frames. docs/ngb-unlocked-fps.md.
- **Patch Manager > Ninja Gaiden Black - Unlocked FPS (Experimental)**: OFF, 90, 120, for the USA release, shown while it runs. The game runs its tasks a whole number of times a frame and scales what a run of them moves by a speed it keeps as a float (1.0, with the runs a second as a byte, 60, for what it times in seconds): the option sets the two for the rate, and the console's vertical blank and the frontend run at it, as for Dead or Alive 3. What the game counts in whole runs is held to 60 a second where it has been found, by code put into the unused end of the XBE header's page that the counting places call (`patches/ngb/`): so far a character's ticks in its motion and the ticks of a hit's stop, for the player and the enemies alike. Not yet: the other counters kept in runs (enemy AI timers, effects), and whatever in the camera, the cloth and the particles is not scaled by the game's speed; `docs/ngb-unlocked-fps.md` has the findings and the method. Nothing is kept outside the guest: the rate is read back from the game every frame, so states saved at one rate load with any setting. `libretro/tests/test-ngb-fps.py` (what is written, and that OFF restores every byte) and `rom/ngb-fps.asm` (the code itself, under both CPU cores: 360 runs count 180 at 120 and 240 at 90) are in `run.sh`.

- What the core's C code prints with `fprintf(stderr, ...)` (some 800 places, QEMU's and the Xbox devices' alike: a shader that did not compile, an unimplemented texture format, the Chihiro boards) is the frontend's log too, as information, a call a line. The core's build defines `XEMU_STDERR_TO_LOG`, and `qemu/osdep.h` then gives `fprintf()` to a function of its own that is `fprintf()` for every other stream and when the frontend has no log.

- The core's own reports - QEMU's `error_report()`, `warn_report()` and `info_report()`: which CPU core runs, what Skip Redundant Render State rewrote, the line about a second invalid block of the same code - are lines of the frontend's log now, at its error, warning and information levels. They were written to stderr, which a frontend's log file does not have (and nobody sees on Windows).

- A jump to an address with neither RAM nor ROM behind it no longer ends the core with a segmentation fault (both CPU cores). The translator is given the host address of the code it is to translate, and for such an address there is none: the variable was left as it was, and the two checks that look at a block's first bytes for a known wait loop read through whatever it held. No host address is one now, as the callers already took it to be. The guest runs what is read there, as before: `rom/direct-core.asm` case 18 jumps to 0x0C000001 and gets the page fault of the `ADD [EAX],AL` that zeroes are; the core before this does not survive the case.

- DSP regression coverage now follows late GP output through the EP ring reader and checks source-time bounds and cross-engine restores without adding guest execution time.

- Added an opt-in GP 5.1 diagnostic monitor, negotiated per content load with six-channel frontends and folded to stereo on classic frontends. Defaults are unchanged. Queued audio preserves its layout across saves, and declined frontend frames remain queued instead of being lost.

- Added two optional AC97 audio sources for 48 kHz stereo. Raw PCM plays the DMA samples directly. Analog applies the guest master and PCM mixer levels. APU remains the default.

- AC97 DMA follows the active sound-engine clock, honors descriptor alignment and loops through the last valid index. Odd descriptor lengths preserve stereo pairing. Content reload clears playback and mixer state. Probing unused registers returns the appropriate byte values.

- VP signed 24-bit PCM now reads the high 24 bits of its 32-bit container, matching GP DMA format-2 loopback. Negative samples and arbitrary low padding bytes retain the intended signal instead of turning padding and shifted sample bits into audio.

- Vulkan can prepare previously observed ordinary native fragment owners on its existing worker and adopt exact ready owners without draw-side allocation or driver calls. Unknown or unfinished work keeps the exact ordinary fallback; native GPU correctness and timing still require qualification.

- Vulkan shader-object draws can reuse shader words completed after the last seed input or between guest flips. Bounded FIFO service keeps existing fallback rendering and avoids native GPU creation, waits, allocation and ready-owner eviction at that service point. This removes a source of repeated SPIR-V emission; native shader/pipeline creation and cold-play stutter remain open.

- GP DSP accesses to unpopulated X memory now return zero and discard writes, including DMA descriptor and payload crossings, instead of producing full-scale data or terminating the core.

- A crash to the desktop in Jet Set Radio Future (an assertion, `existing == NULL` in `do_tb_phys_invalidate`, on a write to a page with code) is taken away at both ends, without the game at hand to see which path it took. Blocks made invalid are kept to be found again by their bytes, and the table of the kept ones stopped the core when it was given a second block of the same code. One way to that is in the source: the block that runs what is left of a time slice took all its flags from the block that could not be entered whole, CF_INVALID with them if that one had been made invalid meanwhile; no lookup finds a block made with that flag, so the next time another is made of the same code, and when both are invalid the table has its like. That flag is no longer passed on. And a second invalid block of the same code is now only not kept (it is translated again if it is needed), with one line in the log that says which two blocks they were. `libretro/tests/test-invalid-block-twice.py` runs both pieces of the source and fails on the core before this.

- Skip Redundant Render State is a general option, **Video > Skip Redundant Render State (Restart)** (`xemu_skip_redundant_state`), no longer under Patch Manager: it acts on the Xbox SDK's Direct3D 8 library, whichever game is linked with it, not on a title. A setting made under its first name (`xemu_patch_d3d8_state`, a few hours old) is not carried over.

- CPU Core "Direct x86 (Experimental)": fixed a hang of Dead or Alive 3 in a fight (the picture stops, the frontend goes on). REP MOVS and REP STOS run as the host's own, for as many iterations as the instructions the block may still run; when some are left the block is left at the instruction with RF set, and the instruction that sets RF there came after the guest's flags had been put back in the host's, so the flags stored for the guest were that instruction's: ZF and CF clear whatever the guest had. The game copies its lights with `dec ebx; rep movsd; jnz`, and once in some tens of thousands of frames the last of those copies was cut in two and the loop went on past its count, over memory, until the kernel stopped on the page fault. RF is now set before the flags are put back. `rom/direct-core.asm` case 17 has both instructions 40 times with more iterations than a block's instructions and every flag checked after; the core before this fails it under Direct x86. The recompiler was not affected. (Since the change that made the direct core's string instructions native.)

- Added **Patch Manager > Skip Redundant Render State (Restart)**, off by default: a performance patch for games built with the XDK's standard Direct3D 8 library (3911 to 5849) that set the same material or transform before every draw. When the game starts, the core rewrites the heads of `D3DDevice_SetMaterial`, its like (the back material) and `D3DDevice_SetTransform` in the game's memory so that they compare the value with the one the device has and copy and mark only what differs; the library otherwise recomputes lighting and resends the state for every call. The new code fits in the bytes of the old and is found by its exact instructions (`patches/d3d8/xemu-d3d8-state.h`), so it follows the library wherever a game's linker put it and leaves any other code alone. Measured: Dead or Alive 3 in a fight, 21% fewer command words to the GPU a frame (35% without index data), the GPU-side threads 11% less CPU time with draws left out, the emulation thread about 2% less; frames 60 and 139 of a fight identical to the byte with it on and off. The heads are rewritten in Dead or Alive 3, Dead or Alive Xtreme Beach Volleyball and Dead or Alive 1 and 2 Ultimate (through the disc's launcher); Ninja Gaiden Black has the link-time-optimised library and is left as it is. Not measured on a real GPU. `rom/d3d8-state.asm` runs all four heads rewritten and not, under both CPU cores; `test-d3d8-state.c` holds the rewriting to the exact code.
- The block at a loaded XBE's entry point is the recompiler's under CPU Core "Direct x86" too: it is where the core's changes to a loaded image are made (the option above; the disc-check compatibility patch was skipped there under Direct x86).

- CPU Core "Direct x86 (Experimental)": Dead or Alive 3 with Unlocked FPS no longer runs at twice its speed after a few rounds. The patch's transaction waits for the game at a breakpoint of the core's own, on an address the game returns to once a frame, and a breakpoint is found where a block is looked up. The direct core enters the blocks its returns and other computed jumps go to without that lookup once it remembers them; since it stopped forgetting them all at every invalidated block (the change that made its floating point native), the block at the breakpoint stayed remembered and the game ran past it - for 340 frames in the save state this was found with, the game's code at 60 Hz timing the while and the display at 120. Adding a breakpoint, the host's or the guest's, now makes the direct core forget those blocks, and it remembers none while there is one. `libretro/tests/test-breakpoint-direct.py` runs the two functions that add a breakpoint and fails with the forgetting taken out of either; `rom/direct-breakpoint.asm` has a guest breakpoint on a return address and on a jump table's target after 20,000 returns and jumps there. The recompiler was not affected.

- Hard FPU (the default) no longer loses floating-point values when a block of code is left in its middle. The x87 registers a block of the recompiler computes in doubles were temporaries of the block: after a page fault of any of its instructions, the first access to a device at a place in the code (the block is made again to end there), or a write over the block's own code, the registers had the values of before the block - `FLD x; FADD [page not present]` gave the operand for the sum, and a register loaded before a read of a device register was the old one after it. CPU Core "Direct x86" with Hard FPU on had the same in the blocks it leaves to the recompiler. The doubles are now in the CPU state (TCG stores the live ones before every access to guest memory; it spilled them to its own frame there before) with a word that says which register each is, and whatever restores the CPU state for a block left that way puts them into the registers. `rom/direct-fp.asm` has the five ways (cases 6 and 15 to 18; the core before this fails 6 under the recompiler and 15 under Direct x86), and `run.sh` now compares that ROM under both CPU cores with the default options too, and holds every floating-point ROM to the same RAM and sound all four ways (two cores, Hard FPU on and off). Speed is unchanged: a floating-point loop ROM 3.07 s against 3.09 s for 300 frames, Dead or Alive 3's fight within the noise of the runs.

- Floating-point state as a processor has it, in three places the test ROMs had the recompiler wrong. FCMOV with Hard FPU on moved the register as a double, 53 bits of its 64 (8123456789abcdef came back as 8123456789abd000): it now stores the block's cached registers and moves the 80-bit image, as with Hard FPU off (`rom/fcmov-80.asm` passes with it on; `test-soft-fcmov.c`). A register written as an MMX register has its exponent field set to all ones, where it kept whatever was there (0000 under Hard FPU, 3fff without it). EMMS makes the top of the x87 stack zero as well as emptying the tags, where it left the top alone: after it, the next FLD lands in the register a processor uses. `rom/mmx-tags.asm` asserted the old behaviour and now asserts a processor's, measured on the host and as the SDM's table of MMX effects on the x87 state has it. A game sees a difference only by reading an MMX-written register as x87 or by relying on the stack's top after EMMS with a stack that was not empty.
- CPU Core "Direct x86 (Experimental)" runs EMMS itself (it left the block for it, 320 times a frame in a fight of Dead or Alive 3), now that both cores give it the processor's meaning.
- `run.sh` compares the two CPU cores with the default options again in `fcmov-80.asm` and to the byte of RAM in `mmx-tags.asm`. `direct-fp.asm` stays compared with Hard FPU off, for a fault of the recompiler's Hard FPU that is still there: the x87 registers a block has changed are the old ones after the block is left in the middle - a page fault of any of its instructions, the first device access at a place in the code - which Direct x86 with Hard FPU on meets too in the blocks it leaves to the recompiler. Until that is fixed the stanza holds the recompiler's Hard FPU to failing that ROM at case 6 alone with the value it gives now, and Direct x86 with Hard FPU on to the same bytes as with it off, so that neither a fix nor a second difference passes unseen.

- CPU Core "Direct x86 (Experimental)" runs floating point itself. x87, MMX and SSE instructions are the host's own, on the host's floating-point state, which is the game's from the first block with such an instruction until direct code is left; the string instructions (REP MOVS and REP STOS among them) and DIV and IDIV are the host's too. A fight of Dead or Alive 3 takes 0.80 of the emulation thread's time it takes under the recompiler, measured over 2,200 frames with drawing left out (1,020 ticks of 10 ms for 1,000 frames; the recompiler 1,276; Direct x86 before 1,530, slower than the recompiler). Its floating point is the processor's: 80-bit registers, exception flags, precision and rounding as on an Xbox, where the recompiler's default (Hard FPU) computes in doubles. With Hard FPU off the two cores give the same memory and sound in every test ROM. The transcendental instructions (FSIN and the like) give the recompiler's results under both, and EMMS is the recompiler's. Returns and jumps between pages also find their block without the lookup far more often: the table they look in was forgotten whole at every invalidated block and every INVLPG, 88 times a frame in that fight. Built for Windows and run there under Wine with the test ROMs; not yet on Windows itself.

- Dead or Alive 3's per-frame patch probe costs less: about 3% of the emulation thread in a fight where it was 5.2% (profile shares; the difference is below what repeated timed runs resolve on the author's machine). The probe reads some 350 pages of the game's memory about 5,300 times a frame, and found each read's page record by walking the records - 50 comparisons a read. The records are now found through two small slot tables in the read context (by guest page, and by host page for the alias check); the records themselves, the fresh translation and the ownership notification of every read are as they were (`test-doa3-adoption.c` adds the full 512-page case). The copies, nearly all 4 to 16 bytes, are two overlapping moves instead of a `REP MOVS`. `memory_region_get_ram_ptr()` returns a plain RAM region's pointer without taking the RCU lock, for every caller.

- The page walk in main memory that the title patches got in the last change is now QEMU's own (`x86_cpu_get_phys_page_attrs_debug()`, `x86_walk_ram()` in `target/i386/helper.c`), so every reader of the game's memory by virtual address has it: the kernel-idle and memory-wait checks, the XBE runtime patches, `cpu_memory_rw_debug()`. Nothing attaches a debugger to the guest in this core (no gdb server, no monitor); the "debug" walk is simply how the core's own code reads the game's memory without raising a guest fault, which is why it stays. `xemu-xbe.c` is back to calling it.
- `libretro/tests/test-apu-stream-dirty.py` no longer times out on a machine with two cores or other work running: its three threads waited on each other by spinning only, each holding its core for a time slice while the one it waited for could not run. A waiter now gives its core up after a short spin; the 20,000 trials take 3 s where they took 2 minutes.

- Less of QEMU's machinery on the emulation thread. A read or write of the Xbox's main memory by a device, the DSPs or the title patches is answered from the memory map's first range instead of a walk of its dispatch tree (`FlatView.lr_ram_*`, `flatview_translate()`). The title patches' reads of the game's memory walk the game's page tables where they are in main memory rather than through the debugger's walk, which took the RCU lock, a memory-map lookup and the audio guard for each of the two entries, about 5,500 times a frame in Dead or Alive 3; the entries are still read every time and the DSP's page ownership is still told of each (`virt_to_phys_ram()`, checked against the debugger's walk's rules by `libretro/tests/test-guest-walk.py`). Object casts are no longer checked against the type's parents at every use (`CONFIG_QOM_CAST_DEBUG`, a debugging aid of QEMU's). The recompiler's hard-FPU conversions between single and double clear the register they write first, so the result does not wait for the register's last value. Dead or Alive 3 in a fight, recompiler, draws left out: about 5% less CPU time on the emulation thread (about 2,570 ticks per 2,000 frames from 2,750, measured on a machine shared with other work).

- CPU Core "Direct x86 (Experimental)" on Windows: a page of the game's memory that was read before it was written no longer costs every mapped page. The page was mapped as a read-only view, and Windows does not let a view's protection be raised above the one it was mapped with, so the first store to it failed to remap, the core took that for the host being out of mappings, unmapped all of the game's memory and let the game fault it back in a page at a time - at the next such store, again. Views are now mapped for reading and writing and lowered where the page is shown read-only. A page between two pages already mapped could not be mapped at all (it has its placeholder already, and splitting it out again fails): the view is tried regardless. A page the host refuses is left to the recompiler without touching the others. `libretro/tests/test-xd-host-win.c` runs the mirror on Windows and under Wine (`run.sh`, the DLL's lanes); it fails on the code before this. With `XEMU_XD_STATS` set the core logs the mappings the host refused and its last error code. Found by reading and reproduced under Wine; not run on a Windows kernel by its author.

- CPU Boost runs Direct3D's delay loop many iterations at a time. Every XDK game waits for the GPU in the same four instructions (a count on the stack taken down to zero); in Dead or Alive 3's menus they were 38% of the emulation thread's time. The loop's block now takes the count down by as many iterations as the count and the instruction budget both allow before it runs one: the registers, the flags, memory and the guest's time are the ones the loop reaches one iteration at a time (`rom/delay-loop.asm` has the time the same with CPU Boost off). Dead or Alive 3, power-on to the menus, 4,500 frames, with the draws themselves left out so the emulation thread is what is measured: 48.6 s where it took 66.7 s, the emulation thread 44.5 s of CPU time from 63.0 s (1.4 times as fast). With a software rasteriser drawing, nothing changes: the GPU is what is waited for. The Direct x86 CPU core does the same in its own blocks.
- CPU Core "Direct x86 (Experimental)": returns and other computed jumps find their block again without the lookup. The table they look in was only ever used for the processor mode the first block was made in, the BIOS's; in a game every return went through the lookup (68 million in 4,500 frames of Dead or Alive 3, now 6 million), which made the core slower than the recompiler there. Blocks of the recompiler's that a direct block returns to are kept in the table as well. With this Direct x86 runs Dead or Alive 3 at the recompiler's speed, to the second (48.5 s and 48.6 s as above); it is still not faster, since what is left of the emulation thread's time is mostly not the game's code: a quarter is the recompiler's code (floating point, which Direct x86 leaves to it), 7% direct blocks, the rest the sound processors and devices.

- CPU Core "Direct x86 (Experimental)" no longer runs games slower than the recompiler. A flush of the guest's TLB (a CR3 reload, most INVLPGs in the kernel's large pages) and every change to what the renderer or the audio processor watches took all of the game's directly mapped memory away, to be faulted back in a page at a time; the pages now stay unless the guest's page tables or the watched pages say otherwise. Blocks are direct whole or not at all, and a direct block that keeps handing over to the recompiler (around floating-point code) is given to it, instead of the two passing the registers back and forth; a first store to a clean page no longer costs two faults and a recompiled instruction. A page fault in a direct block before the block's own flags is taken with the flags the block was entered with. Dead or Alive 3 from power-on to its menus on Linux: the recompiler's speed (it was 1.36 times slower); integer test code still runs in about 0.58 of the recompiler's time. Not faster than the recompiler in that game yet: its hot code is floating point, which is the recompiler's. The Windows path is still untested by its author.

- Reduce repeated DOA3 effect-owner memory reads while retaining complete source and mapping checks.
- DOA3 native and ready bubble timing probes avoid a repeated dependency scan while retaining the complete callee validation.

- Keep the DOA3 patch implementation under `patches/doa3`, with the core and verification tools using that shared location.

- Check the new DOA3 debris, bubble and feedback owners and retained instructions in asset-free CI.

- Integrate the scoped DOA3 debris, bubble and Genra effect owners through the existing atomic patch transaction, retaining its fixed workspace and complete source checks.

- DOA3 groups independent code-patch preparation into one bounded atomic installation instead of repeating native preparation for each owner.
- DOA3 DOATEC tank bubbles keep native spawning, acceleration and lifetime timing at unlocked FPS; their original point renderer remains active every frame.

- DOA3 DOATEC's separate 88-piece debris keeps native movement, damping, rotation and lifetime timing at unlocked FPS; its original renderer still runs every frame.
- DOA3 Genra KO radial feedback keeps its scoped curve, fade, history retention and zoom in native time at90/120 FPS, while drawing each requested frame.
- Prepare the immutable Genra oscillator owner before battle phase2 without widening its runtime timing scope.

- DOA3 Genra alpha modulation keeps its native wait and random-target timing during the supported unlocked-FPS KO phase.
- Keep the Iron Hell blink loader guard scoped to consumed instructions so independent effect helpers can coexist.
- Keep DOA3 ownership checks and instruction-boundary CI tests building on ARM64 hosts.
- New core option System > CPU Core (Restart), on x86-64 Linux and Windows: "Direct x86 (Experimental)" runs the game's integer code as its own instructions with the game's memory mapped by the host's MMU, and leaves the rest to the recompiler, which stays the default and is unchanged. Faster on integer-heavy code; floating-point code gains little yet. Experimental: verified on Linux against the processor and the test ROMs, not yet through games; the Windows path is untested. Restart RetroArch after changing it.

- DOA3 Iron Hell's eight blinking lights retain their native visible durations and randomized wait timing with unlocked FPS.

- DOA3 cloth timing validates its model-task and paused-redraw callers before applying unlocked-rate physics.

- DOA3 admission checks avoid repeated page-identity searches while retaining fresh memory reads and ownership checks.

- DOA3 type-5 cloth keeps its original 60 Hz simulation at unlocked frame rates while the original mesh publication continues every draw.

- DOA3 Ice Cave can adopt unlocked frame rates when its particle helpers share guarded matrix-library padding.
- DOA3 Unlocked FPS: keep the DOATEC tank character animation lifetime at native speed; older saves may finish one existing partial loop before the corrected lifetime starts.
- DOA3's DOATEC lab floor mist keeps its original flow, bobbing and contact-fade timing at unlocked FPS. Both sorted fog batches still render every frame; mist simulation remains at native 60 Hz.

- DOA3 DOATEC batched glass shards retain their original bounce, rotation and lifetime timing at unlocked FPS. Their batch still renders every frame; shard physics samples remain at the native 60 Hz.

- DOA3 Iron Hell pistons, their positional sound and shake events, and 51 light-fade clocks retain native timing at unlocked FPS; piston positions and light curves still sample every rendered frame.
- DOA3 Unlocked FPS: preserve the Genra arena texture-sheet animation speed and authored KO slowdown when changing frame rates.

- DOA3 reversal cameras preserve native contact timing and curve handoff anchors while keeping intermediate unlocked-rate rendering.

- DOA3 Get Ready and Fight transitions retain their original duration across later rounds and frame-rate changes, including when a message starts during a native-rate transition.

- DOA3 Get Ready cameras admit later-round entrance scripts and preserve owned clock units when a camera is fully reset and reused.

- DOA3 accepts Start during the winner sequence at unlocked frame rates even when the press falls between its native script updates. Combat inputs and the original skip conditions are unchanged.

- DOA3 applies the verified battle script-camera clock to the ordinary mode-3 VM instead of limiting it to particular fighters and throw action IDs.

- Dead or Alive 3's KO overlay keeps its original animation duration at 90 and 120 FPS, including round-end rate resets and option changes during KO.

- DOA3 Get Ready changes reserve temporary workspace for the writes that can coexist, without increasing its allocation.

- DOA3 frame-rate changes remain usable after Get Ready ends, and camera resets retain their original minimum duration.

- The verified Dead or Alive 3 Get Ready camera transition can render at the selected unlocked rate while preserving its original duration, including FPS changes during the transition.
- DOA3 frame-rate adoption reserves exact camera, crowd and reticle packet lengths when combining game patches.

- DOA3 blizzard wind accelerates at its native rate at 90 and 120 FPS while snowflake positions continue updating every frame.

- DOA3 frame-rate adoption sizes retained helper packets by their actual byte lengths, keeping the temporary transaction workspace bounded as patches are combined.

- DOA3 frame-rate changes reserve a tighter temporary workspace based on the wait patch bytes that can coexist.

- Snow surface contacts in Dead or Alive 3 retain their authored cadence and displacement thresholds at unlocked frame rates; 90 FPS samples intermediate joint poses at uniform native contact times.
- Dead or Alive 3 refuses incomplete strand-helper code in restored states while retaining complete helper bodies for safe OFF transitions.

- Dead or Alive 3 follows each player's current model bank when restoring or adjusting the verified Hitomi gi, avoiding stale costume owners when model and player indices differ.

- Snowflakes in Dead or Alive 3 keep their native wobble clock while their positions continue updating at the selected unlocked frame rate.

- Forward-walking animations in Dead or Alive 3 retain their complete inclusive loop at 90 and 120 FPS instead of wrapping one native tick early.
- Ice Cave contact and splash particles advance at the selected frame rate while keeping native launch/gravity units and history/lifetime clocks.

- DOA3 adopted 90/120 Hz guest modes receive proportionate emulated CPU instruction capacity without changing guest time or the existing savestate wire format.

- Dead or Alive 3 improves command, charge and action-buffer timing at 90 and 120 FPS, including double-direction moves. Active input comparisons retain distinct elapsed epochs while ring coordinates stay unchanged. Older input histories and live attack caches migrate in their verified timing domains. Some short staggered button chords still depend on controller polling phase.
- Character-select previews finish their blends instead of freezing. Verified unit-speed combat controllers retain native event and recovery timing while poses advance fractionally.
- Normal follow cameras use the selected timestep, and the verified Kasumi airborne throw retains its original camera speed. Title, attract and entrance sequences retain native timing; verified frame-counted throw shots temporarily use native guest cadence at 90 FPS.
- Aquarium fins and bobbing, forest leaf rotation, crowd poses, ice animation cycles, shared wind gusts and storm scenery keep their authored speed. Forest wisps retain their native simulation cadence while rendering at the selected rate.
- Ice Cave water-surface deformation and quiet disturbances use the correct timestep, including velocity conversion and settling thresholds. Strand physics, including Kasumi's ponytail, retain their original 60 Hz simulation while their attached meshes render at the selected rate.
- Timing changes adopt all verified owners together at a completed game-frame boundary. Refused changes keep the prior coherent mode and scheduled vblank. Get Ready, KO and winner waits choose their render delay in the guest without host writes into suspended scheduler state.
- Extended cadence saves preserve separate frontend and guest refresh rates during pending adoption. These version-2 extended saves require the updated core; original and version-1 saves remain readable.
- Added regression coverage for instruction boundaries, suspended helpers, input epochs, ownership and atomic mapping refusals, exact audio/vblank phases, and x86/ARM64 timing behavior. Existing shader cold-play regression and unqualified reference-hardware status remain open.

- Dead or Alive 3 adjusts the verified Hitomi gi response at 90 and 120 FPS, and restores native response when disabling the patch or revisiting a cached costume. Other garments are unchanged.

- Regression checks now exercise the current round-delay and temporary throw-camera cadence interfaces, including resuming 90 FPS after the shot.

- Dead or Alive 3 preserves the wave speed and ambient ripple interval on the lower Lost World stage at 90 and 120 FPS.

- Dead or Alive 3 now tracks Hayabusa's airborne throw at the original camera speed at 120 FPS. At 90 FPS, this shot temporarily uses native guest timing.

- Dead or Alive 3 now renders the supported Get Ready and KO waits at the selected FPS while preserving their native duration. Aquarium swimmers now follow their paths at the original speed at 90 and 120 FPS.

- Dead or Alive 3 recovers the selected gameplay speed when a scene resets the Xbox to 60 Hz but leaves the unlocked frame step active. This also repairs affected save states on load.

- Dead or Alive 3 now gives players the stock amount of time to double-tap forward or back at 90 and 120 FPS, including when holding the second press to run forward.

- Dead or Alive 3 now keeps the selected frontend refresh rate between scenes. Encoded movies use native Xbox vblank timing and gameplay resumes at the selected rate after the movie.

- Added **Patch Manager > Unlocked FPS** for Dead or Alive 3 (original USA release). Choose OFF for stock timing or request 60, 90 or 120 Hz. The core checks the running executable before enabling the option.

- Bare DSP NOP instructions now consume one clock in both engines, matching their parallel no-operation form and correcting NOP delay-loop and GP frame-timer progress. Source-frame budgets, EP watchdog handling and frontend cadence are unchanged.

- Audio DSP pure ALU instructions without a parallel data move now use one core clock in both engines, avoiding false frame-budget overruns in MAC-heavy programs. The source-frame budget and frontend audio cadence are unchanged.

- Native DSP regression checks now recognize architectural WAIT/STOP parking while continuing to reject interpreter fallback and active nonhalting programs.

- Audio DSP DMA nodes can now select their completion status bit without aborting the core. The guest can acknowledge each selected bit independently; an ignored node control flag no longer triggers an assertion.

- Audio DSPs now retain queued frame starts and continue unfinished work within source-frame cycle budgets, keeping frontend audio cadence fixed. Startup supports the fork's polling firmware and blind initialization clears. Saves with backlog or unresolved startup phase require an updated core; ordinary representable states keep their previous format.

- Audio DSP WAIT and STOP instructions now park both the interpreter and native JIT instead of running past them. WAIT resumes for an eligible DSP interrupt; STOP requires reset. Parking stays distinct from a guest frame-complete write, and new saves preserve the power state.

- EP audio now preserves consecutive full output blocks produced in one DSP kick. Save states retain the complete queued audio after bursts; states using the extended queue need an updated core. Guest DMA behavior and DSP scheduling are unchanged.

- The GP mixbuffer now alternates its two banks on each sound-engine tick. Frames with no playing voice preserve the program's words; active voices, including digitally silent ones, replace the selected bank. Both DSP engines and saved states retain the same bank contents.

- The GP DSP frame timer now advances with sound-engine frames and guest instruction progress, including adjacent native-code reads. Timer state survives save/load; the EP watchdog timer retains its prior zero until its separate timing model is qualified.

- Save states now restore the cycle count and halted or running state of each audio DSP. Earlier saves load with both DSPs running at cycle zero. Saves containing the new DSP fields require an updated core.

- EP DSP programs now see their smaller X/Y RAM and the read-only encoder coefficient ROM. Both DSP engines keep the VP mixbuffer aliases on the GP only, including native memory fast paths. This does not add surround output support.

- DSP input and output FIFOs now preserve byte positions across ring wraps. Invalid nonempty FIFO transfers stay pending and can be stopped by guest software.

- Added Vulkan regression coverage for clears that update selected color channels. It checks untouched channels and records how often the classic renderer creates a pipeline during a clear.

- Fixed a DSP-enabled boot crash in Dead or Alive 3. Scratch DMA now keeps its address and cursor within a 24-bit DSP word, including when a transfer crosses the end of that address space.

- EP output FIFO 0 now preserves guest data for transfers shorter or longer than the 256-sample stereo output block. Short writes could previously stop emulation or replace the data with silence.

- APU scatter/gather DMA accepts valid spans ending exactly at the end of guest RAM. Spans beyond RAM are still rejected before lending a pointer; ownership guards and dirty tracking are retained.

- DSP DMA samples can cross arbitrary scatter/gather page boundaries without asserting. Whole samples still convert directly; split samples use a node-local carry of at most four bytes, with no retained host pointer. Overlapping transfer order and program-memory invalidation are preserved.

- Host writes through the GP mixbuffer MMIO aperture are discarded, matching hardware observations. Reads and internal DSP/VP access remain available. Ignored writes no longer quiesce the EP owner or enter DSP write dispatch; already-admitted aperture writes are also discarded.

- DSP DMA format 2 now places 24-bit PCM in bits 8-31 of each host slot, with a zero padding byte. Input ignores that padding byte. Format 6 retains its existing LSB-aligned behavior; strides, overlaps and program-memory invalidation are preserved.

- DSP DMA supports format-3 word pairs instead of asserting. Each 32-bit host slot packs one byte from the first DSP word and three from the second; signed strides count intact pairs. Boundary mapping, overlapping transfers and program-memory invalidation are preserved.

- DSP DMA supports 8-bit unsigned PCM instead of asserting: outbound samples round and saturate signed 24-bit values, inbound bytes expand with the unsigned bias, and unmapped DSP silence becomes 0x80. Signed strides, circular buffers and program-memory invalidation are preserved.

- Set the EP smoke ROM's ramp DMA stride explicitly to +1. A zero stride now correctly repeats one sample; the test ROM needs consecutive samples. Preserve the strict audio oracle and add exact ramp checks on both DSP engines.

- Repair the Vulkan query GPU fixture for prepared shader state. Keep its original query-result and synchronization-validation workloads, model classic unbinding, and reject unexpected object draws. Renderer runtime is unchanged.

- DSP DMA FREEZE holds a completed chain's EOL interrupt until UNFREEZE, without replaying payload or spending frozen polling credit. Reset drops held completion; an optional savestate subsection preserves it across restore.

- DSP DMA descriptor chains can cross X/Y/P window boundaries without a host assertion. Unmapped descriptor words read zero, unmapped offset writebacks are discarded, and empty nodes follow their next pointer without borrowing payload memory. Whole-window snapshots and bounded chain polling are retained.

- Update geometry-key and clear/setup regression fixtures for prepared Vulkan routes. Preserve the existing numerical and pipeline-free-clear corpora, derive geometry key metadata from the renderer, reject prepared keys in ordinary selectors, and check that clears reset stale object-draw state. Runtime rendering is unchanged.

- DSP DMA honors signed 10-bit item/channel strides, including zero and descending transfers. Interleaved scratch input and payload crossings between DSP memory windows use checked direct walks; flat-map holes read zero and discard writes. Contiguous conversion loops and program-memory invalidation are retained.

- Fix the packed-uniform regression fixture to use the renderer's actual module-owner array size and check geometry-owner invalidation. Retain all original packing oracles and add a retained-owner fault control. Runtime rendering is unchanged.

- Repair two renderer test fixtures for prepared Vulkan shaders: include native queue-target metadata and model the classic clear binding transition. Preserve the existing queue and exact depth/color/stencil oracles; add target-publication and clear-route fault controls. Runtime rendering is unchanged and cold-play recovery remains open.

- DSP DMA rejects invalid buffer IDs, invalid formats and partial 32-bit transfers without touching payload memory or applying writeback. Its existing error latch is visible and write-one-to-clear at interrupt-status bit 10. Long or looping chains yield after 4096 nodes and resume on control/status polling, allowing the DSP to STOP instead of hanging the host.

- DSP DMA STOP and completed transfers now report idle without the synthetic STOPPED flag. Reading the EOL interrupt finishes the completion polling window, frozen polls preserve their credit, and NOP/ABORT/reserved actions no longer assert or replay transfers. DSP block reset clears old DMA control and polling credit.

- DSP DMA scratch transfers use the hardware's linear buffer aliases and advance their optional offset writeback. Circular buffers use whole 32-bit units, discard the offset's low two bits and wrap only when reached from inside the ring. An offset already beyond the ring stays linear. Transfers retain direct memory walks without intermediate payload buffers.

- Repair renderer regression fixtures for prepared shaders: staging visibility, rendering/query scopes, native-owner retirement and ordinary binding decisions. Preserve existing corpora and check geometry visibility after a prepared route is disabled.

- Add Video > Prepared Shaders (Vulkan, Restart), an experimental option that prepares covered native shader objects before drawing. It is disabled by default, adds startup work and may increase GPU work. Unsupported devices, failed preparation and uncovered states retain ordinary rendering; shader-stutter recovery remains open.

- Share 120 covered logical vertex variants through 60 native owners, and prepare 16 geometry and four float-2D fragment families inside the existing module-cache budget. Constant inputs and bounded geometry/fragment controls share the existing uniform storage; references retain native objects through their last CPU and GPU consumer.

- Use dynamic-rendering attachment views without unused classic framebuffer creation, and reuse unchanged shader bindings and dynamic state within a command recording. Utilities, new recordings and fallback restore the required state. Preserve existing regression corpora and add live-admission, rollback, ownership, namespace and validated numerical coverage; missing fixtures fail their applicable checks.

- Vulkan direct vertex shaders no longer advertise attributes supplied through push constants or uniforms as vertex-buffer inputs. This fixes missing-input validation errors without changing shader calculations, seed formats or allocating dummy vertex buffers.

- Vulkan prepares seeded pipelines only for render passes requested by ordinary draws or explicit shader prewarming, so utility-only passes no longer consume the existing four render-pass slots. The queue limits and correct uncovered-state rendering remain unchanged; CI fallback tests cover the new registration dependency.

- Add Video > Prepared Shaders (Restart), an optional OpenGL startup mode for covered programmable/fixed-function vertices, geometry and fragments with complete validated native pipeline tuples. It is disabled by default: preparation adds startup work and can increase GPU cost. Unsupported states retain ordinary rendering, and first-use/restore stalls and broader shader-stutter recovery remain open.

- Share identical native OpenGL stage tuples through bounded owner records, including ordinary rendering. Keep existing cache capacities; validate optional resource creation before publication and return partial owners and reserved slots on failure. Preserve original ownership/numerical tests and add frontend latch, startup-error and historical-replay controls.

- OpenGL keeps helper lanes alive until texture sampling is complete, correcting mip selection at emulated depth-clip boundaries. Old GL program binaries are invalidated. Vulkan behavior is unchanged; shader-stutter recovery remains open.

- Keep hash-interception regression fixtures compatible with RetroArch's XXH3 dispatch macros. Explicitly undefine the public macro before installing each test wrapper, retaining strict compiler warnings, real-hash helper calls and all numerical, collision, ownership and failure controls. Runtime hashing is unchanged.

- Make GLSL and direct SPIR-V dynamic fixed-function local/spot light cutoffs reject NaN distances and ranges, matching the ordinary static path while retaining the inclusive boundary. Explicit NaN checks avoid an NVIDIA compiler transformation that defeats an inverted ordered comparison. GPU truth-table tests retain both paths and reject five incorrect guards. Refresh the GL binary-cache revision so old generated code cannot bypass the corrected cutoff. This is a correctness fix; broad prepared-lighting equivalence and performance qualification remain open.

- Keep the complete fragment fault corpus within its existing CI watchdog by searching up to four independent ranges concurrently. Only a validated numerical mismatch rejects an injected fault; crashes, malformed output and timeouts fail the check. Join every remaining context when a witness is found. Rendering code, positive coverage and the 300-second budget are unchanged.

- Compile the vertex partition fixture with the guard's real scheduling helper after its extraction into a function. Retain the independent 42,512-case coverage/balance oracle and lost-slot rejection control, including older inline guards. This fixes a contracts-link failure; runtime code and numerical corpora are unchanged.

- Keep CPU source-owner checks and extended interpreter cases in their own test domains. They no longer inherit the direct Vulkan oracle's temporary-file dependency or its fixed 42,512-case bitmap. Preserve their complete original corpora, exact comparisons and fault controls; production renderer code is unchanged.

- Spread the complete 42,512-case software Vulkan vertex oracle across its existing sixteen batch budgets, retaining the 300-second shared deadline and four-worker cap. Verify exact per-worker case bitmaps and all 69,379,584 scalar comparisons; require ownership, manifest and child-retirement fault controls. The numerical case bodies and rendering operations are unchanged.

- Sample each shader compiler input/target fifty times in the positive CI comparison instead of five. Keep the same corpus, ABBA order, 5% slowdown/noise limits and 180-second process watchdog; retain the separately injected slow-compiler rejection control. This addresses short-sample noise, not renderer performance or cold-play qualification.

- Run the existing 1,308-case ready-fragment regression corpus across at most four independent contexts under its original shared 300-second deadline. Keep every exact comparison, the analytic oracle and all ten deliberate shader faults. Require CPU-only manifest and child-retirement controls; this backports scheduling to the older corpus without importing later fragment features or reducing coverage.

- In separable-shader mode, skip the legacy linked-program cache loader and leave its reload list intact. This mode consumes stage binaries instead; reading linked programs only creates unused cache I/O and storage. Disabled caching no longer starts the reader thread. Stage-cache loading, shader seeds and legacy-mode reload/writeback remain supported; this is not complete shader-stutter recovery.

- Reuse up to eight native GL occlusion-query names in each existing pooled report instead of recreating them every interval. Keep FIFO results, CLEAR, snapshot draining and teardown ownership; overflow queries and pool-exhaustion fallbacks still release their names. This reduces query creation/deletion work, not shader compilation, and does not establish a frame-time improvement or cold-play recovery.

- Use case-local returns in the experimental prepared fragment register writers. Preserve every constant-index destination and component write, ordinary shader text, keys and ownership. Native and software-GPU correctness and lifetime checks pass under the existing deadlines; hardware latency remains unqualified and prepared rendering stays disabled by default.

- Repair the barycentric-overflow fixture after adding opt-in prepared fragment depth. Extract the ordinary perspective-weight arithmetic without the prepared path's uniform guard; retain all 4,096 overflow, degenerate and linear/perspective GPU cases and the original-path byte comparison.

- Retain the prepared-renderer work on libretro behind the disabled-by-default XEMU_EXPERIMENTAL_READY_VSH build flag. Normal builds retain the existing renderer. Experimental cold-play recovery remains unqualified, with incomplete coverage, software-GPU timeout and measured performance gaps still open. The numerically failing fixed-function prototype and uncommitted balanced-write experiment are excluded.

- Shader CI runs the new complete-tuple ownership contract for every pushed revision containing that implementation. Earlier revisions keep their existing interpreter tests instead of failing because a later fixture did not exist yet. Missing tuple fixtures in applicable revisions still fail, and the tuple job is required by the final gate. Manual replay accepts a pinned base SHA and retains the same per-commit matrix, corpora and limits.

- Experimental GL pipeline readiness: validate eighteen native VS/GS/FS combinations before guest execution, borrowing slots from the existing binding pool and retaining them through the existing pipeline-owner index. Partial failures return all slots. Existing uncovered states still create pipelines during gameplay; this is not complete coverage or qualified stutter recovery.

- Experimental fragment execution probes use constant-index register-bank accesses and exact single-product/final-combiner paths with a full-interpreter fallback. The initial generic implementation regresses actual guest-Present throughput despite lower callback times. Product-path throughput improves in the rejection probe but remains below its matched parent; literal register operands restore the measured guest-Present count and reduce matched GPU execution cost. A modest throughput/tail gap, first-use startup spike and full cold/warm qualification remain open. Legacy shader text stays byte-identical; prepared source-owner release is checked separately.

- Experimental GL fragment integration (unqualified): reserve two existing module slots for linked generic fragments, borrow typed texture aliases, and retain uniform/alias ownership through cache eviction and texture name reuse. Only the experimental GL renderer captures helper-preserving keys after both stages become ready; default builds and Vulkan capture stay unchanged. Native complete-pipeline readiness and cold gameplay qualification remain open.

- Experimental GL fragment-source preparation: two interpolation variants carry regular 2D/3D/cube sampling, clipping and depth controls in bounded uniforms. Reject uncovered texture modes and formats before publishing controls. Legacy ordinary source remains unchanged; an explicit helper-liveness key flag lets the experimental reference and prepared source retain texture helper lanes through sampling. It is not enabled by guest-state capture or seed migration. The follow-up above integrates native owners/aliases experimentally; default builds do not select this generator and performance qualification remains pending.

- Assemble fragment GLSL directly in its declaration buffer and transfer that owner to the caller, avoiding a separate final MString/GString and whole-prefix copy. Shader source stays byte-identical; remaining source assembly and driver allocations are unchanged.

- Release temporary clipping-source storage after fragment generation. Each generated source previously retained one MString/GString and its buffer (up to 4,136 bytes in the ownership corpus). Use immutable normalization-function names instead of allocating formatted names for texture stages, shadow sampling and convolution. Generated GL and Vulkan shader text stays byte-identical; this fixes retained CPU allocations, not draw-time compilation or shader stutters.

- Repair the vertex-emitter regression fixture after removal of standalone Vulkan device creation; it still requires float-control publication for the frontend-owned device.

- Experimental GL geometry preparation shares quad and quad-strip native programs, reducing the prepared set from 22 to 16 without dropping states. A packed strip bit preserves the exact plane/vertex ordering and odd-strip suppression; last-vertex quad color selection remains constant. Clean startup improves over the 22-stage attempt but remains slower than the parent; the feature stays disabled and stutter recovery remains unqualified.

- Experimental GL geometry coverage: prepare the finite native stage set before guest execution, using slots from the existing module pool. Carry winding, provoking-vertex, depth and atlas-stage controls in bounded uniform updates. Preserve the specialized path on unsupported states or failed initialization. Ordinary shader keys and source output remain unchanged; fragment/full-pipeline coverage, startup and GPU-cost qualification remain open.

- Experimental GL coverage shares completed native pipeline objects across bindings with identical stage programs, avoiding repeated driver creation for different guest microcode. Existing binding nodes retain the shared owners through eviction and context teardown; no extra resource pool or payload snapshot is added. First-use and uncovered compilation remain open.


- Repair the vertex-emitter regression fixture after removal of standalone Vulkan device creation; it still requires float-control publication for the frontend-owned device.

- Experimental programmable vertex coverage: add uniform-controlled interpreter builders and opt-in native GL stages with bounded code upload ownership. Ordinary cache keys and formats remain unchanged. Failed or incomplete startup stages retain the existing exact path after releasing partial owners. Complete pipeline, fragment/geometry, unsupported vertex-format coverage and performance qualification remain open; this path is not enabled in release builds.

- Repair index/constant-upload, reset and GL surface tests after trace removal: assert guest values, bounds, memory reads and ownership rather than diagnostic callbacks, and extract functions without trace anchors. Remove orphaned register-log wrappers, Kelvin method-name metadata, DSP trace buffers/helpers, unused debugger code and MMIO trace helpers. Keep the DSP instruction-length decoder and existing savestate padding.

- Remove Volk and standalone Vulkan device setup. Resolve renderer entry points through the negotiated libretro frontend instance and device, using its queue family for command pools. GPU regression probes retain a test-only native loader; the core opens no Vulkan loader library.

- Collect core build artifacts without the deleted local .info file, fixing packaging failures across Windows, Linux, Android and macOS CI jobs.

- Use libretro-common rthreads directly for worker lifecycle and host-thread identity. Remove QEMU native thread handles, Windows per-thread join bookkeeping and the unused vCPU signal/semaphore wake path. Drop the unused abstract Windows stdin backend, whose concrete stdio subclass was already excluded. Keep owner-local cleanup callbacks, stop/join ordering and lock-free data queues. Shared GPU/BQL mutexes remain required; this is not a claim that the whole emulator is lock-free.

- Call libretro-common XXH3 and UTF-8 file opening directly, removing the redundant QEMU hash implementation and file-opening wrappers. Hash seeds and cache identities are unchanged; this is consolidation, not a measured gameplay speedup.

- Run the complete DSP regression corpus independently on native x86_64 and ARM64 runners. Give each Make target its own ten-minute watchdog, and divide the large instruction oracle into four suites without changing its checks or default full-run behavior. This removes the shared ten-minute build-and-test bottleneck and duplicate DSP runs inside core-build jobs; DSP emulation is unchanged.

- Fix the shader CI ownership check's unnecessary Vulkan loader dependency. Distribute the complete software-GPU corpus across utility, vertex and eight fragment jobs. Split each original fragment batch across up to four existing worker slots under one shared 300-second watchdog, then run the original C coverage assertions on the combined results. Balance the vertex batch workers with disjoint interleaved case indices. Preserve all 42,512 vertex and 82,704 fragment cases and add checks for lost coverage, child failure, cleanup and deadline renewal. Accept both Unix and Windows child-log line endings. This repairs validation infrastructure; gameplay compilation stutters remain open.

- Release temporary vertex-shader uniform declarations after their text reaches the returned source. This removes a CPU memory leak during shader generation; generated shader text and rendering behavior are unchanged. Shader generation still allocates, and gameplay compilation stutters remain open.

- Keep the GL binding-pump regression test linked to the pipeline retirement uniform helper, so it continues testing eviction, load cancellation and exact-stage readiness with the current implementation. No runtime change.

- OpenGL cache saves publish complete temporary files without truncating entries that loaders may still have mapped. Failed replacement preserves the previous entry. The two disk-writer slots reuse bounded path storage, removing formatted path allocations per save; stream internals, platform conversions and binary slab growth remain allocation work.

- Prepare the finite OpenGL texture-touch utility program and VAO at renderer startup, so flip maintenance only uses ready objects. Reuse two aligned disk-writer job records from startup storage after consumer release instead of allocating/freeing metadata for each save. Preserve binary ownership, bounded optional-save deferral and teardown. Shader binary slab growth and remaining shader/PSO misses can still allocate or compile; no global cold-play recovery is claimed.
- Invalidate GL program uniform memos again when a shader binding releases its pipeline. Retained pipelines can repopulate a stage's memo after module eviction; clear that state before its final GL detach permits name reuse, preserving unrelated live-program entries. No driver query, compilation wait or allocation is added.

- Release separable OpenGL stage programs when their module-cache entries are evicted, instead of losing the native handles. Existing pipeline references retain each stage until their final use; drop its uniform memo entry before the GL name can be recycled. This fixes an object-lifetime leak, with no shader-stutter recovery claim.

- Let macOS build dependency downloads fall back to official MacPorts HTTPS mirrors when the primary index is unavailable. Preserve exact archive versions and existing pinned-key/signature verification, publish only completed downloads, and request only libepoxy plus its declared dependencies for the static core. No runtime downloads or renderer changes.

- Clear the Windows standalone GL share root when its owning context is destroyed, so later contexts do not try to share with freed memory. Native GL dispatch tests now require three full destroy/recreate cycles.

- Refresh the used libretro-common subset from RetroArch c7a5f6e, retaining clockless waits and bounded queue/borrowed-buffer extensions. Frontend-backed disc reads use VFS v6 positional I/O when available, avoiding cursor seeks without staging buffers; older frontends and unsupported handles retain seek/read. Native disc I/O is unchanged. Shader/PSO cold-play recovery remains unqualified; no gameplay speedup is claimed.

- Pair RCU list traversal with release publication when unlinking a node and exposing its successor. Keep initialized callback fields ordered on weakly ordered hosts while preserving deferred reclamation and nonblocking unlink.

- Restore overlay and RGB655 fixtures after utility shaders and VRAM eligibility moved to shared production helpers. Make reader-first handoff stress deterministic and run independent numerical-test owners within their existing shared deadlines. Retain all cases, pixel/value comparisons, sanitizers, synchronization validation and failure controls; numerical pipeline-cache reuse does not affect sequential, uncached timing probes.

- Restore I/O-recompilation CI after the invalidation API gained a deferred-flush parameter and JIT permission transitions. Check immediate invalidation, write ownership and return to execute mode, including duplicate and one-shot invalidations; reject omitted transitions. No runtime changes.

- Fix Vulkan register-combiner dot-product rounding: apply output mapping to the scalar result before expanding to RGB, including sums of two dot products. Prevent low-bit color differences from the GLSL reference in aliased/multistage combiners without new allocations, intermediate copies or ownership changes. Add scalar-type/owner checks and a 2,048-case Vulkan regression fixture; pipeline readiness and cold-play recovery remain separate.

- Keep x87 precision CI linked to the production exception-status helper: extract the new SoftFloat flag merger with its callers instead of omitting that dependency. Existing precision, rounding and status checks remain intact; no runtime changes.

- Repair secondary jump-cache CI after invalidation gained a deferred-flush parameter: explicitly select immediate invalidation in the existing single-block tests. Keep the cache identity, page-remap and publication checks; no runtime changes.

- Restore compatibility CI after the NVNet RX run-state gate: model VM running state in the isolated harness and test direct flush/timer callbacks while stopped or disconnected. Keep descriptor and timer checks rather than bypassing the production guards. No runtime changes.

- Shader CI checks four-stage texture composition across 31,104 mode/filter/key/point-sprite states and validates 62,208 reference/native modules. Add a 1,296-case Vulkan value suite with all four results contributing and a deliberate lost-stage rejection control. Reuse final module owners without intermediate word copies; no runtime changes or stutter-recovery claim.

- Fragment CI checks static combiner source and output register encodings against the production GLSL compiler: 17,024 states, 15,232 matching pairs and 30,464 validated modules. Keep correct fallback for reference failures, validate borrowed final words without intermediate files, and reject lost native coverage or corrupt modules. Test-only coverage; no runtime or stutter-recovery claim.

- Fragment-family CI crosses convolution, color-key and point-sprite profiles with the existing texture/shadow shape matrix: 67,008 reference/native pairs and 134,016 validated modules. Validate final owned words synchronously in-process instead of creating a module file and validator process for each case. Keep the original base cases and CLI validation path; CI requires the expanded mode. No runtime changes or GPU-performance claim.

- Vulkan fragment translation computes uniform routing once per compile and borrows the 28-byte stack table through count, write and layout emission. Remove repeated prefix/profile scans at each uniform read without changing generated shader bytes, layouts, cache keys or allocation counts. Compiler work reduction does not establish frame-time or PSO-readiness improvement.

- Shader CI checks the actual bundled Vulkan seed dictionary for direct-stage eligibility after migration, including all current 9,334 state entries. Fail obsolete key migrations, stale record layouts, missing coverage and malformed streams before they can silently weaken prewarming. Map compressed input and decode directly into one bounded final owner per game; no runtime code changes.

- OpenGL and Vulkan migrate old convolution tags when loading shader seeds, so prewarming targets the current projected-convolution shader keys. Update only already-owned seed metadata before hashing or queue publication, without new allocations, file scans, retained pointers or draw-path work. Keep current shader/cache keys and unknown tags unchanged; cold-play recovery remains unqualified.

- Vulkan vertex layouts borrow immutable core-owned uniform names instead of scanning and copying them into every layout. Keep layout records independently owned, preserve shader bytes and allocation counts, and reduce allocated metadata bytes. Module-held layouts retain valid names through their last consumer; frame-time improvement remains unmeasured.

- Vulkan vertex translation omits unreferenced signed-integer declarations using a stack-owned count/write usage mask. Preserve instruction IDs, arithmetic, layouts and allocation counts while shrinking generated modules; frame-time improvement remains unmeasured.

- Vulkan vertex translation reuses an immutable constant-row SSA value for repeated reads in the same basic block and address-register generation. Emit fewer buffer accesses and words without changing shader arithmetic, uniform layouts, cache compatibility or allocation counts. The cache holds only 16 bytes of compiler IDs; frame-time improvement remains unmeasured.

- PTIMER conversions and alarm scheduling tolerate unconfigured numerator, denominator or GPU clock values without dividing by zero or scheduling a non-advancing clock. Keep configured-clock rounding and interrupt-enable behavior.

- Loading icount timer subsections tolerates absent local warp/adjust timers without aborting, and preserves a fixed clock shift when an incoming snapshot carries adaptive timing state. Keep existing timer bytes and runtime time publication.

- Vulkan prepares used S3TC compute pipelines on its existing graphics worker when available. First-use and queue-pressure uploads decode directly into bounded final staging ranges, reusing auxiliary submissions without growing the ring; ready GPU decode can replace partial CPU work. Preserve shared-layout ownership through cancellation and teardown. Configurations without that worker retain their existing synchronous GPU path; cold-play recovery remains unqualified.

- Savestate saving dispatches plain integer arrays directly to endian writers in frontend-owned storage, with no array staging allocation. Preserve the existing stream and compressed field descriptions; save-time improvement remains unmeasured.

- Savestate loading reads plain integer arrays directly into their final storage and converts byte order in place, avoiding per-element dispatch without changing the save format or custom field handling. Load-time improvement remains unmeasured.

- Unsupported NV_USER channel, PIO and register accesses no longer abort the emulator. Read zero or ignore writes without kicking PFIFO; retain valid DMA register access and GPU-poll detection.

- Flat 32-bit x87 memory operands retain their instruction-owned address for the deferred data pointer, removing intermediate address copies while preserving segmented and 16-bit addressing paths. Gameplay performance remains unmeasured.

- Chardev frontends returned to the main loop replace their old event context before rebuilding read watches, avoiding watches attached to a retiring context.

- Network RX queue recovery avoids descriptor DMA while the VM is stopped or the NIC is disconnected, without letting backend transmit backpressure block incoming packets.

- Hard-FPU FRNDINT, packed-BCD stores and FSCALE helpers publish their existing SoftFloat exceptions to guest x87 status. Preserve rounded values, BCD bytes, scale results and sticky exceptions; complete BCD stores before publishing status.

- Hard-FPU integer-conversion helpers publish invalid and inexact exceptions to the guest x87 status and preserve sticky flags. Keep the existing SoftFloat rounding and integer-indefinite results for 16/32/64-bit rounded and truncating conversions.

- x86-64 hard-FPU comparison helpers use integer ordering for normal values and signed zero, and the correct ordered/quiet SoftFloat fallback for exceptional inputs. Merge comparison exception flags into the guest x87 status, including invalid for ordered quiet-NaN comparisons, while preserving host FP control state. Gameplay performance remains unmeasured.

- Vulkan uses immutable SPIR-V words for its six fixed PVIDEO, GPU-property and S3TC utility programs, removing their GLSL compilation and temporary word allocations. Preserve exact reference words, existing pipeline creation and retirement, and synchronous borrowed word lifetimes. Make reference compiler member-ID allocation order explicit so ARM64 and x86 produce the same words.

- After-access CPU watchpoints during interrupt or exception frame construction let delivery complete before requesting a debugger stop. Preserve acknowledged interrupts instead of retrying them as translated instructions; normal instruction watchpoints and stop-before behavior stay intact.

- Vulkan packs index uploads as 16-bit values for native points, lines and triangles when every index is below 65535. Keep emulated topologies and larger indices on the 32-bit path, and pad uploads to preserve alignment. Gameplay performance remains unmeasured.

- GPU reset clears interrupt enables and PGRAPH pending interrupts, then lowers the IRQ line. Prevent stale interrupt state from carrying into the next boot, including when a later vblank arrives before the guest configures interrupts.

- DSP accesses to unmapped Y memory read zero and ignore writes instead of asserting. Preserve mapped Y RAM and peripheral-bus behavior for both interpreter and JIT execution.

- Vulkan directly translates A0-relative vertex constant reads with selector offsets 192 through 255, matching the reference path when the effective address is valid. Keep non-relative out-of-range reads on fallback, without adding allocations or copies.

- Vertex-shader constant uploads compare and update complete rows together, preserving partial-word uploads, dirty flags and command consumption. Gameplay performance remains unmeasured.
- Vulkan directly translates vertex programs whose output mux selects a NOP pipe even when unused output fields describe an invalid register or constant destination. Keep live output validation and temporary/address-register writes unchanged.

- Vulkan now directly translates vertex instructions whose invalid operand bounds are irrelevant because their writes are masked, including discarded paired MAC results. Address-register writes and live-operand fallback checks remain intact.

- CPU writes retain dirty tracking on TLB entries that share a virtual address but map to different physical pages. Preserve first-write trapping for page-table updates, saved-memory tracking and code invalidation across MMU modes.

- USB OHCI publishes completion queues and frame numbers before raising frame interrupts, and preserves guest-cleared queue heads on frames with no new completions. Prevent a DMA interleaving from exposing an interrupt before its completion data. Game-specific qualification remains unmeasured.

- x86-64 hard-FPU quiet x87 comparisons order normal values and signed zero using integer fields. Keep SoftFloat for exceptional and unsupported encodings, preserving comparison results, sticky flags and host control state. Gameplay performance remains unmeasured.
- Vulkan emits programmable vertex shaders directly when an unused C operand carries irrelevant register/constant bounds. Preserve the reference decoder mux check and all bounds on consumed operands, without copying keys or changing module owners.

- Software-FPU x87 conditional moves select the exact 80-bit register image with integer operations instead of branching around a helper call. Preserve NaN payloads, extended exponents, flags and tags, while retaining the cached hard-FPU path. Gameplay performance remains unmeasured.

- Apple Silicon CPU JIT opens write access when watchpoints or I/O recompilation invalidate a single translated block, then restores execute mode before returning. Protect both block metadata and jump patches in the JIT allocation. Physical Mac qualification remains unmeasured.

- Streaming APU voices wait silently for SSL entries with no published samples instead of aborting. Retry the entry without advancing source position or reporting completion, and preserve valid samples stored at RAM address zero.

- Shader regression checks now compare native fragment eligibility with the production GLSL compiler across 17 texture families and 3,360 shape/format states. Reject silent fallback for supported families and unexpected acceptance of reference errors, without GPU or private game fixtures.

- Vulkan allocates shader source and immutable layout headers together, removing one allocation/free pair for each layout-bearing source. Words still retire independently; module-held layouts retain the bounded source-header storage until their last reference, without payload copies.

- MMX MOVD writes its zero-extended value with one full-width store, avoiding the previous zero store followed by a low-half write. Keep SSE/AVX clearing behavior and guest memory loads unchanged. Gameplay performance remains unmeasured.

- CPU translation enters MMX with inline state stores once per uninterrupted MMX sequence in a block. Publish pending x87 state first and re-enter after x87 instructions, EMMS/FEMMS or state restoration; preserve decode rollback and memory-fault ordering. Correct FXRSTOR/XRSTOR's declared effects on the cached x87 TOP value. Gameplay performance remains unmeasured.

- MMX unpack and signed high-word multiply instructions use inline integer translation operations instead of arithmetic helpers. Preserve register aliases, memory operands and SSE/VEX dispatch. Gameplay performance remains unmeasured.

- Vulkan avoids GLSL fallback for packed projective samplers with ignored dimension/cube metadata and for non-rectangle 3D constant shadow results. Reuse existing texture views and final module owners without extra copies or allocations.

- ARM64 CPU translation emits fresh block jumps directly in their reset form, avoiding redundant jump patches and per-slot instruction-cache flushes. Recycled blocks retain normal resets. Gameplay performance remains unmeasured.

- Vulkan directly emits projective shadow shaders whose dimension/cube metadata is ignored by the reference sampler. Keep the existing 2D views, allocation counts and borrowed input lifetimes.

- CPU translation drops stale block-chain pointers when generating a block flushes the code cache, preventing jump patches into reused code. Regression coverage forces cache resets and block-address reuse.

- CPU translation on x86-64 counts guest memory accesses as they are emitted, avoiding the TLB planner's preliminary counting pass. Preserve memo hints and translation-retry resets, with differential regression coverage. Gameplay performance remains unmeasured.

- Vulkan keeps float bump, dependent and cube texture lookups on the direct SPIR-V path when packed-format metadata is ignored by the reference shader. Reuse the existing views and module owners without extra copies or allocations.

- CPU code-page writes clear the jump cache once per page invalidation instead of once per removed position-independent block. Preserve precise self-modifying-code restarts, immediate single-block invalidation and CPU Boost behavior. Gameplay performance remains unmeasured.

- Vulkan handles three-dot coordinate lookups from integer textures directly as SPIR-V. Preserve numeric unsigned colors, border/rectangle handling and ignored shadow metadata using existing views and final owners, without texel copies or new GPU resources.

- CPU translation on x86-64: reuse checked TLB translations for nearby loads and stores within straight-line code. Recheck store permissions and dirty tracking in every mode, invalidate across helpers and block boundaries, and preserve the frontend instruction budget and both host calling conventions. Regression coverage includes constant and memory-backed helper arguments. Gameplay performance remains unmeasured.

- Vulkan starts its two fixed scanout programs from immutable SPIR-V instead of parsing GLSL. Preserve both negotiated SPIR-V versions and the 128-byte push layout, borrow static words and names, and omit unused host gamma reflection storage without changing upload or retirement ownership.

- DSP startup initializes its 40 KiB RAM power-on pattern directly, avoiding a redundant zero-initialization request. Complete-state regression coverage checks both DSP roles and C/JIT backends.

- CPU translation: track active temporary state during liveness analysis, combine reachability and temporary-lifetime discovery, and initialize/copy-propagate optimizer operands in one pass. Preserve explicit context owners and generated liveness decisions; synthetic differential checks cover the prior passes. Gameplay performance remains unmeasured.

- CPU translation: finish temporary-heavy blocks before the next instruction is likely to exhaust translation storage, reducing discarded translations and retries. Unusually large instructions retain the existing overflow retry. Performance and cold/warm gameplay qualification remain pending.

- Regression checks: restore the historical Vulkan binding/hash fixture after pending-worker retries were added, keeping unexpected retries fatal and real retry coverage separate; update flip-retirement checks for the seed service's renderer argument. Run the TCG allocator/headroom checks in build CI.

- Vulkan emits UI rectangle geometry directly as SPIR-V, preserving fractional pixel bounds, winding and quad-strip behavior without intermediate shader text or geometry copies.

- Keep shaders on the direct Vulkan SPIR-V path when they carry unused signed-mip metadata or format flags on samplerless stages. Preserve the original key and emitted program/layout, without new allocations, copies or retained lends; live format and invalid-shape checks remain in place.

- DSP DMA: read each seven-word descriptor through one backend operation, with a stable snapshot before payload writes. Preserve ordered reads across memory aliases and callback-only backends, strict program-memory checks, and program-write invalidation; add boundary, overlap and linked-node regressions.

- Read unsigned integer color textures directly as Vulkan SPIR-V, including projected/rectangle reads and nine-tap convolution. Convert numeric texels to floats before filtering without shadow-depth decoding, reuse existing unsigned views and preserve alpha/key processing. Keep two final allocations without texel copies or retained lends; unsupported shapes retain the compiler.

- Reconstruct signed G8B8 textures directly as Vulkan SPIR-V, including point/gather filtering, mixed min/mag decisions, mip interpolation and per-axis wrap/mirror/edge addressing with lower-LOD fields. Preserve dependent bump/luminance reads before late signed-channel remapping. Reuse existing views, sign helpers and two final allocations without texel copies or retained lends; unsupported shapes retain the compiler.

- Decode and filter F16 depth textures directly in Vulkan SPIR-V. Preserve encoded-RAM versus normalized-surface handling, min/mag LOD selection, gather ordering, rectangle projection and depth comparisons. Reuse existing texture-scale uniforms and image owners with two final allocations and no texel copies or retained lends; unsupported formats retain the compiler.

- Translate UI rectangle sampling clamps directly to Vulkan SPIR-V. Borrow the existing geometry marker and UV bounds, preserve the non-rectangle depth path and first projected stage, and retain two final allocations without geometry copies or new resources. Unsupported recipes still use the compiler.

- Translate sampled fixed-depth comparisons and packed X8Y24 projective reads directly to Vulkan SPIR-V. Reuse existing float/unsigned texture views and descriptors, preserve depth markers, raw-Q projection, normalization/scale rounding and alpha/key order, and keep two final allocations without texel copies or retained lends. F16 decoding and unsupported formats retain the compiler.

- Emit constant NEVER/ALWAYS depth-texture comparison results directly as Vulkan SPIR-V. Preserve alpha kill, color keys and dependent reads while omitting unused sampler interfaces, texture coordinates, queries and texture/border uniforms. Reuse existing resource owners and two final allocations; general depth comparisons retain the compiler.

- Translate dot-product texture chains, 2D/volume/cube lookups, reflection and depth replacement directly to Vulkan SPIR-V. Share sign/mapping helpers, read existing varying and texture results, and defer depth clipping until replacement. Preserve sampler/uniform owners and two final allocations; unsupported recipes retain the compiler and first-use PSO readiness remains open.

- Emit dependent AR/GB texture reads, bump environment maps and bump luminance directly as Vulkan SPIR-V. Read processed predecessor results, reuse existing padded matrix columns and texture resources, and retain alpha/key ordering. Keep two final allocations and prior modules byte-identical, without intermediate GLSL, texture copies or retained lends; unsupported recipes retain the compiler.

- Emit projected 3D and cube texture stages directly as Vulkan SPIR-V with per-unit 2D/3D/cube sampler types. Share cube-coordinate helpers, preserve projective instructions, face/tie rules and existing border/key/alpha behavior, and reuse current image views, samplers and retirement. Keep two final allocations and prior module words/layouts unchanged; no texture copies, new bindings or retained lends.

- Translate 2D border adjustment, masked color keys and the existing Gaussian/quincunx convolution path directly to Vulkan SPIR-V with static or live combiners. Keep alpha kill before color-key changes and convolution offsets after projection, using a counted nine-tap loop. Reuse existing samplers, texture views and uniform uploads; append only consumed border/key fields, retain two final allocations and preserve earlier modules byte-for-byte.

- Emit live register-combiner shaders directly as Vulkan SPIR-V for the supported texture families. Preserve one counted stage loop, all sixteen register slots, mapping tables, lazy mux conversion, aliased writes and live final-stage controls. Reuse existing uniform uploads and shader-local storage; keep two final allocations and borrow the immutable recipe without GLSL or payload snapshots. Previously supported modules remain byte-identical; other texture families retain the compiler.

- Emit projected 2D, rectangle, passthrough and clip-plane texture stages directly as Vulkan SPIR-V with static register combiners, including point sprites and static/live alpha kill. Reuse the existing per-unit samplers and image views; append only consumed texture uniforms to the same final metadata owner. Preserve untextured modules byte-for-byte, two final allocations and existing resource retirement. Other texture families and dynamic combiners retain GLSL fallback.

- Translate static untextured register-combiner fragment shaders directly to Vulkan SPIR-V, including window clips, perspective/depth reconstruction, two-sided colors and alpha testing. Preserve reference arithmetic and early exits; emit into final words/layout owners with two allocations and no intermediate GLSL, payload clone or retained lend. Textured and dynamic combiners retain the existing compiler. This removes translation work; first-use PSO stalls remain open.

- Emit the live CSV0_C fixed-function path directly as Vulkan SPIR-V, including lighting enable, material colors, normalization, viewer and specular controls. Reuse the counted light loop and existing uniforms, with final owners and allocation counts unchanged. Preserve shared-position lifetime across lighting-off, point and fog paths; no geometry/key copies or new bindings.

- Emit dynamic fixed-function light modes directly as Vulkan SPIR-V through one counted shader loop. Preserve directional/local/spot selection, range and cone guards, material colors and live back-light control using existing uniforms and final allocation owners. No payload copies, new bindings or retained lends; dynamic CSV0_C still uses the GLSL path.

- Extend direct Vulkan SPIR-V emission to static local and spot lighting, including inclusive distance ranges, polynomial attenuation, cooked-cone falloff and front/back specular. Reuse existing uniform groups and final allocation owners without new copies or retained lends. Dynamic lighting and live material-source selection retain the GLSL path.

- Emit fixed-function material shading and all eight static directional-light slots directly as Vulkan SPIR-V. Preserve front/back material sources, viewer-dependent half vectors, coefficient specular guards and separate/combined colors. Share the transformed normal with texgen and append only consumed existing uniform groups, without new allocations, payload clones, bindings or retained pointers. Preserve prior modules/layouts; local, spot and dynamic lights retain GLSL fallback pending native support.

- Emit unlit dynamic fixed-function fog directly as Vulkan SPIR-V, sharing one live control read and model-view result with existing texgen/point work. Pin four quadratic products to reference order after physical-GPU tests isolated a reassociation difference, recovering the six previously excluded static transformed-distance quadratic combinations. Write annotations directly through the count/write passes, without module patch buffers, new allocations or retained lends; prior accepted modules/layouts stay byte-identical.

- Emit unlit dynamic fixed-function texgen directly as Vulkan SPIR-V. Read live coordinate modes and matrix enables from existing uniforms; share normal/viewer/reflection work, retain lazy coordinate/matrix selection and zero unsupported dynamic R/Q components as the reference does. Reuse final owners without new allocations, geometry/matrix snapshots or payload clones. Ignore unused static fields, preserve prior words/layouts and retain GLSL for unsupported lighting/fog states.

- Emit all six unlit fixed-function skinning modes directly as Vulkan SPIR-V. Share scalar weights between position and normal transforms, preserve generated-final-weight and accumulation order, and read bone matrices from existing constants without geometry/matrix snapshots or new allocations. Keep skinned fog/texgen positions separate from the original-position point distance. Preserve prior words/layouts, reject invalid modes allocation-free, and extend GPU coverage with basis, fractional, negative and exceptional weights.

- Emit unlit fixed-function Vulkan point attenuation directly as SPIR-V using the existing pointParams array. Preserve homogeneous model-view distance, polynomial order, explicit square root/division, size caps and one pointScale application; share model-view work with fog/texgen. Append only affected final layouts without adding allocations, CPU matrix snapshots, copies or retained pointers. Preserve all earlier module words/layouts and existing unsupported-state fallbacks.

- Translate static unlit Vulkan sphere-map S/T and reflection-map S/T/R texgen directly to SPIR-V. Honor the live viewer bit through the existing texgenMode uniform, share the eye/normal/reflection and sphere scale across coordinates, and preserve the reference viewer branch after physical-GPU tests rejected eager selection. Extend only affected final layouts; add no allocations, payload clones, retained pointers or CPU matrix snapshots. Prior modules remain byte-identical and unsupported states retain GLSL fallback.

- Extend direct Vulkan unlit fixed-function translation to static normal-map S/T/R texgen, mixed with passthrough and linear coordinates. Share one inverse-model-view normal transform and optional normalization across stages, using existing inputs/constants without new allocations, matrix snapshots or retained pointers. Keep normal-map Q, sphere/reflection, dynamic texgen and known fog exceptions on GLSL; prior direct modules remain byte-identical.

- Extend direct Vulkan unlit fixed-function translation to mixed disabled, eye-linear and object-linear texgen coordinates, including projective Q and post-generation texture matrices. Read planes from existing constants and share one model-view result with fog/other eye-linear coordinates; add no matrix snapshots, layouts or allocations. Keep nonlinear/dynamic texgen and the six known quadratic-fog exceptions on GLSL. Prior direct modules remain byte-identical.

- Extend direct Vulkan unlit fixed-function translation to 24 static fog-curve/distance-source combinations using existing constants and uniforms. Cover specular alpha and fog-coordinate inputs for all six curves, plus radial/planar/absolute-planar distances for linear and exponential curves. Keep six transformed-distance quadratic combinations on GLSL after physical-GPU tests caught one-ULP differences. Preserve allocation counts, layouts, borrowed-key lifetimes and prior direct module words.

- Translate unlit, unskinned fixed-function Vulkan vertex shaders directly to SPIR-V when fog and texgen are disabled, including static texture matrices. Preserve composite transforms, viewport rounding, colors and point-register behavior using the existing constant uniforms. Require supported FP32 preservation, borrow the immutable recipe through final-buffer emission and retain GLSL fallback for other fixed-function states. No matrix snapshots, new allocations or file I/O; existing direct programmable modules remain byte-identical.

- Extend direct Vulkan vertex translation to programmed point sizes on devices supporting FP32 signed-zero/Infinity/NaN preservation. Query support once during device setup and emit the required float-control mode, preventing exceptional RSQ/LOG results from being lost during point scaling. Reuse final buffers and native owners; unsupported devices keep GLSL fallback. Include the target property in worker memo identity and add capability, exceptional-value and lifecycle coverage.

- Extend direct Vulkan vertex translation to all six valid static fog modes, preserving absolute-mode and exceptional-distance behavior without a runtime mode switch. Reuse existing uniform/layout owners and final-buffer emission; previously supported direct modules remain byte-identical. Invalid fog modes and programmed point sizes keep their existing fallback.

- Translate supported Vulkan programmable vertex shaders directly from NV2A microcode to SPIR-V, bypassing GLSL text and compiler intermediates. Borrow the existing immutable module key through two emission passes and transfer final words/layout owners without cloning. Fixed-function, programmed-point-size and other unsupported states retain the established compiler. Add CPU ownership/unsupported-state tests and software/physical Vulkan output comparisons; this reduces translation work, while first-use driver PSO stalls remain open.

- Reuse Vulkan fragment libraries across vertex uniform-attribute counts by giving graphics pipelines one compatible layout. Devices already supporting the full 256-byte vertex range use it for layout compatibility; other devices keep their UBO path. Actual push uploads and emitted shaders are unchanged. Reduce boot layout creation from up to eighteen objects to two, with existing renderer-owned lifetimes and no new buffers or payload copies.

- Reuse exact Vulkan libraries and full pipelines that the worker has already finished when a draw misses the cache, instead of creating a duplicate before normal queue draining. Transfer only the published handle into its existing native cache owner; retain module references until ordered draining. No new queue, payload snapshot, wait or allocation call. Unfinished and unknown states retain their correct creation path; first-use stutter recovery remains open.

- Avoid cloning the complete OpenGL shader state when looking up or queuing a dynamic fallback. Canonicalize only the unpublished capture's pixel-shader metadata, restoring every byte before handing off an exact recipe. Keep vertex microcode and geometry in the original capture, with no new allocation or retained lend. Add exact/canonical queue-key and padding-restoration regression controls.

- Reuse an already-initialized exact-key OpenGL dynamic cover when specialized stages are adopted but their pipeline has not been built yet. Leave exact pipeline setup to the existing between-frame service without queuing another state snapshot. Probe using a reversible 264-byte PSH-only stack projection; vertex microcode and geometry remain borrowed. Retire completed scheduling markers without releasing independent worker owners. Add native-hash/LRU, projection-restoration, collision, readiness and marker-lifetime regression controls.

- Include queued OpenGL dynamic fallback recipes in the existing between-frame readiness service while the correct exact shader continues drawing. Reuse the same native cache-entry lend and one-recipe budget; completed fallback stages can become a usable pipeline before another draw needs them. Preserve synchronous uncovered-state correctness and all eviction/load/generation guards. Add dynamic-recipe tracking and lifetime cases without allocating another queue or retaining a shader-state copy.

- Prepare OpenGL specializations from fully ready resident stages between frames while a correct dynamic fallback remains active. Borrow the existing exact shader-cache entry, cancel on eviction/load or changed generation/geometry inputs, restore the live pipeline after preparation and wake the next shader selection without requiring another guest register write. No added heap allocation or retained shader payload snapshot; existing GL pipeline-object creation moves off the draw path for covered recipes. Unknown synchronous misses and mid-game host-resource creation remain open optimization work.

- Make allocation-free gameplay an explicit development target, covering background shader/cache work as well as the draw path. Require separate allocation/resource counts, bounded ownership for necessary exceptions and regression coverage alongside shader/PSO and latency checks. This documents the target; it does not claim the current core meets it.

- OpenGL shader preparation now reuses an exact fully ready resident stage when a worker result arrives after demand has already built it, instead of submitting a duplicate driver compile/link. Preserve dynamic-family adoption and seed notifications without waiting on unfinished modules. Borrow completed job keys through their final consumer, copying only once into the asynchronous slot when a new link is necessary. Add collision, incomplete-link, seed/gate and job-lifetime regression controls.

- Remove OpenGL's duplicate dirty-register reset after selecting a shader. Keep the existing reset and shader-register snapshot before host program binding; avoid clearing the same 256-byte map and reading the same shader registers a second time. Shader keys, cached owners and uniform updates are unchanged. Add Ninja Gaiden Black slot 0 to the OpenGL/Vulkan repeat-run protocol, with separately qualified fresh-process restoration and mapped-state ownership.

- Skip shared OpenGL/Vulkan shader-state reconstruction for specialized bindings when CONTROL_0 or CONTROL_3 writes leave shader-consumed fields unchanged. Preserve legacy dynamic-sibling wakeups and retain upscaled UI depth-enable, perspective, alpha, fog, shading and provoking-vertex dependencies; leave pipeline and uniform state updates intact. Invalidate the GL host shader view on flush/load so restoration does not depend on a later unrelated register write. Reuse the native masked-register snapshot with twelve bytes of additional host metadata, including native/upscaled transition tracking, without changing shader/PSO keys, cache schema, ownership or file I/O. Add bitwise and randomized checks against expressions extracted from all three shader-state consumers.

- While a Vulkan specialization is pending, borrow its immutable worker-owned shader identity instead of rebuilding a whole ShaderState when guest shader inputs are unchanged and its exact native binding is still resident. Track ticket and family generation, end the lend before cache promotion, and recapture after completion/reuse, guest writes, disabled optimization, generation changes, eviction or state loads. Preserve full-queue retry, native module ownership and uniform refresh. Add native dirty-input, wrapped-ring and poisoned-slot controls; make the two bit-31 masks used by that guard unsigned without changing their values.

- Prepare seeded Vulkan pipelines across render passes the renderer already owns, rather than only the surfaces left bound at a flip. Round-robin service preserves the existing four-job/32-check budget and four-pass progress capacity. Build depth/color attachment metadata from each exact queued key so preparation for an earlier scene or overlay does not borrow the current surfaces. Lend native pass owners only during selection, retain the existing immutable job/module ownership, and add scheduling, owner-relocation, pressure and attachment controls to CI.

- Reuse resident Vulkan fragment modules and the current exact vertex/geometry module owners to materialize a missing fallback binding after proving its complete PSO is ready. Prepare uniform locations in a free native shader-cache slot without compilation, cache draining or eviction of the active binding. Retain every native module before publication; own the state only in the final cache entry. Reject partial entries, collisions and changed geometry clamp inputs; cache pressure defers optional work. Add native-LRU publication, pressure and owner-eviction controls to CI.

- On Vulkan pipeline misses, keep drawing with an exact already-ready dynamic sibling when both its native shader binding and complete pipeline match the current render pass, registers and vertex layout. Queue specialization using referenced native modules and one key snapshot in the existing worker slot; full queues defer without waiting. Refresh sibling uniforms/descriptors and request shader re-selection so completion is adopted even without another guest register write. Unknown states retain the existing correct synchronous miss path. Add collision, readiness, queue-pressure, retry, eviction and completed-adoption controls to CI.

- Reuse exact resident Vulkan module owners during upload preparation instead of publishing another CPU compiler job and word-adoption request. Pin all required modules before native pipeline preparation; preserve references and one bounded snapshot in an existing request slot under pipeline backpressure. No extra upload callbacks, state snapshots, SPIR-V/geometry clones or queue capacity. Add exact resident-key, partial/null/collision and cache-eviction-before-retry controls. Add JSRF and Crazy Taxi 3 attract-mode repeat/lifecycle cases to the runtime protocol.

- Coalesce identical pending Vulkan upload-prewarm requests before copying pipeline metadata or publishing another compiler job. Require exact pre-raster keys and complete pipeline snapshots after hash filtering, so collisions and changed render-pass, raster, topology, dynamic or push-range state stay distinct. Keep keys in existing stable slots and borrow incoming pipeline metadata only for the comparison. No added storage, payload copies, retained caller pointers or queue waits. Add queued/adopted, collision, caller-poisoning and rollover controls to the existing CI ownership test.

- Prepare exact Vulkan graphics pipeline layouts once during renderer initialization and lend them to draws, clears and compiler jobs. Stop creating layouts on first use and destroying duplicates on worker adoption or PSO eviction. Retire shared owners after workers, GPU slots and cached pipelines/libraries; descriptor-layout lifetime and shader/PSO keys are unchanged. The bounded owner table is 144 bytes on 64-bit builds and prepares two layouts without attribute push constants or eighteen with them. Add all-mask range, borrowed-owner and teardown checks to CI.

- Verify exact Vulkan GPL metadata on digest matches, including direct-index lookup and queued pre-raster work, so collisions cannot reuse or discard a different library. Construct worker keys directly in existing job storage and retain only distinguishing metadata in each cache entry; dynamic vertex-input entries omit their proven-zero tail. No shader/geometry payload copy or persistent-cache format change. Add forced-collision, poisoned-lend and moving-array checks to CI.

- Identify Vulkan GPL shader modules with renderer-owned 64-bit IDs so driver handle reuse cannot select a library compiled for an older module. Pass the exact stage owners into library lookup and keep upload-time prewarming on the same identity path; guard empty vertex-input spans before copying key metadata. No extra module allocation, shader payload copy or retained module owner is added. Add forced-handle-reuse, high-bit identity, metadata-equivalence and null-span sanitizer controls to shader CI. These library keys are renderer-local; persistent shader/PSO formats and generated code are unchanged.

- Compile Vulkan upload-time vertex/geometry modules on the existing shader worker before preparing their libraries. Eight bounded requests construct keys directly in final storage and pass pointers, retain SPIR-V/module owners through adoption and pipeline backpressure, and release them after native worker quiescence. No fragment compilation or extra shader payload clone is added to the handoff. The ordinary module-cache initializer is unchanged; ready-request adoption uses a scoped initializer with no compiler fallback. Unknown draw misses and render-thread shader-module creation remain open.

- Keep proven shader compilation regressions classified as regressions when another stage or shader comparison is noisy. Report aggregate and per-stage qualification separately so a near-zero aggregate delta does not conceal the reason CI rejected a run. Add 1,296 mixed-status cases; timing budgets and unqualified results are unchanged. Runtime is unchanged.

- Let Vulkan's shader compiler worker borrow contiguous aligned input records until its last compiler read instead of copying each 2,620-byte state to the stack. Keep one bounded snapshot for wrapped or unaligned records, preserve cancellation and quiescence notification, and leave partial records unconsumed. Add real-ring ownership, producer-reuse and copy-count checks to shader CI. No shader semantics or cold-play recovery claim.

- Queue Vulkan upload-time pre-rasterization library creation on the existing bounded pipeline worker. Keep module references and create-info in the final queue slot, skip optional work when full, and retire a worker result if a draw has already published the library. Shader-module acquisition and uncovered draw misses can still be synchronous; cold-play recovery remains open.

- Use native Vulkan BGRA vertex fetch where the device supports it, sharing the unswizzled shader interface for D3D byte colors without changing vertex bytes or buffer lifetimes. Keep the existing shader swizzle on unsupported devices. Vertex layout/lifetime checks and GPU fetch values pass; no reduction in first-use PSO misses or frame-time improvement is established. Rendered-image equivalence and full lifecycle qualification remain uncompleted; the cold-play regression remains open.

- Prepare complete Vulkan PSOs from available seed recipes on the existing worker, including no-GPL devices with fully dynamic register and vertex-input state, instead of preparing only GPL halves. Publish exact job-owned keys and referenced modules through the native bounded queue; use the supplied shader state for topology and support depth-only attachments. Verify seed keys against real draw keys, backpressure, module ownership and seed-bank reuse. This is recipe-backed coverage: fresh DOA3 installs have no bundled recipes, unknown-state draw misses remain synchronous, and cold-play recovery is not established.

- Stop creating and binding Vulkan graphics pipelines for full-color and depth/stencil attachment clears. Select the compatible render pass directly and preserve framebuffer retirement, query closure, dynamic-state invalidation and the following draw; partial-channel color clears retain their existing shaded path. Add 1,572,864 production setup/transition cases with five rejection controls and GPU color/depth/stencil checks at 1x/2x/4x to shader CI. No new resources, allocations or payload copies. Partial clears and general shader/PSO misses remain unfinished; no whole-core stutter-recovery claim.

- Prepare the fixed OpenGL compressed-volume decoder during renderer texture initialization instead of compiling/linking it on the first affected upload. Native VTC and unsupported compute paths skip preparation; initialization failure keeps the exact CPU decoder without draw-side compilation retries. Preserve the static shader-source lend, renderer-owned program/buffer and existing upload data path. Add real-GPU value/state tests, compile/link-status fault checks and required draw-creation rejection controls to shader CI. Record remaining GL shader and Vulkan full-PSO/GPL/clear synchronous paths; cold-play recovery remains open.

- Strengthen shader review and evidence rules: image equivalence before key reductions, correlated hitch attribution, separate work/latency claims, fresh-process restores, generation allocations and cold/warm tail comparisons. Documentation only; runtime, CI requirements, cache defaults and existing qualification failures are unchanged.

- Make eliminating draw-path shader/pipeline compilation, creation, linking and compile waits an explicit top renderer priority in AGENTS.md. Require correct ready paths and first-use, fallback, utility, queue-pressure and lifecycle coverage on both renderers, while preserving borrowed owners and zero-copy requirements. Documentation only: runtime is unchanged, and existing cold-play and CI failures remain open.

- Acquire dirty-range update metadata only for selected consumers, replacing six unconditional bitmap lends with exactly the selected count. Keep one scoped RCU owner, the existing atomic updates and their order, zero-mask behavior, and Xen notification after owner release. Extend PVIDEO coherence tests to 28,192 mask/range/clear cases, fresh metadata generations, unused mask bits, zero lengths and Xen calls; require unselected, duplicate, wrong-consumer and owner-order controls to fail. No payload copies, allocations or retained pointers; no game-FPS or cold-play recovery claim.

- Hold one RCU read-side lend across all selected dirty-range consumer scans instead of acquiring a separate owner for each consumer. Preserve scan order, acquire publication and independent dirty bits; masks without recognized consumers still avoid RCU entirely. Add 322,560 mask, bitmap-boundary, clean-hole, empty-range and metadata-generation checks with five required rejection controls to shader/PSO CI. No new allocations, payload copies, retained pointers or invalidation-policy changes; gameplay timing remains advisory and cold-play recovery remains open.

- Query single-client guest RAM dirtiness with one direct bitmap read instead of a generic range scan, including the translated-code invalidation path. Preserve the client assertion, acquire publication and scoped RCU lend. Extend boundary and metadata-generation tests to all six individual clients with required wrong-consumer, missing-owner and inverted-result rejection controls. No allocations, payload copies, guest-time or invalidation-policy changes. Gameplay timing is advisory under the user's delivery instruction; no whole-core speedup or shader-stutter recovery is claimed.

- Check a single guest RAM page directly across dirty consumers under one RCU read-side lend, replacing repeated generic range scans. Preserve consumer order, acquire loads, short-circuit behavior and bitmap retirement; add boundary and owner tests. Actual-core metadata-query probes measured roughly 4.8-6.0x faster queries with identical results and unchanged bitmap states. Native/WSL boundary, PVIDEO, TLB and host-reuse checks passed. Delivered at the user's explicit direction independently of gameplay timing qualification; ongoing GL/Vulkan comparisons are advisory, not passes. No game-FPS or stutter-recovery claim, and no guest-time or rendering policy changes.

- Add production programmable-vertex MUL/MAD GPU regression tests: 32,768 masked-lane comparisons and 6,400 independent product goldens per device, covering signed zero, exceptional values, finite overflow and existing denormal behavior. Require deliberately missing zero corrections to fail, and run the tests in shader/PSO CI. Runtime shaders remain byte-identical; the vector-selection experiment and cold-play smoothness remain unqualified.

- Require every exact vertex, optional geometry and fragment module before accepting a fragment-specialization readiness marker. Keep the current fallback available while stages remain pending, including canonical interpreter siblings. Passed 1,049,664 preparation/readiness cases per platform with eight required rejection controls. All sixteen isolated cold/warm parent timing comparisons passed with zero fight deadline misses. Repeat full-resolution images matched and save/load/reset passed; the initial image mismatch remains recorded. Delivered under an explicit user-approved targeted exception for uncontrolled driver caches. Controlled driver-cold qualification and shader stutter recovery remain open.

- Preserve queued specialization state until its exact vertex, optional geometry and fragment keys are owned by generation jobs. Prevent early fragment dequeue from losing vertex preparation, and compare complete cached keys under hash collisions. Keep queue capacities, native owners and compile quotas unchanged. Passed 1,049,664 preparation cases per platform and 100,000 worker jobs. Sixteen coordinated cold/warm gameplay runs recorded zero fight deadline misses; mean timings remain inconclusive. Repeat full-resolution images matched and save/load/reset passed; an initial image mismatch and interrupted benchmark block remain recorded. Delivered under an explicit user-approved targeted exception for inconclusive means and uncontrolled driver caches. First-use stalls and controlled driver-cold recovery remain open.

- DSP JIT: avoid requesting a fully zeroed translation workspace at creation. Initialize the emitter explicitly for early REP/interrupt fallback checks and verify cold fallback paths with poisoned allocation contents.

- Bound OpenGL shader-cache prewarm directory traversal by the existing flip quota instead of enumerating and allocating paths for the whole cache in one flip. Retain only two directory handles and current base/bucket paths; consume borrowed entry names immediately and close traversal owners on completion or renderer teardown. Preserve mapped binary admission and key ownership. Add sanitizer-backed quota, invalidated-name, cancellation and off-path I/O tests with five required rejection controls. Coordinated 16-process cold/warm comparisons recorded zero fight deadline misses; run-mean comparisons remain inconclusive. Images were byte-identical, and save/load/reset plus early teardown passed. Delivered under an explicit user-approved targeted qualification exception for inconclusive means and uncontrolled driver caches. Controlled driver-cold qualification and shader-stutter recovery remain open.

- DSP JIT: reset translation flags and counters explicitly instead of clearing emitter and pointer fields that are immediately replaced. Poisoned-state tests check reset completeness across normal, interrupt and REP translation.

- DSP JIT: initialize deferred-stub fields only where they are consumed, avoiding redundant full-record clears in release builds. Test builds poison reused records to catch missing initialization.

- DSP JIT: remove unused decoded-instruction and accumulator-loaded snapshots from deferred stubs, reducing translation scratch memory and redundant initialization/copies without changing emitted instruction behavior.

- Require configured CPU affinity and matching observed start/end process CPU sets in the cold-play evidence gate. Reject missing, malformed, changed or legacy affinity evidence instead of comparing different CPU domains under the same hardware ID. Wire the policy through trusted-hardware CI and add rejection controls. Runtime code and all timing limits are unchanged; the held prewarm experiment and shader-stutter regression remain unresolved.

- Build the QCOW2 file-call counting fixture's production backend as C11, matching its aligned retained decode buffers and the core build. Restore the test after C99 rejected `max_align_t`; runtime code and copy/I/O assertions are unchanged.

- Run the shader compiler's injected-slowdown control after a completed comparison even when the real timings fail or are inconclusive. Preserve the original red result and all timing limits; skip the control when prerequisites prevented comparison or the job was canceled. Runtime code is unchanged.

- Restore the QCOW2 retained-read CI fixture for current IDE cancellation and backend capability fields. Keep the buffered-request oracle separate from unbuffered DMA abandonment, preserve sanitizer/copy/allocation/lifetime checks, and require rejection of leaked view owners and canceled payload publication. Runtime code is unchanged; general CI timeouts and cold-play qualification remain separate open checks.

- OpenGL recovers texture-binding knowledge per unit after external helpers invalidate it, so stable draws can suppress redundant binds without an extra all-unit clearing pass. Target switches remain unknown until the new target is rebound or the disabled stage clears every target. Reuse existing binding metadata and native resources without texture copies, queries, allocations or resource ownership changes; keep scale-change invalidation on the render-thread flush. Add mid-pass, target-switch and owner-routing regression controls to shader CI. Local 16-run comparisons, identical images and save/load/reset checks passed. Delivered under a separate user-approved targeted exception for uncontrolled driver caches; controlled driver-cold qualification remains unavailable, and shader-stutter recovery remains open.

- The OpenGL GLSL worker borrows each immutable published job key through generation instead of copying the full key onto its stack. The producer's bounded owned snapshot and release/acquire completion protocol remain unchanged. Extend concurrent slot-reuse tests to verify direct owner inputs and reject a restored worker snapshot. Local 16-process cold/warm callback comparisons, identical-image and save/load/reset checks passed. Delivered under the user-approved targeted exception for uncontrolled driver caches; controlled driver-cold qualification remains unavailable, and this does not establish shader-stutter recovery.

- Extend Vulkan PSO readiness regression tests to every byte of the actual pipeline key, with colliding cache entries, empty pipeline handles and pending jobs. Reject shader-only readiness so matching shader code cannot hide different render passes, registers or vertex inputs. Runtime code is unchanged; synchronous first-use shader/PSO stalls remain open.

- Allow the user-requested modest gameplay measurement noise margin: 7.5% instead of 5% for the callback-evidence comparison only. Keep the 5% slowdown/boot-maximum limits and 16.683 ms fight deadline unchanged; shader compiler/output ratchets are unchanged. Preserve earlier results and add boundary controls proving that 6% noise is tolerated, 8% noise stays unqualified and a 6% slowdown still fails. Runtime code is unchanged; this does not establish stutter recovery.

- Audit trusted hardware-CI callback evidence independently of the fixture's exit code. Missing cold/warm ABBA runs, uncontrolled driver-cache state, bad progression, noisy comparisons and frame hitches cannot report a pass. Preserve whole-boot maxima and reject hitches even when averages improve; exercise the retained 116.5 ms live and 17.4 ms intro failures in asset-free CI controls. Stream bounded timing records without copying payloads. Runtime code is unchanged; physical qualification and shader-stutter recovery remain open.

- OpenGL keeps dynamic lighting-family requests pending until both required vertex variants fit in the generation queue. A one-slot opening could previously lose the second variant and leave the family specializing indefinitely. Reuse existing owned records without extra buffers, payload copies or waits. Add exhaustive queue-pressure/retry/lifetime checks and a required lost-variant negative control to shader CI. This does not close uncovered first-use Vulkan PSO stalls.

- Compile the QCOW2 integration test as C11, matching the core and its existing aligned view-owner storage. This fixes the legacy C99 test build without changing alignment or runtime code.

- Restore index-load and Vulkan vertex-format fixtures for existing migration helpers and borrowed inline data. Add poisoned-canonical borrowed-input coverage and rejection controls for ignored lends and unreleased migration owners, and run both checks in shader/PSO contracts. No runtime changes.

- Restore inline-upload/migration, nonblocking frontend handoff and block-memory fixtures after earlier runtime changes, and include them in shader/PSO contracts. Test actual medium kinds and CHD fail-fast behavior, newer migration fields, and the existing asynchronous handoff; reject reintroduced frontend waits. Runtime code is unchanged.

- Install OpenGL headers for the blend oracle in the shader-contract CI job, matching the general build's existing dependency. This fixes the clean-runner fixture compile failure; runtime and timing gates are unchanged.

- Include existing blend-key and Vulkan recording-lifetime tests in each shader/PSO contract run. Update the blend oracle for dynamic stencil identity, model the existing inline-lend materialization hook in the recording fixture, and reject a finish that omits it. No runtime changes.

- Keep the IDE buffered-read ownership fixture limited to its real completion/submission functions and queue limit. An adjacent DMA-reset helper no longer breaks this test's build. Existing callback reentry, zero steady-state allocations and balanced owner-release assertions remain intact; runtime code is unchanged.

- Restore general-build regression tests after helper changes: extract the complete x86 exit guard without relying on optional logging, use the real borrowed PRAMIN accessor in the guest-wake fixture, and check texture reuse with pending ordinary surfaces as well as byte aliases. Add a negative control for stale ordinary-surface reuse. Test changes only; the cold-play regression remains open.

- Vulkan keeps specialization queued until its complete pipeline is ready, checks exact keys/non-null handles, and adopts completed jobs even with GPL disabled. Stop splitting fully dynamic PSOs on the unused static stencil-write key bit. Seed banks and one-shot flags now end with their renderer; disabling Smooth First Play submits no further seed work, and idle pipeline workers need no completion poll. Reuse native references and retirement without new geometry/SPIR-V copies or threads. Uncovered first-use PSO stalls remain an open regression.

- Shader regression CI now ratchets emitted words and instructions per input/target, pins paired compiler measurements to one allowed CPU, and reports unstable isolated samples as unqualified. Expand GPU initializer coverage to helper arrays/vectors, do-loops and switch blocks. This changes tests only; cold-first-play smoothness remains BAD and regressed.

- Build the shader dictionary test tool's archive dependencies from a clean checkout, including historical comparison trees. The shader CI now prepares those dependencies explicitly and avoids fetching unused Git blob history. This fixes a first-run CI build failure hidden by an already-built local archive.

- Treat cold-first-play shader/PSO smoothness as a known open regression. Add mandatory development rules linking smooth first play, zero-copy borrowed lifetimes and non-slurping file I/O, plus per-commit GitHub shader/PSO contracts, paired compilation comparisons, SPIR-V/software-GPU validation and a trusted hardware qualification hook. This adds test infrastructure and a recovery plan; it does not claim the gameplay stutter is fixed.

- Restore CPU Boost carry-class specialization after the generic-entry change reduced DOA3 copyright-screen throughput from about 203 to 167 FPS in repeated paired tests. Add a checkpoint-based ABBA throughput gate with fixed options, warmup exclusion, noise detection and a known-regression negative control. No game-specific dispatch or rendering copies are added.

- Remove the experimental DOAXVB Sun Shadows enhancement and its per-game core option. Restore ordinary rendering without build verification, camera hooks, alternate FIFO dispatch or shadow resource allocation.

- Vulkan shader locals are initialized each time their declaration executes. Nested loops and repeated blocks no longer retain values from an earlier iteration, preventing incorrect shader calculations. No extra geometry copies, resource retention or shadow work is added.

- OpenGL refreshes scene textures after the CPU rewrites their source surfaces, including individual cubemap faces. Pending uploads can no longer bypass refresh through the texture-reuse fast path. Clean sources keep their existing fast path; no allocations, extra copies for clean textures or extended borrowed lifetimes are added.

- Specular highlights use the programmed NV2A coefficient curve instead of reconstructing a power and applying `pow`. Front and back materials work in both lighting paths, including partial coefficient writes and bounded exceptional denominators. Existing uniform uploads carry the coefficient triples; no texture/vertex copies, staging buffers or extended borrowed lifetimes are added. Legacy snapshot slots remain readable.

- Fixed-function material-source lighting matches the hardware's precombined scene term and applies vertex ambient colors to each light's ambient contribution. This prevents brightened material colors and incorrect vertex-color tints. Static and dynamic lighting share the correction using existing constants and uniforms; no new resource copies or borrowed lifetimes are introduced.


- Lines and filled polygons retain their stage-3 texture coordinates when a game leaves point-sprite mode enabled. Generated sprite coordinates are used only for point draws and polygons rasterized as points. Both renderers reuse the existing pass-through shader state; no new geometry, buffers, resource copies or borrowed lifetimes are introduced.

- Savestates restore each texture matrix's enable flag together with its saved matrix, preventing particle and reflection textures from retaining a later frame's transform setting. Older snapshots default the unsaved flags to disabled. Only four booleans are added; texture/vertex storage, shader keys and borrowed lifetimes are unchanged.

- Spotlight cutoffs force zero even when distance attenuation is non-finite, preventing infinity-times-zero from leaking NaNs outside the cone. Both fixed-function shader paths use the hardware-style mask without new uniforms, resource copies or borrowed views.

- Spotlights evaluate their programmed falloff curve instead of always fading linearly. Both renderers and GPU Boost's dynamic lighting path read the existing lighting-context coefficients, including cone cutoffs and hard cones. Shader keys, uniform layouts, resource copies and borrowed lifetimes are unchanged.

- DSP: clear only populated groups of interpreter opcode-cache entries after interpreter use, reducing sparse clears from 32 KiB to 512 bytes per group on 64-bit hosts. Keep the full-cache bulk clear for dense coverage and add group-boundary and reuse regressions.

- Vulkan presentation now requires the negotiated frontend device. Remove the old cross-device import path and its blocking frame acknowledgement, fence waits and layout submissions. Frontends that refuse negotiation fail content loading explicitly; mismatched contexts stay idle instead of starting a private renderer. GL and shared-device Vulkan retain their existing latest-image handoff and exact audio cadence; guest device/coherence waits remain.

- Savestates restore point attenuation, front-material alpha/shininess and light vectors instead of retaining values from later frames. Partial shininess setters are preserved and restored uniforms are refreshed. Older states use zero defaults for constants they never saved. Only small owned constants are serialized; vertex/texture resources and borrowed lifetimes are unchanged.

- Two-sided fixed-function lighting uses the back material's own alpha and specular power instead of the front values, fixing back-facing transparency and highlight sharpness. Both renderers and GPU Boost's dynamic lighting path use the existing uniform update/upload lifecycle; no resource copies or retained borrows are added.

- Honor the independent local/infinite viewer setting for fixed-function reflection and sphere-map texture coordinates in both renderers, including GPU Boost's dynamic texgen path. Reuse the existing uniform storage and shader keys; refresh older OpenGL shader caches.

- DSP: skip clearing the empty interpreter opcode cache during native-only execution. Preserve decoder-cache invalidation after interpreter use, bootstrap and state loading, with regression checks for both backends.

- DSP JIT: clear only touched program-coverage words on sparse cache flushes, retaining the bulk clear for full coverage. Fix translation at the program-RAM wrap boundary so writes still invalidate high-address code; add exact clearing and boundary regression checks.

- Back retail 64 MiB PRAMIN with reversed 16-byte blocks of unified RAM, so CPU aliases and GPU instance reads share the same data. CPU accesses reuse RAM coherence/dirty handling, and descriptor reads borrow one complete block. Older snapshots retain their separate instance model until reset; unverified 128 MiB mappings keep the existing model. Unified states omit the unused shadow payload, and failed state operations release their GPU hold. No new shader variants, fences or locks are added.

- DSP: sparse cache flushes use word summaries to skip empty publication-bitmap words; focused Linux sanitizer and ARM64 checks now run independently in CI.


- CPU: recognize Gunvalkyrie's register-swapped RAM wait loop, reducing wasted CPU work on its title/menu screen while retaining guest frame timing and interrupt handling.

- CPU: allow the translator to retain integer CPU state across SSE arithmetic and shuffle helper calls, preserving SIMD results and floating-point status.

## Previous changes

- Enable cooked Xbox DVD CHDs using the pinned libretro-common rchd/rzstd codecs and a bounded lock-free decoder worker, including native files and short-read frontend VFS streams. Guest reads never wait for decoding; DMA consumes retained chunks without a staging iovec array. Pending cooked/raw DMA saves its parsed destinations and committed byte progress, then resumes only after RAM/controller load; PIO prepares complete announced phases before DRQ and retains sector tails across replay. Logical partition/XBE probes run during attachment, unsupported layouts fail explicitly, and stop/reset/eject retire old reads before source teardown.

- Memory ownership callback lists now use lock-free RCU publication and deferred node reclamation. DMA readers can finish using an unlinked callback without racing an immediate free; removals do not wait for a grace period or force direct mappings through bounce buffers.
- CPU/DMA memory callbacks now receive only the bytes that overlap their watched range. Accesses starting before a watch no longer extend the callback past the real access, and empty or final-address spans are matched without end-address wraparound.
- Remove inert TCG vector diagnostic-list tracking and its save/restore scaffolding. Keep actual host-capability lists and vector fallbacks; make the ABS fallback support sanity query debug-only.
- Keep expensive TCG diagnostic predicates out of release translation. Remove the per-ordinary-op support sanity query and redundant direct-chain TLS check while preserving debug/static-analysis validation, live capability decisions and optimizer assumptions.
- Avoid release-build TLS lookups used only by TCG load/store address-type diagnostics. Keep those checks in debug/static-analysis builds, and preserve memory-operation constraints and real address-width handling.
- Remove disabled QEMU assembly printers, dump-only symbol lookup and unused CPU/translator disassembly callbacks. Keep the Xbox instruction decoder, execution, frontend/error logging and private test capture unchanged.
- Remove the unused TCG label-presence marker and its per-label write. Keep live binding/value state, branch/relocation queues and generated code behavior unchanged.
- Reuse one TCG owner for constant lookup and handle encoding, including matching-vector constants. Avoid repeated Windows context lookups while retaining hash probing, generation checks, vector replication and 32-bit split values.
- Reuse one TCG owner for temporary creation and handle encoding, including matching vectors. Avoid repeated Windows TLS lookups while preserving allocation/reuse, float lifetimes and generic 32-bit split temporaries.
- Reuse one TCG owner when decoding and freeing typed temporary handles. Avoid the second Windows context lookup while retaining free bitmap/type selection, ignored constant/TB frees and 32-bit temporary handling.
- Patch block-end instruction-count operands directly from their TCG temporary. Avoid handle round trips and reuse one constant for budget and idle checks, preserving lazy allocation order and count values.
- Retain the TCG owner throughout block translation and pass it to block-start/end bookkeeping. Avoid repeated Windows context lookups for instruction tails, budgets, idle checks and insertion anchors; generated guest operations and ordering stay unchanged.
- Reuse one TCG context during guest-store idle-check rewrites. Remove repeated Windows TLS lookups, including within preamble removal, while preserving store resets and branch/helper/access guards.
- Reuse the TCG owner already held by speculative operation rollback. Avoid a Windows TLS lookup on every tail check while preserving branch-use cleanup and operation reuse.
- Reuse one TCG owner for operation allocation and insertion, including helper calls. Avoid repeated Windows context lookups while preserving free-operation reuse, list order and block epilogues.
- Remove an unused temporary-index calculation from TCG handle conversion. It no longer performs a second Windows TLS lookup for a discarded result; all handle offsets and 32-bit split-global behavior are preserved.
- Reuse the existing TCG owner when indexing temporaries in optimization and freeing. Avoid redundant Windows TLS lookups while preserving temporary indices and generic 32-bit handling.
- Reuse existing TCG context pointers for pool allocations in translation, liveness and optimization. Avoid repeated TLS lookups on Windows and forward the same owner to pool refill; retain the existing TLS-based allocator API.
- Stop assigning unused diagnostic IDs to TCG labels and resetting their counter for every translated block. Label identity, branch/relocation lists and generated guest code remain unchanged.
- Remove unused TCG temporary/global names and constructor name arguments. Shrink each temporary and its context storage, avoid diagnostic name setup, and retain global register mappings and guest code generation.
- Remove unused TCG helper names from static descriptors and published call layouts. Keep function targets, calling-convention metadata and lock-free publication behavior unchanged; each descriptor/layout is one pointer smaller.
- Compact TCG opcode metadata by removing names used only by disabled IR dumps. Keep an eight-byte table stride, preserve opcode counts/flags, and remove the dump formatter and its unused translation PC argument.
- Remove unused TCG perf/jitdump and GDB JIT registration infrastructure. Linux no longer calls an empty profiler on each translated block or allocates startup debug ELF metadata; private generated-code capture remains available for tests.
- Generate smaller host code for ADD register,0 by recording its simpler arithmetic flags. Carry-dependent ADC and memory/LOCK accesses retain their existing behavior; no host CPU requirement changes.
- Generate smaller host code for SUB/CMP register,0 by using their simpler arithmetic flags. Carry-dependent SBB and memory/LOCK accesses retain their existing paths; no host CPU requirement changes.
- Generate smaller host code for same-register SUB/CMP by recording their known zero result and flags directly. Partial-register writes and memory/LOCK exception behavior remain intact; no new host CPU requirement.
- Vulkan pipeline-cache save marks now wake one persistent worker created at renderer startup. A flip no longer creates or joins a host thread; busy marks coalesce, export scratch stays worker-owned, and teardown drains the worker before the final save and cache destruction.
- OpenGL reuses up to 16 retired single-level linear RGBA8 texture objects (at most 4 MiB of image storage). After an existing flip fence confirms completion, matching uploads update the image directly from guest RAM; surface conversions and other layouts retain their existing paths. Reused objects restore swizzle and LOD state before use.
- Small recognized Xbox disc images now report the DVD-ROM profile instead of CD-ROM. Identity is retained from the existing media-open probe, with no new command-time reads; frontend detection also recognizes the partition offsets already supported by the block loader.
- OpenGL rejects module cache binaries that the driver cannot link, releases the failed program, and regenerates the shader instead of publishing an unusable cached stage.
- OpenGL shader cache writes use a bounded background writer. Stage-module saves no longer perform filesystem I/O on the render thread, and shader eviction no longer joins a disk-save thread. Busy slots defer optional persistence without waiting or recopying module binaries.
- GPIO boot probes at fixed LPC ports now work before the PM BAR is enabled, allowing firmware to identify the emulated Conexant encoder correctly. GPIO no longer follows PM BAR relocation.
- OpenGL avoids redundant line-width driver updates when the effective width is unchanged, including widths clamped to the same host limit.
- Remove the always-defined XBOX selection macro and unreachable non-Xbox core paths. Keep host-architecture guards and ARM64 floating-point fallbacks; update fixtures and audit single-target sources/build flags in CI.
- Fix the SPSC pair publication test observer under fortified libc headers; keep strict copy/publication checks, add missing-observer and early-publication negative controls, and run explicit fortified sanitizer coverage in CI.
- Bind interrupted-block PC synchronization directly to x86, bypassing generic callback and set-PC fallback dispatch while preserving PC-relative behavior, segment subtraction and 32-bit wraparound.
- Paused audio voices no longer enter the worker queue, avoiding needless dispatch and completion work while preserving their playback position and next-frame resume.
- Compare NVNet MAC filter fields directly as six-byte scalar values, removing temporary address copies and partial initialization. Broadcast, masked multicast, unicast and trace behavior stay unchanged; reserved upper register bits remain ignored.
- Fix PCM samples and stereo frames that cross noncontiguous SGE pages. Read the correct logical source pages, retain direct loads when physical backing is contiguous, and gather at most eight bytes only for split backing. Source offsets, audio cadence and state layout are unchanged.
- Decode ADPCM windows directly into VP samples instead of building and copying an intermediate PCM block. Preserve mono/stereo output, source offsets and notifications; unsupported block layouts produce bounded silence before any gather. No new audio buffering or threading state.
- Bind the core directly to its fixed x86 CPU entry/exit routines, removing nullable dispatch checks and out-of-line hook calls while retaining the CPU operations table layout while preserving the existing flag and state boundaries.
- Expand resampler regression coverage to every fractional phase and ring position, including full-range stereo samples. Keep the production kernel unchanged after an exact-row fast path regressed integer-position timing and increased stack use.
- Reuse NVNet RX readiness descriptors within packet delivery, removing the duplicate guest descriptor DMA read. Descriptor snapshots stay local to one callback; fresh readiness, ring updates, polling and payload staging are preserved.
- Detect HRTF sample peaks while loading history and input, removing the separate peak-scan pass. Use unsigned magnitudes so INT32_MIN selects the overflow-safe wide accumulator; convolution, ramps and saved state stay unchanged.
- Reduce fresh/reset audio preroll from 320 to 64 samples, removing 5.33 ms of queue latency at 48 kHz. DSP work already retires before each frame pull; EP bursts publish future samples. Retain the two-engine-frame phase margin and restore legacy queued PCM unchanged, without inserting silence.
- Reuse one maximum monitor gain across a VP frame when eligible routes have constant gain, avoiding repeated per-sample ramp calculations for DSP-off audio. Changing routes retain exact interpolation, channel selection and multipass exclusions.
- Stop malformed VP lists before an out-of-range voice handle can access descriptors or voice state. Validate full list-head register values before narrowing them, preserving valid prefixes and the other voice lists.
- Build VP parallel work units during routing validation, removing the temporary per-voice mask array and second queue scan. Multipass grouping, repeated-voice protection and serial fallbacks are preserved.
- Keep CPU execution on the existing libretro device owner, removing QEMU CPU/I/O-thread BQL transfers around guest slices, MMIO, exceptions and interrupts. Preserve explicit GPU-wait releases and exception cleanup; guard APIC/FERR helpers conditionally.
- Add generated TB-cache lookup regression coverage for address layout, identity checks and slow-path guards before further execution-core simplification; no runtime changes.
- Skip unused worker mix-bin reductions when DSP-off audio uses the VP stereo monitor. Multipass processing and DSP-on mixing remain intact; no extra queue, copy, lock or wait is introduced.
- Reduce VP completion-counter traffic by publishing each participant's completed units once per batch instead of once per unit. Unused worker labels are retired before generation wrap to prevent stale output reuse. Parallel scheduling, audio ordering and the existing completion barrier are retained.
- Remove the standalone per-CPU-run MXCSR boundary pending a complete, throughput-validated native FP ownership implementation.
- Bound the VP monitor's multipass lookahead so cyclic or invalid voice links cannot trap the audio owner in an endless scan. Valid reader selection remains unchanged.
- Prevent VP work-queue overflow from shared or cyclic voice lists. Oversized frames process in bounded list order on the owner thread without growing the queue, clearing a partial mix, or adding worker waits.
- Scale vertex-program point sizes with internal resolution in both renderers, matching fixed-function and register-sized points. This keeps particles using shader-provided sizes from shrinking relative to the scene above 1x. Sprite coordinates and fog behavior are unchanged.

## Unreleased

- Keep the DOA3 patch implementation under `patches/doa3`, with the core and verification tools using that shared location.

- Integrate the scoped DOA3 debris, bubble and Genra effect owners through the existing atomic patch transaction, retaining its fixed workspace and complete source checks.

- DOA3 Genra KO radial feedback keeps its scoped curve, fade, history retention and zoom in native time at90/120 FPS, while drawing each requested frame.
- Prepare the immutable Genra oscillator owner before battle phase2 without widening its runtime timing scope.
- Keep the Iron Hell blink loader guard scoped to consumed instructions so independent effect helpers can coexist.

- DOA3 frame-rate adoption reserves exact camera, crowd and reticle packet lengths when combining game patches.

- DOA3 blizzard wind accelerates at its native rate at 90 and 120 FPS while snowflake positions continue updating every frame.

- DOA3 frame-rate adoption sizes retained helper packets by their actual byte lengths, keeping the temporary transaction workspace bounded as patches are combined.

- OpenGL recycles eligible single-level 2D RGBA8 conversion textures through the existing 16-texture/4 MiB pool after flip completion. Matching scaled storage can be reused without another allocation or guest-RAM upload. Depth, cubemap, bordered, mipmapped and oversized storage keep their existing lifetimes; no new fences, waits or shader variants are added.

- OpenGL skips the guest-RAM upload and temporary image storage when a new texture will be fully populated from a GPU surface. Color, depth and complete cubemap snapshots allocate through their existing converters instead. Both depth-option modes benefit; texture cache hits and shaders are unchanged.

- Vulkan samples eligible GPU-rendered D16 depth surfaces directly, avoiding the intermediate depth-to-texture copy and allocation. This also applies at 1x with High Resolution Depth Textures disabled. Native downsampling, active attachments, anisotropy, mipmaps and other depth representations retain their existing paths. No shader/pipeline variants or CPU readbacks are added.
- DSP: JIT flushes retire only published entry slots, avoiding full pointer-table clearing for sparse caches while keeping a dense-group bulk path.

- Remove the redundant depth clear before native OpenGL depth-texture snapshots when High Resolution Depth Textures is disabled. The fullscreen copy overwrites every texel with depth testing set to ALWAYS and depth writes enabled. This saves one driver clear per snapshot without changing sampling or shader variants. High-resolution snapshots retain their clear because it helps large copies on software renderers.

- Extend High Resolution Depth Textures to OpenGL. Keep sampled depth at internal resolution using the existing copy shader, with finer Ninja Gaiden Black character shadows above 1x. Startup selects compiled draw/bind/copy paths, so disabled draws do not check the option. Disabled and 1x captures match the prior behavior; no new shader variants, copy passes or CPU readbacks are added.

- Add High Resolution Depth Textures (Restart), disabled by default and Vulkan-only. Preserve rendered depth detail when sampling GPU depth textures, improving Ninja Gaiden Black's character-shadow outline above 1x. Some games rely on native depth comparisons; enabling can change those effects and increase conversion work/memory. The disabled draw paths and shader/pipeline keys are unchanged; the policy is selected only at startup.

- DSP: nonempty JIT flushes clear only cache tables populated since the previous flush, avoiding writes to untouched mode/REP/interrupt tables.

- Strengthen Vulkan module-key optimization checks with a frozen geometry baseline, pinned monotonic CPU comparisons, identical-code controls and required failures for missing state copies or clears. The geometry-clear candidates remain disabled; rendering behavior is unchanged.

- DSP: repeated empty JIT flushes rewind the arena without clearing already-empty coverage and block tables again.

- DSP: compiled-block coverage is published with bitmap range masks instead of one update per program word.


- Strengthen Vulkan completion-drain tests to distinguish idle polling from pending-but-empty work, verify state credits through final markers and quiesce, and reject shortcuts that skip unfinished states. Renderer behavior is unchanged.

- DSP: repeated writes to an invalidated program word skip redundant block-cache scans until recompilation covers the word again.


- Add real-queue Vulkan completion-drain regression coverage for ready-table bytes, eviction/adoption ownership, FIFO order and state markers. Cross-cache concurrent controls rejected the first render-side copy-removal candidates, so the rendering path is unchanged.

- Add a tested two-span queue reader for future Vulkan completion copy removal. It can borrow wrapped records without moving them or refreshing a producer cursor that already covers the requested bytes; renderer behavior is unchanged until integration.

- Build Vulkan worker completion records directly in available queue storage, avoiding the intermediate full-record copy. Preserve exact record bytes, reference ownership and publication order, with the existing copy/drop behavior at ring boundaries or when space is unavailable.

- DSP: validate borrowed program-RAM sources with a vectorizable reduction instead of branching on every word.

- Audio: outbound DSP DMA borrows validated program-RAM spans directly; incoming program writes still use invalidating callbacks.


- Add real-queue Vulkan worker completion regression coverage for exact record bytes, wrapping, queue drops and transferred reference ownership. This is test coverage for copy-removal work; renderer behavior is unchanged.

- Audio: sequential callback-backed DSP DMA skips repeated memory-path and channel-index dispatch while retaining every per-word callback.

- Audio: callback-backed interleaved DSP output now advances a channel cursor, retaining per-word callback order without repeated sample-index division.


- Add an exact-size SPSC write reservation as a prerequisite for direct worker record construction. Refresh the consumer cursor only when cached room cannot cover the requested record; reject physical wraps and non-fitting records without publication. Existing queue callers and renderer behavior are unchanged.

- DSP: bootstrap now masks program words while loading them, removing a second pass over destination program RAM.

- DSP development: add a reproducible revision-to-revision DMA benchmark with output fingerprints, alternating runs and recorded compiler/source identities.

- Audio: direct interleaved DSP output advances a channel cursor instead of dividing every sample, including across scatter-gather boundaries.

- Audio: sequential DSP RAM DMA conversions avoid per-sample callback and channel dispatch while preserving masking and overlap order.

- Audio: contiguous outbound DSP DMA words now use bulk copies, preserving conversion and overlapping-transfer ordering.

- DSP: CI now rejects interpreter fallback in production-size DSP regression blocks, including a deliberate negative control.

- DSP: keep VSL sources in the native accumulator cache for constant paired-RAM stores, avoiding unnecessary state spills and device checks.

- DSP: specialize constant RAM addresses in memory bit operations while preserving mapped aliases, peripheral side effects and extension timing.

- Read-only mapped QCOW2 data clusters can supply retained IDE read spans directly, avoiding the intermediate scratch copy for uncompressed image data too.
- DSP: specialize constant RAM addresses in Class I/II moves while preserving pre-ALU snapshots, X aliases and callback retirement.

- Mapped read-only raw image reads retain their source through IDE completion, removing intermediate scratch copies while keeping pending reads valid across media close.
- DSP: specialize constant-address parallel single-bus RAM moves while retaining X mixbuffer aliases, immediate operands and peripheral retirement behavior.

- Large partial writes to compressed HDD clusters with a pending read preserve only unchanged edges, avoiding copies of bytes the write replaces.

- Let IDE reads retain immutable decoded QCOW2 cluster spans through completion, removing the decoded-cache-to-scratch copy. Bound retention to one view per image and preserve cancellation, cache reuse, overlapping reads/writes and image-close lifetimes.
- DSP: specialize paired X/Y moves with constant addresses inside both RAM banks, avoiding redundant bounds and peripheral-exit checks.

- DSP: emit direct X/Y RAM accesses for paired short-address moves, preserving limiter decisions and pre-load ALU flags.

- DSP: preserve ALU condition flags when a parallel paired-memory load overwrites the whole accumulator.

- Write eligible Vulkan inline arrays on devices with native vertex formats directly into an already-owned upload slot, removing the intermediate CPU-array copy. Preserve CPU fallback and materialize pending data before submission, save, conversion or conflicting uploads; discard host views on load.
- DSP: preserve the correct low word in paired X/Y accumulator stores when scaling changes whether the high word is limited.

- DSP: emit direct RAM accesses for parallel short-address loads and stores while preserving pre-ALU source snapshots and accumulator limiting.

- DSP: emit direct RAM accesses for short-address memory bit operations, avoiding unnecessary peripheral bounds and callback-exit checks.

- Avoid moving the completed SPIR-V function stream when a reserved 256-word prefix fits; retain the allocation owner through Vulkan shader lifetimes and compact larger prefixes safely.
- DSP: prevent accumulated cycle budgets from overflowing and stalling execution after long sequences of early-halting frames.

- Reuse the optimizer's TCG context for environment-base checks in load/store forwarding, avoiding TLS lookups while retaining forwarding eligibility and memory-copy invalidation.

- Reuse the optimizer's TCG context for folded constants and scratch temporaries, avoiding TLS lookups while preserving constant caching, temporary reuse and optimizer metadata initialization.
- DSP: audit all parallel move encodings and remove redundant operand fallback gates; all supported parallel ALU operations remain native across every move format.

- DSP: complete DO-loop retirement when a peripheral store halts execution, preserving the next PC, loop count and saved loop frame.

- Reuse the matching-vector constant lookup for immediate vector duplication, avoiding a separate destination-context lookup while preserving constant caching and redundant-move elision.

- Reuse the TCG context for vector duplication and memory operand decoding, avoiding repeated Windows TLS lookups while retaining offsets, partial stores and 32-bit split-i64 behavior.

- Reuse the TCG context when decoding vector compare-selection operands, avoiding repeated Windows TLS lookups while preserving direct, expanded and comparison-plus-selection fallback paths.
- DSP: stop native Y-memory store sequences promptly when a peripheral callback halts the DSP or invalidates code, including repeated stores.

- Reuse the TCG context when decoding vector bit-selection operands, avoiding repeated Windows TLS lookups while preserving native selection and logical-operation fallbacks.
- DSP: decode Class II parallel moves correctly and execute them natively, with regression coverage for ALU ordering, both memory buses and MOVEP decoding.

- Reuse the TCG context when decoding vector comparison operands, avoiding repeated Windows TLS lookups while preserving test-condition lowering and host expansion paths.

- Reuse the TCG context when decoding immediate and scalar-count vector shift operands, avoiding repeated Windows TLS lookups while retaining zero-shift moves and host expansion paths.

- Reuse the TCG context when decoding optional vector arithmetic operands, avoiding repeated Windows TLS lookups while preserving direct, expanded and unsupported capability paths.
- The DSP 0x1xxxxx parallel ALU/memory/register move group now executes natively, preserving pre-ALU snapshots, limiter flags, repeat feedback and peripheral callback ordering, including halt handling on either bus.

- Reuse the TCG context when decoding the operands of basic vector moves and logical operations, avoiding repeated Windows TLS lookups while preserving operand-width checks.

- DSP repeats containing native DO/DOR, forever-loop setup, ENDDO or nested REP setup now remain native, preserving the current model for handler-updated counts, stack frames and sequential retirement.

- DSP repeats containing native branches, calls and returns now remain native. Untaken controls correctly suppress sequential PC advance while taken targets are preserved, including equal-target cases; saved return PCs also retain the correct value at program-RAM boundaries.

- DSP repeats containing debug, trap and cache-control instructions now execute natively with correct partial-repeat PC, halt state and deferred exceptions. Their retirement also preserves the interpreter's PC value at the end of program RAM.

- DSP repeats containing ILL, WAIT, STOP or RESET now remain native, preserving the current interpreter model for loop counts, exception deferral and instruction cycles.

- DSP JSCLR/JSSET calls on Y:pp peripheral operands now execute natively, preserving independent X/Y bus reads, stack behavior and the existing no-device Y read policy.

- DSP REP first-pass state markers now use native instruction retirement, preserving count initialization, loop boundaries and deferred interrupts before entering the native repeat body.

- DSP ILL, WAIT, STOP and RESET now execute natively with regression coverage for exception delivery, loop boundaries and cycles, preserving the existing MCPX sleep/reset behavior.

- DSP repeats that write SR with MOVEC now execute natively, preserving scaling-mode changes, loop retirement and interrupt deferral between iterations.

- DSP repeats with X/Y memory counts now start natively, including peripheral reads and all accepted address modes. Repeat cycle accounting also handles raw memory counts with upper bits correctly across pause/resume.

- Immediate/register DSP repeats now start natively during interrupt pipelines. Native repeat bodies also keep running with pending interrupts, deferring them until the repeat ends instead of stepping every iteration through the interpreter.

- DSP native branches, calls, returns, loop setup and exception controls now remain in native code during interrupt pipelines while preserving per-instruction retirement, vector stack saves and return timing.

- DSP data instructions now remain in native code while interrupts are pending or moving through the fast-interrupt pipeline, with instruction-by-instruction loop and interrupt retirement and regression coverage.

- DSP: execute RTI natively in the C JIT, restoring return status before selecting the resumed scaling/loop mode; add stack-edge, loop-boundary and multi-frame regressions.

- DSP: complete execution paths for the remaining 25 decoder families, including shifted/mixed multiplies, DMAC, NORMF, VSL, forever loops, conditional breaks, debug and trap instructions, PRAM-mode cache exceptions and isolated Y peripheral transfers. Preserve forever-loop state across arithmetic and nested loops, and correct rounded MAC overflow flags, with extensive native regression coverage.

- DSP: implement immediate multiply-accumulate (MACI/MACRI) in the C interpreter and native JIT, with regression coverage for overflow, rounding and status flags.

- DSP: implement low X peripheral transfers to/from program memory in the C interpreter and JIT, preserving address updates and code-cache invalidation; add exhaustive native regressions.

- DSP: execute X:qq register MOVEP transfers natively, including split peripheral ports, register masks, accumulator limiting and SSH stack effects.

- DSP: branch natively on control-register bits, preserving current status, stack-pointer flags and raw SSH reads without popping.

- DSP: execute register relative bit-test calls natively, preserving accumulator limiting, current status, wrapped targets and conditional stack saves.

- DSP: execute register-indirect X/Y relative bit-test calls natively, preserving address updates, wrapped targets and conditional stack saves.

- DSP: execute short X/Y relative bit-test calls natively, preserving wrapped targets, source memory and conditional stack saves.

- Remove unreachable BMI1/BMI2 and ADX emitters plus PDEP/PEXT helpers for the fixed Xbox CPU. Preserve decoder/fault ordering, legacy TZCNT/LZCNT-as-BSF/BSR behavior and shared condition-code machinery.

- DSP: execute X:pp relative bit-test calls natively, preserving wrapped targets, conditional stack saves and single peripheral reads.

- Remove unsupported RDPID/RDTSCP execution paths and their shared helper for the fixed Xbox CPU. Preserve ordinary RDTSC, opcode-fetch faults, register/flag state and existing MSR/save-state layouts.

- DSP: execute register-indirect X/Y relative bit-test branches natively, retaining address updates, wrapped targets and loop-end timing.

- DSP: execute short X/Y relative bit-test branches natively, retaining wrapped targets, flags and loop-end behavior.

- Remove the unused standalone object-option queue and QAPI object factory, then prune 244 unreachable generated definitions and twelve C sources, including crypto visitors/tables. Keep built-in device/property initialization and schema type layouts unchanged.

- DSP: restore six valid JSCLR short-memory addresses and Y long-offset MOVE encodings that were misidentified as bit-test calls.

- Remove unsupported guest RDRAND/RDSEED helpers and their random seed/TLS infrastructure. Initialize OS entropy directly for EEPROM keys; retain networking RNG and illegal-instruction/fetch behavior.

- DSP: execute register-indirect X/Y bit-test calls natively, preserving address updates, cycle charges and conditional stack saves.

- Remove AES/PCLMUL execution helpers and crypto engines unused by the fixed Xbox Pentium III. Keep opcode decoding and feature checks, including illegal-instruction and instruction-fetch fault ordering.


- Strengthen speculative pipeline handoff coverage with the real shader-state/render-pass/key layouts and XXH3. Check poisoned slot reuse, complete owned key bytes and a full ring becoming available during completion draining before attempting further copy removal. Renderer behavior is unchanged.

- DSP: execute short X/Y memory bit-test calls natively, preserving source memory, conditional stack saves and loop-end handling.

- Select native Windows compiler defaults in the EEPROM hash fixture so CI can run its byte-equivalence checks without sanitizer flag overrides.

- Generate and identify Xbox EEPROMs with libretro-common streaming SHA-1, preserving all custom keyed states and exact EEPROM bytes while removing the duplicate QEMU SHA-1 engine.



- DSP: execute register bit-test calls natively, retaining accumulator limiting, current status flags and correct stack saves.


- Skip clearing the 264-byte fragment shader state immediately before copying it into a Vulkan module key. Keep unused union bytes, options and padding initialized so complete key bytes and cache identity stay the same; prewarm construction is unchanged.

- DSP: run X:pp conditional bit-test calls natively, preserving return-address saves, peripheral read counts and loop-end behavior.

- Skip clearing the 2336-byte vertex shader state immediately before copying it into a Vulkan module key. Preserve all option, padding and unused-union bytes so shader hashes and cache identity stay the same, reducing CPU writes during prewarm and module lookup.

- Skip clearing the 2348-byte module key immediately before copying it into each Vulkan worker completion record. Keep the surrounding padding initialized and preserve record bytes, hashes, queue-drop cleanup and shader ownership, reducing worker CPU memory writes.

- DSP: execute X:qq relative bit-test calls natively, with wrapped PC-relative targets, correct stack saves and single peripheral reads.

- Replace the Vulkan dynamic-sibling ShaderState clone with a borrowed 2304-byte prefix and a 316-byte canonical fragment tail. Hash spans directly, compare views against owned cache entries and publish complete queue records once; preserve exact state bytes, worker decisions and module ownership. Align the generated state and keep uncommon sibling work outside the resident binding path.

- DSP: execute X:qq conditional bit-test calls natively with correct return-address saves and single peripheral reads.

- DSP: execute X:qq absolute bit-test jumps natively, retaining single peripheral reads and correct loop-end handling.


- DSP: execute X:qq bit-test relative branches natively, preserving flags and reading peripherals once on taken, untaken and loop-end paths.

- DSP: execute X:qq peripheral bit operations natively, with exact read/modify/write side effects, carry and status regression coverage.

- Keep frontend VFS reads coalesced across empty descriptors, avoiding extra provider calls for contiguous destinations while preserving short reads, EOF zero-fill and cursor recovery.

- DSP: execute register-count logical shifts natively, preserving EXP/LSP and prior flags while handling aliased counts and normal/sixteen-bit words.

- Fill consecutive sparse/zero QCOW2 clusters as a single destination run where possible, avoiding repeated cursor setup and per-cluster fills while preserving data/compressed boundaries and 32-bit size limits.

- DSP: execute MERGE natively to build bit-field control words, preserving untouched accumulator fields and prior flags in normal/sixteen-bit layouts.

- Read-only QCOW2 images skip the write-cluster workspace and release metadata decode scratch after open, retaining two fewer cluster-sized buffers without adding read-time allocations.

- DSP: execute immediate/register INSERT natively, preserving surrounding bits and handling A0/B0 sources, operand aliases and sixteen-bit offset bias.

- DSP: execute immediate and register-controlled signed EXTRACT natively, including field sign extension and aliased controls in normal/sixteen-bit layouts.

- Keep adjacent file buffers coalesced across empty vector descriptors, avoiding split fallback reads/writes and mapped copy calls without staging or descriptor rewrites.

- DSP: execute immediate and register-controlled EXTRACTU natively, with aliased operands, sixteen-bit layouts and carry/overflow regression coverage.

- Coalesce adjacent buffer tails after short native vector reads and writes, avoiding a separate residual-span I/O call while retaining EOF zero-fill and error handling.

- DSP: implement native CLB leading-sign-bit counts, preserving unrelated flags and handling both normal and sixteen-bit source layouts.

- DSP: execute register-count arithmetic shifts natively on x86-64 and AArch64, including aliased count operands and flag regressions.

- DSP: execute register-indirect X/Y DO/DOR loop counts natively, including address updates and single-read peripheral counts.

- DSP: run DO/DOR loops with counts from short X/Y memory addresses in native code, with loop-state regression coverage.

- DSP: execute conditional relative calls and register-relative subroutine calls in the native JIT, with independent stack/return-address regressions.

- Add a bounded DSP DMA compatibility aperture at 0x4000-0x7fff: output produces zeros and input is discarded without touching DSP memory. Preserve host walks, circular offsets, list completion and status polling; other unmapped addresses remain rejected. Add transfer, isolation and completion regressions. This policy follows Symphony behavior within a narrower range and is not yet hardware-verified.

- Advance S/PDIF DMA descriptors on an independent 48 kHz virtual carrier clock, including completion interrupts, ring wrap and LVI resume, even when PCM is stopped or uses another rate. Avoid odd-descriptor stalls and unbounded time-gap arithmetic. Save the new clock state while retaining older-state loading; add synthetic pacing and reset regressions.

- Keep the ACI PCI interrupt asserted while another PCM, capture or S/PDIF source remains pending. Reevaluate pending interrupts when control enables change, honor FIFO-error enables, and initialize the S/PDIF bus master halted like the other streams. Add exhaustive shared-IRQ, acknowledgement and reset regressions.

- Execute register-relative BRA and conditional Bcc in the interpreter and native DSP JIT. Add independent checks for all condition codes and CCR values, current-PC targets, address wrap, preserved registers and single retirement at DO boundaries, plus interrupt and frame regressions.

- Execute both PC-relative address load (LRA) forms in the interpreter and native DSP JIT. Add independent current-PC, address-wrap, width, alias and flag-preservation checks, plus REP and deferred-flag coverage in CI.

- Execute immediate signed multiply-and-round (MPYRI) in the interpreter and native DSP JIT. Add an independent nearest-even oracle for signed products, scaling, halfway cases and flags, plus REP and rewritten-extension coverage in CI.

- Execute long-offset Y-memory MOVE instructions in the interpreter and native DSP JIT. Preserve 24-bit address wrap, control-register masks, raw stack stores and load side effects; add independent Y/X isolation and stack checks plus loop/interrupt regressions.

- Execute immediate logical right shifts natively and correct LSL #0 to clear carry and update N/Z/V instead of preserving stale flags. Add independent all-count and REP checks; encoded counts above the documented range have defined zero results/carry.

- Execute short-immediate OR and short/long-immediate EOR natively in the DSP JIT instead of treating them as undefined instructions. Add interpreter/disassembly support and independent result, flag and REP regressions for all short immediates and both accumulators.

- Reuse each DSP instruction's native classification throughout block and REP compilation, avoiding repeated opcode-name scans. Generated execution and interpreter fallback decisions are unchanged.

- Build the Intel macOS core on GitHub's Intel runner pool, so ARM64 runner shortages no longer block both macOS architectures. Apple Silicon builds continue using ARM64 runners.

- Fix recursive BQL acquisition when guest data watchpoints restart an instruction under the libretro frame owner. Preserve ownership while publishing the debug interrupt, and retain conditional acquisition for unowned callers. Add read/write restart regressions and an unconditional-lock negative control.

- Fix the shader-cache identity regression that stopped Linux and Wine CI with invalid generated C. Test the complete production identity helper and context-to-context driver/fallback refreshes while preserving renderer initialization behavior.

- DSP: detect every sign transition during arithmetic left shifts and set sticky L for overflow rather than discarded one bits. Fix interpreter/JIT ASL and shared NORM, DIV and shift-left/add-subtract flags. Add 9,600 independent cases and strengthen the bit-at-a-time shift oracle and production status readbacks.

- DSP: preserve carry through every NORM path in both interpreter and JIT, including no-op and REP iterations. Strengthen the independent status oracle and add 40 NORM-to-ADC result regressions so lost carry cannot silently affect following arithmetic.

- DSP: preserve the sign of negative accumulators in arithmetic right shifts in both interpreter and JIT, including immediate ASR, NORM and ADDR/SUBR. Clear upper SR bookkeeping bits on single-bit/combined arithmetic paths. Add 9,600 independent checks, strengthen the shift/NORM oracles and add a negative REP/DO production program.

- DSP: eliminate undefined C shifts and interpreter fallback for all immediate ASL/ASR counts. ASR zero copies with cleared carry; wide ASL uses explicit zero-result/carry behavior with discarded-bit sticky L. Preserve negative zero-count copies for deferred flags. Expand the shift regression to 107,520 boundaries and exercise zero/wide counts in REP.

- Skip fixed-slot scans when a drain has no queued disk completions, while retaining generic bottom-half progress. Ignore empty scatter spans on the Chihiro memory-backed path without issuing address-space transactions; retain nonempty offsets, errors and deferred callbacks.

- DSP: compile defined immediate-shift endpoints (ASL 0/56 and ASR 56-63) without fallback and clear upper SR bookkeeping bits after immediate arithmetic shifts, matching the interpreter. Add 97,280 regression boundaries with independent result/status checks and REP/DO production coverage.

- Reuse complete file-vector preflight through mapped reads, native fallback writes and EOF zero filling. Remove redundant per-span checks/scalar dispatch while preserving invalid-request rejection before any destination or file changes.

- DSP: compile accepted long-offset memory moves involving control registers and short-offset zero-width register fields without interpreter fallback. Preserve raw SSH stores without popping, stack/mode effects on loads and signed/wrapped addresses. Add 229,440 regression boundaries and a production program covering REP and deferred flags.

- DSP: compile status, stack and loop register bit operations without interpreter fallback. Preserve SSH pushes, BTST reads, carry and register masks; retire control changes before running subsequent code or REP iterations. Add 43,040 boundary checks and a production regression program.

- DSP: isolate the opcode decode cache per host thread so concurrent GP/EP decoding cannot pair one instruction with another instruction's handler. Add a two-million-decode collision regression that rejects the previous shared cache.

- Avoid clearing scratch bytes immediately overwritten by bulk partial writes into zero-filled QCOW2 clusters. Preserve the single-clear path for small patches/clusters and retain full data-before-metadata writes and failure behavior.

- Reuse completed IDE buffered-read requests and scratch buffers before completion callbacks start successor reads. Preserve deferred destination copying, error/orphan suppression and callback-close cleanup while reducing callback-chain scratch allocations.

- Consume contiguous QCOW2 memory-copy spans directly instead of staging them through the general multi-vector builder. Preserve compressed-read caching, partial-write workspaces, coalescing and destination bytes. Reduce small-copy cursor bookkeeping without changing payload copying or zero-fill.
- DSP: compile memory bit operations natively and leave compiled code when a peripheral callback loads new program words through DMA. Cover MOVEP/parallel stores and REP too; speculative decode no longer faults on words DMA has not populated. Add 179,600 regression boundaries, independent memory/status checks and DMA replacement programs.

- DSP: compile ANDI/ORI status-byte operations natively, preserving raw CCR/OMR masks and reselecting compiled code after MR scaling/loop changes. Add 81,920 regression boundaries, an independent status oracle and a production program.

- Borrow immutable mapped compressed QCOW2 input during synchronous decompression, avoiding compressed-input staging when the complete range is mapped. Keep the read fallback, writable-image behavior and decompressed cache. Writable HDDs keep their existing input path; no overall throughput gain is claimed.

- Exclude timed common-library wait APIs from the clockless build. Stop requesting 1 ms Windows timer resolution and probing high-resolution thread timers now that core device waits no longer use host deadlines.

- Drop the unused rtime sleep/timer-resolution implementation from the core. Compatibility locks yield directly to the scheduler; host-dated filename helpers are excluded from this build.

- Exclude unused host-clock/performance-counter helpers and deadline sleeps from the bundled support library. Remove unused timed QEMU condition-variable and semaphore APIs.

- Remove the unused Windows high-resolution polling timer. Polling now waits for notifications or checks readiness, without scheduling positive host-time delays.

- Dispatch queued idle callbacks without the legacy 10 ms host timeout; preserve their idle progress accounting.

- Remove the unused timed main-loop entry point; device waits use notifications without a host timeout.

- Timestamp USB captures with guest time, remove the unused compatibility sleep API and audit clock reads across the static Makefile source list.

- Yield instead of sleeping on character-device output retries, including attached UART logs.

- Drive remaining service clocks from frontend frame calls, independent of wall time and guest-state rewinds. Remove host clock calibration, timed GPU-report polling and polling busy-waits; future emulated deadlines no longer become host sleeps.

- Drive RTC and Chihiro calendars from guest virtual time with a fixed UTC epoch. Convert legacy RTC states at their saved calendar second and preserve virtual-clock phase in new states. Replace host-timed shader maintenance and Vulkan batching with work counts; remove wall-time diagnostic probes and time-based identifiers.

- Stop charging host GPU wait duration to the guest instruction clock. GPU and disk completion waits leave guest time unchanged. Remove the now redundant Deterministic Emulation option.

- DSP: compile DIV non-restoring division steps natively, preserving carry feedback, shift-specific V/L and unchanged E/U/N/Z. Add 50,688 regression boundaries, an independent result/status oracle and 24-step repeat programs, including zero divisors.

- DSP: compile NORM normalization natively, preserving flag-controlled shifts, sticky L and 16-bit Rn wrapping. REP publishes each iteration's flags before the next decision. Add 101,376 regression boundaries, an independent oracle and a production program.

- DSP: compile immediate MPYI multiplies natively, including signed/negated products and scaling-sensitive flags. Add 55,296 regression boundaries, an independent arithmetic/status oracle and a program that rewrites a cached multiply extension.

- DSP: compile program-memory/peripheral MOVEP transfers, preserving extra cycles, peripheral side effects and code invalidation during REP. Add 176,792 regression boundaries and two production programs, including a self-replacing two-word repeat body.

- DSP: compile peripheral MOVEP transfers involving control and reserved registers, preserving SSH pops, scaling/loop-count changes and halt/interrupt effects. Add 85,568 X-peripheral regression boundaries, DMA state comparisons and a production program.

- DSP: compile MOVEM program-memory transfers involving control and reserved registers, preserving SSH stack pops, scaling/count changes and self-modifying REP bodies. Add 163,968 regression boundaries and two production programs.

- DSP: complete native register MOVEC coverage and fix read-direction copies into SR, which could read the wrong source and apply write-direction semantics. Preserve raw width-masked copies and SSH pops, with 98,304 new regression boundaries and a production program.

- DSP: compile effective-address X/Y MOVEC control stores without interpreter fallback. Preserve address updates and SSH stack pops, including the destination across helper calls. Add 89,088 regression boundaries and a repeated-store program.


- Add an all-or-nothing two-span SPSC write as the queue prerequisite for borrowed shader states. Copy spans directly into plain or mirrored rings and publish once after both are complete; reject oversized or non-fitting records without a partial write. Existing queue callers and renderer behavior are unchanged.

- Return DMA descriptor storage before completion callbacks so successor transfers reuse it, reserve larger SG hints in one resize, and clear the owner cache on content close. Remove descriptor-cache TLS and fix the completion-reference leak when cancelling a mapping wait; guest payload mapping and copies are unchanged.


- Add per-lookup LRU key callbacks so borrowed shader-state spans can compare against and initialize owned cache entries without changing shared cache callbacks. Preserve normal lookup code generation, collision checks, recency and eviction behavior; renderer view integration remains pending.

- Add an allocation-free two-span XXH3 API as a prerequisite for borrowed shader-state views. Preserve existing hashes and callers; validate seeded, boundary and unaligned inputs across host scalar/SIMD backends. Renderer copy and queue behavior is unchanged.

- Extend shader-binding CPU probes to nine queue, handoff, rejection and unchanged-state paths, with a frozen copy baseline for detecting measurement variation before more copy changes. Renderer behavior is unchanged.

- Keep DMA/TRIM request-object reuse on the emulation owner instead of per-thread TLS and QEMU thread-exit notifiers. Preserve cache limits and reference counting; clear cached objects on content close and free late completions until another submission begins reuse.

- Reuse the selected shader-state digest for Vulkan binding-cache lookup, including dynamic siblings. Preserve complete state bytes, cache collision checks, queue/ahead decisions and clean-state behavior while avoiding duplicate hashing and the sibling copy-back.

- Reuse one completed IDE buffered-read request and its largest aligned scratch buffer on the emulation owner. Preserve error/cancellation copy suppression and callback lifetime; release the cache on content close, including close from a completing callback. Warm reads avoid repeated heap allocations without changing payload copying.

- Reuse the shader-module LRU lookup hash when adopting worker results on a cache miss. Preserve full-key collision checks and module ownership while avoiding a duplicate render-thread hash scan.

- DSP: compile short-address X/Y MOVEC control-register loads and stores, including stack-pop reads of SSH, scaling changes and repeated loop-count writes. Add 178,176 regression boundaries and a production-block fixture.
- Remove per-transfer AioContext storage and repeated context queries from IDE/ATAPI DMA. Check AddressSpace ownership with libretro-common at submission; fixed disk completions and the shared retry notifier continue on that owner. Preserve mapped transfers, overlap ordering and deferred completion.

- Hash each speculative shader-module key once and reuse the value for both the worker memo and completion record. Preserve cache checks, immutable module ownership, queue drops and state markers while removing duplicate CPU hashing.

- DSP: compile register-to-control MOVEC writes without interpreter fallback, preserving accumulator limiting, stack side effects and changes to scaling or REP counts. Add 170,496 regression boundaries and a repeated-control-write program.

- Build only geometry/vertex module keys during Vulkan prewarming, avoiding an unused fragment key. Preserve full shader lookup and worker keys, module-reference order and GPU compilation policy.

- Skip IDE restart bottom-half allocation and wakeup on ordinary VM resumes when no disk error needs retrying. Preserve deferred/coalesced retry handling for actual errors; avoid housekeeping work around save/load and reset.


- Prewarm Vulkan pre-rasterization libraries directly from their stage and render-pass inputs, avoiding temporary full shader bindings and pipeline keys. Preserve library identity, create info, module references and compilation policy.

- Retry DMA mappings through caller-owned registrations and one shared owner notifier instead of allocating a list entry and bottom half for every retry. Cancellation unlinks directly; preserve deferred owner callbacks, release publication and DSP ownership while leaving data mappings unchanged.

- Reset Vulkan pipeline-job metadata without clearing embedded keys that queued full jobs replace and other jobs do not use. Preserve cleared flags, pointers, results and worker publication while reducing CPU initialization.

- Build speculative Vulkan pipeline keys without copying draw-shader bytes that are immediately replaced. Preserve complete key bytes, hashing, worker-slot ownership and publication order while reducing CPU copying.

- Complete IDE TRIM through the fixed disk slots instead of allocating a one-use QEMU bottom half. Preserve deferred delivery and device guards; cancellation now handles empty descriptors and retains its error when the outstanding discard completes.

- Avoid clearing shader-state bytes immediately overwritten during Vulkan pipeline-key construction. Preserve every key byte and cache identity while reducing CPU memory writes; GPU state and compilation policy are unchanged.

- Copy the final contiguous slice of large host-cached BC1 volumes in one CPU operation instead of one per block. Preserve upload bytes, GPU commands, uncached traversal and other texture layouts; add a frozen-reference benchmark.

- Add a report-dispatch probe comparing production decisions with two fixture-only idle-polling candidates. Preserve renderer behavior while timings do not establish a consistent improvement across all paths.

- Publish stencil-write and depth-perspective control bits together after the existing surface update, reducing redundant register traffic while preserving final state and the depth-format update.

- Add a production uniform-refresh/cache probe for repeated and changing viewport writes, checking bound bytes and upload counts before considering dirty-marker changes. Rendering behavior is unchanged.

- Publish color-write-mask fields once only on change while preserving the pre-update surface write-enabled cache. Remove redundant atomic register traffic without changing color masks, dirty flags or surface-write history.

- Publish texture-palette and transform execution-mode register fields once only on a real change. Preserve palette addresses/context, mode/range bits and dirty flags while removing redundant atomic register traffic.

- Compose fog-color, light-control and color-material register fields locally and publish once only on change. Preserve final fields and dirty flags while removing redundant atomic register traffic in both renderers.

- Compose NV097 texture-format fields locally and publish the final register once on change, replacing nine atomic register stores per method. Preserve reserved bits and dirty-state behavior while omitting unchanged publications.

- Extend the BC1 CPU-loop benchmark to rectangular and just-below/above-threshold slices, checking byte parity and paired CPU/GPU timings without changing rendering behavior.

- Specialize large host-cached BC1 volume staging slices to hoist block-size decisions and slice-base arithmetic out of the block-copy loop. Retain smaller/BC3/uncached traversal and identical GPU upload work; add an incremental frozen-reference benchmark.

- Write host-cached BC volume staging one destination slice at a time for faster CPU preparation. Preserve the prior uncached traversal, exact GPU payload, upload command path and conservative direct-upload policy; add a frozen-reference memory-aware benchmark.

- Withdraw grouped/strided native BC volume direct-upload expansions after cached-memory benchmarks showed CPU and GPU regressions. Retain already-ordered direct layouts and keep experimental copy routes confined to a reproducible byte-checked microbenchmark.

- Use the coalesced final-plane region count for native BC volume direct-upload eligibility. Layouts newly fitting one 64-region batch skip CPU rearrangement/staging; larger layouts retain their fallback.

- Coalesce the final single-slice native BC volume group into one whole-plane copy region. Reduce submitted regions while preserving direct-upload eligibility, byte layout, ownership and staging fallbacks.

- Upload taller native BC volume grids directly using strided block-column regions when they fit one 64-region batch. Choose the smaller grouped-block/strided-column representation and retain prior direct routes and larger-layout staging fallback.

- Upload compact multi-row native BC volumes directly from imported RAM when grouped XY/Z block regions fit one 64-region batch. Avoid CPU block rearrangement and staging while retaining narrow-column copies and larger-layout fallbacks.

- Prevent upscaled 2D atlas-edge lines such as Ninja Gaiden Black's equipment-menu seams while retaining linear filtering. Eligible depth-disabled, flat screen rectangles clamp UVs to the native pixel-center range and reuse constant depth instead of reconstructing its plane. Native resolution and depth-tested shader paths keep their existing keys and code; no extra draw, texture fetch, buffer or readback is added.

- Upload wider single-row BC volumes directly from imported RAM when all grouped block copies fit one 64-region batch. Avoid their CPU reorder/staging copy while retaining prior narrow routes and larger-layout fallbacks.

- Extend the Vulkan depth-texture GPU oracle to reuse input/output buffers for two distinct packs in one submission, retaining both results without an inter-chain CPU wait. Runtime rendering behavior is unchanged.

- Add a real-device oracle for Vulkan depth-to-texture pack dependencies, comparing the production barrier/dispatch segment with readback packing across native/doubled grids and partial stencil words. Runtime rendering behavior is unchanged.

- Batch Vulkan index, inline-vertex and uniform staging visibility into one barrier call after their copies. Preserve non-coherent flushes, per-buffer byte/access ranges, both uniform shader consumers and empty-buffer omission.

- Poll the newest Vulkan auxiliary fence first during cleanup, retiring a fully completed queue with one status query. Preserve FIFO partial completion, ring/RAM ownership release and open recordings without adding a CPU wait.

- Batch Vulkan depth-to-texture pack input/output barriers into one pre-dispatch and one post-dispatch call. Preserve per-buffer ranges, access/stage masks, dispatch ordering and the separate D16 transfer route.

- Bound Vulkan depth-to-texture output reuse to packed shader words and the final texture-copy payload; scope D16 transfer visibility to its copied input. Preserve aligned shader-input dependencies, GPU copies and completion behavior.

- Include the final shader-read stencil word in Vulkan depth-to-texture input capacity and bound pack-input visibility/reuse barriers to that aligned plane range. Preserve native/scaled extent selection and GPU-only conversion.

- Limit native color-to-linear-texture transfer-buffer barriers to the packed pixel payload. Preserve the GPU-only reinterpretation, native downscale scratch ordering, snapshot copy and buffer reuse dependencies.

- Bound Vulkan scanout background upload visibility to the scanout frame and source reuse to the accumulated dirty-rectangle/staging source envelope. Preserve one recording, per-rectangle RAM ownership, pitched copies and asynchronous submission without an extra rectangle pass.

- Scope Vulkan surface upload source reuse after buffer-to-image copies to the actual pitched/staged/ring slice or aligned unpacked depth planes. Apply the same ranges to direct-image and scratch-image routes without changing their copy or completion policies.

- Batch Vulkan depth-unpack input/output dependencies into paired pre-dispatch and post-dispatch calls, reducing this upload section from five barrier calls to three. Preserve source reuse, per-buffer ranges, stage masks and GPU conversion ordering.

- Limit Vulkan depth-upload packed input barriers to the native packed payload and source reuse to the actual staged/imported pitched span and offset. Preserve scaled aligned unpacked output dependencies and the GPU conversion path.

- Scope Vulkan image-to-buffer readback reuse barriers to aligned depth/stencil planes or the actual color/D16 destination span, including pitch and ring/RAM offsets. Exclude unused buffer space and trailing row padding while preserving ordering and host waits.

- Limit Vulkan staging readback host visibility to the surface payload instead of the whole buffer. Preserve compute/transfer producer selection, completion waits and non-coherent cache invalidation.

- Batch Vulkan depth-pack input reuse, transfer-result visibility and fallback staging reuse into one post-dispatch barrier call. Retain input-only dependencies for fused, direct-host and shader-swizzle routes; preserve copies and host completion waits.

- Combine Vulkan depth-pack input visibility and output reuse into one pre-dispatch barrier call for non-fused packing. Preserve each buffer's access/range and mapped-host ordering; fused packing retains an input-only dependency.

- Scope Vulkan depth-pack input reuse barriers to the aligned scaled depth/stencil planes, including the final stencil word. Native-size packed output still retains the full scaled input dependency; fused, direct-host and transfer fallbacks keep their completion policies.

- Scope packed-depth output reuse and fallback-transfer barriers to the packed result instead of whole Vulkan compute/readback buffers. Preserve the separate aligned depth/stencil input-plane dependencies and all required host completion waits.

- Scope Vulkan unswizzle input barriers to the texture's enclosing 32-bit words and, when needed, a separate palette range. Avoid whole-RAM source barriers while preserving partial-word reads, GPU/host visibility and output-ring reuse ordering.

- Scope direct Vulkan texture/surface upload source barriers to their imported-RAM spans instead of all RAM, preserving host/GPU write visibility and ownership. Texture batches cover their selected direct levels; scanout background batches retain their existing whole-buffer scope.

- Reuse batched image-layout transitions for ordinary Vulkan color surface-to-texture copies, reducing their barrier API calls from four to two. Keep snapshot copies and source restoration intact; depth, byte reinterpretation and borrowed surfaces retain their separate paths.

- Combine Vulkan cubemap destination transitions with the existing source barrier batches, using two barrier API calls total around a nonempty face refresh. Preserve all source dependencies, destination transfer visibility and the transition-only scaled-RAM path.

- Batch Vulkan cubemap source-layout transitions around face copies, reducing source-barrier API calls to one before and one after the selected copies. Preserve sampled/attachment dependencies, deduplicate shared source images and retain the single-surface path.

- Add a real-device Vulkan byte oracle for mixed-cubemap face refreshes and image replacement, covering native/scaled layout states, preserved old-image bytes and empty-recording suppression.

- Retain the validated RAM-face hash when Vulkan mixed-cube copy-on-write restores unchanged RAM after a GPU-only update. Avoid a later redundant RAM upload, and rehash immediately when the GPU/RAM face mask changes, including within the same frame.

- Hash only RAM-backed faces for Vulkan mixed cubemaps. GPU faces retain draw-stamp identity, avoiding CPU reads of stale guest bytes and RAM-face refreshes caused only by changes beneath GPU-backed faces. Keep face positions and the source mask in the content identity.

- Skip empty Vulkan cubemap refresh recordings and layout round trips when every GPU face is current and the texture is already shader-readable. Keep metadata current and retain the final shader-read transition after scaled RAM blits, even when no GPU face copy is needed.

- Preserve GPU-face provenance when an in-place Vulkan mixed-cubemap upload refreshes only RAM faces. Avoid recopying unchanged GPU faces at native and scaled sizes; fresh/copy-on-write images still rebuild all required faces and changed sources retain their copy path.

- Cache successful Vulkan S3TC storage-image capability queries per renderer and creation-parameter tuple. Avoid repeated driver queries during texture setup while rechecking each image's limits; failed queries remain retryable and cache storage is bounded.

- Reuse newest-first draw completion polling during Vulkan image-allocation recovery. Skip redundant older-fence queries when the newest submission is complete while preserving partial completion, deferred slot cleanup and binding-safe resource reclamation.

- Order Vulkan unswizzle shader reads after earlier GPU writes into imported RAM, including palette data. Keep the output-ring transfer-read dependency and direct GPU conversion path without adding a CPU completion wait.

- Make prior GPU writes into imported RAM visible to direct Vulkan texture/surface upload transfers. Keep staging submission visibility unchanged and preserve the direct path without adding CPU waits or snapshots.

- Order direct Vulkan overlay reads after earlier GPU writes into imported RAM as well as host writes. Preserve the zero-staging path with a GPU memory dependency instead of a CPU wait; staged snapshots retain their existing host-only dependency.

- Bind Vulkan staged S3TC decode input per level instead of exposing the entire packed snapshot in every descriptor. Retain GPU decoding when individual aligned level windows fit the device range limit even if the full mip/cube snapshot does not, avoiding CPU RGBA decoding and larger uploads.

- Give each Vulkan S3TC decode level its own aligned imported-RAM descriptor window. Avoid compressed staging copies caused solely by gaps between cubemap faces or selected levels while retaining per-level bounds, ownership and descriptor-slot retirement.

- Bind aligned source windows for Vulkan S3TC image decoding, allowing selected compressed levels to read imported RAM directly even when the complete RAM buffer exceeds the descriptor-range limit. Preserve per-level ownership, GPU-write barriers and staging for oversized or unaligned level spans.

- Bind only the active packed-frame range for staged Vulkan overlay conversion, with descriptor-aligned staging allocation. Keep GPU conversion available when a large staging buffer exceeds the device descriptor-range limit but the frame fits, avoiding the CPU RGBA conversion/upload fallback.

- Bind aligned per-frame storage-buffer windows for direct Vulkan YUY2 overlays. Keep frames in imported RAM even when the complete RAM buffer exceeds the descriptor-range limit; cache each auxiliary slot's descriptor offset/range and retain exact RAM ownership and staging fallback.

- Read padded YUY2 overlay rows directly from imported RAM with a shader row stride. Avoid CPU row packing for word-aligned pitches, claim only through the final active YUY2 pair, and retain staging for unaligned strides and unsupported source ranges.

- Convert tightly packed, aligned YUY2 overlays directly from imported guest RAM on Vulkan, avoiding the CPU staging snapshot and its flush. Keep source ownership until auxiliary completion and retain staging for pitched, misaligned, unavailable or oversized imported buffers.

- Upload native BC compressed volumes with a single block row up to 16 texels wide directly from imported RAM. Copy contiguous block/slice groups without CPU rearrangement or staging-ring copies; wider layouts and unavailable/misaligned imported buffers retain staging.

- Skip Vulkan depth/stencil uploads immediately replaced by a complete attachment clear, avoiding RAM conversion, transfer work and upload-ordering submissions. Depth-only formats require a full Z clear; packed depth/stencil formats require both aspects. Partial clears, forced uploads, clipping and antialiasing retain the upload path.

- Poll the newest pending Vulkan draw submission first when checking completion. Its signaled fence proves earlier same-queue work complete, avoiding redundant driver queries while retaining partial retirement and recording-safe cleanup.

- Under Vulkan upload-ring pressure, wait directly for the first submission owning the full ring and retire covered earlier work in FIFO order. Avoid separate fence queries/waits for unrelated ring users and skip futile waits when only the open recording owns ring space.

- Track draw references per Vulkan texture image so copy-on-write replacements do not inherit the retired image's upload-ordering requirement. Skip redundant recording submissions for unreferenced replacement images while preserving deferred retirement, descriptor sequence changes and ordering once the new image is drawn.

- Use aligned depth/stencil plane footprints for Vulkan readback batching and buffer capacity instead of eight bytes per scaled pixel. Keep direct readbacks in the open batch when their actual storage fits, avoiding unnecessary batch flushes and paired-buffer growth while retaining host visibility and completion waits.

- End direct linear Vulkan texture-upload spans at the last active texel instead of unused final-row pitch padding. Narrow imported-RAM ownership claims and transfer bounds while retaining row pitch, full texture keys, dirty tracking and existing staging fallback.

- Let single-axis packed depth/stencil readbacks fall back to a direct Vulkan transfer into imported RAM when packed/fused shader routes are unavailable. Skip the intermediate swizzle ring and fallback swizzle kernel while preserving existing zero-copy shader routes and CPU completion barriers.

- Use the actual aligned depth/stencil output footprint for Vulkan depth-upload capacity and barriers. Include the stencil alignment gap and complete final shader-written word, fixing short synchronization ranges for small surfaces and avoiding oversized eight-byte-per-pixel growth requests.

- Upload aligned native BC1/BC2/BC3 volume levels one block wide directly from imported Vulkan VRAM. Bounded per-slice copy regions express the Xbox slice-group stride, eliminating CPU block reordering and staging allocation for eligible narrow levels; wider, unaligned and non-imported layouts retain their fallback.

- Read eligible single-axis swizzled native color and D16 surfaces directly into imported Vulkan RAM, skipping the temporary output ring and swizzle dispatch. Preserve packed depth/stencil routing, CPU visibility barriers and immediate/batched completion waits.

- Upload eligible single-axis swizzled color and depth surfaces directly from imported Vulkan VRAM. Their canonical tight rows are already in linear order, so surface uploads skip GPU unswizzling or CPU staging while retaining packed depth unpacking, RAM ownership claims and alignment fallbacks.

- Upload unconverted swizzled texture levels directly from imported Vulkan VRAM when only one axis has more than one texel. Their Morton order is already linear, so thin levels and mip tails skip the unswizzle dispatch, output ring and CPU staging copy; unaligned, non-imported and conversion cases keep their fallbacks.

- Size Vulkan depth-sampling conversion buffers after selecting the native or scaled transfer extent, using the actual depth/stencil planes and output bytes. Avoid unnecessary buffer growth and its GPU drain at high scales, and include stencil-plane alignment for small images.

- Keep eligible RGB565 render-target views as linear ARGB/XRGB textures on the Vulkan GPU, and support linear Y8, AY8 and A8 byte views of native ARGB/RGB565 surfaces. Match active row bytes across 8/16/32-bit views without CPU readback or reupload; retain native-format, dirty-overlap, pitch, capacity and scaling checks.

- Keep linear XRGB1555, ARGB4444, G8B8 and A8Y8 views of eligible ARGB render targets on the Vulkan GPU. Accept matching padded guest pitches without copying padding or waiting for CPU readback, and check transfer capacity against active pixels. Add an opt-in real-device transfer oracle covering formats, scaling, row padding and repeated updates.

- Keep eligible ARGB render-target to linear ARGB1555 texture reinterpretation on the Vulkan GPU, avoiding the surface readback, CPU wait and texture reupload. Preserve overlap, layout and transfer-capacity fallbacks.

- Dispatch deferred disk completions directly from fixed owner-thread slots, removing per-drive bottom-half allocations and per-request atomic queue/notification work. Preserve cancellation, nested drains, DSP ownership and next-pass submission deferral; retain native positional/vectored and mapped disk I/O. Generic AIO remains for other users.

- Apply the game's RGB gamma ramp in OpenGL and Vulkan after video overlay composition. Brightness settings and fades now affect the displayed image automatically, including palette-only updates. Neutral ramps preserve existing output; no extra rendering pass, GPU readback or game-shader variants are added.

- Preserve serial voice-list order when an APU frame repeats a voice handle, preventing parallel workers from racing that voice's filter, envelope and resampler state. Unique-voice layouts keep the existing parallel scheduler.
- Accelerate directed-rounding SSE add/subtract/multiply on x86-64 for bounded normal operands and signed zero, preserving guest inexact flags and host MXCSR. Batch packed values in 128-bit groups without intermediate data buffers. Keep SoftFloat for unsafe inputs and preserve the existing round-to-nearest CPU Boost behavior.
- Extend clean Vulkan vertex snapshots in either arena by copying only their new suffix, preserving reuse after arena spill or command-slot rotation without duplicating the valid prefix.
- Use safe unused space in the second Vulkan vertex-snapshot arena before falling back to synchronous settlement when the active arena fills. No additional buffer or intermediary copy is allocated.
- Stream shader-seed replacements through libretro-common atomic-file primitives instead of assembling a whole-file byte array. Borrow preserved sections while writing the temporary file, unmap before commit, and retain exact section order, valid-prefix behavior and failure cleanup. Reject overflowing malformed section sizes before reading.


- Stop forcing Vulkan vertex-snapshot submissions and GPU waits at the 75% arena threshold. Recycle only already-completed arenas with no current draw references; otherwise use the remaining safe capacity.
- Recover Vulkan image allocations that exceed or fragment the startup reservation instead of treating its fixed capacity as a fatal out-of-memory limit. Reclaim completed images before overflow allocation, preserve in-flight resources and release empty overflow blocks; normal reuse and startup buffer backing remain unchanged.

- Roll back the recent fragment-key canonicalization and texture-program dirty-check optimizations after reported shader-compilation stutter. Restore existing cached/seeded shader identities while retaining earlier rendering fixes and helper-emission improvements.

- Defer shader-seed merge payload copies until a new record requires a write. Keep small borrowed references during deduplication, then copy accepted records into one exact-sized merge buffer; unchanged seeds avoid that payload allocation entirely. Preserve order, caps and unmap-before-write ownership.


- Keep the bound GL/Vulkan shader when SHADERCTL or SHADERPROG writes change only ignored bits, or restore the same live fields before drawing. Share key masks with the dirty check; preserve live-field invalidation and dynamic siblings without new snapshots or GPU work.


- Reuse known Vulkan submission completion at eager-submit and deferred-flip readiness checks, avoiding redundant driver queries without postponing slot retirement or adding frame buffering.
- Use native x86-64 SSE square root for positive normal inputs and signed zero under all four guest rounding modes, preserving inexact flags and the caller's MXCSR. Batch packed inputs in 128-bit groups; avoid state switching when matching rounding and sticky flags make it safe. Isolate the remaining SoftFloat square-root shortcuts from host rounding/flushing settings too.
- Stop LRU flushes once the final active entry is evicted and its list updates are complete. Avoid scanning empty later hash bins while preserving eviction eligibility, callback order and free-node order.

- Avoid redundant Vulkan fence-status queries during routine retirement when submission completion is already proved, while preserving slot cleanup and GPU resource ownership.
- Reuse fragment shader keys across ignored combiner-control bits. Preserve stage count, MUX selection and per-stage constant flags; dynamic combiner uniforms still receive the complete guest register.


- Keep idle GL/Vulkan query retirement responsive to frame, reset and shutdown requests by polling availability between interruptible libretro-common eventcount parks instead of waiting inside the graphics driver.
- Reuse fragment shader keys across ignored upper SHADERPROG bits. Preserve all four five-bit texture modes and existing shader/cache formats.

- Stop LRU active visits after the entry-time active count, avoiding inactive free-node suffix scans in texture dirty tracking and shader seed collection. Preserve recency/callback order and current-node eviction without extra storage or allocations.

- Reuse fragment shader keys across ignored SHADERCTL bits. Preserve all dot-mapping and stage-input selectors consumed by the generator, without changing shaders or cache formats.

- Reuse fragment shader keys across unused shadow-comparison functions and skip the unused shadow-control register read. Preserve all comparisons for active PROJECT2D/PROJECT3D shadow stages.

- Skip clearing the unused GL geometry-module key payload for states that need no geometry stage. Keep its zero kind tag and byte-identical vertex/fragment keys; geometry-stage states retain full key initialization.

- Reuse fragment shader keys across unused clip-plane comparison settings. Preserve every active clip comparison, including stages without an enabled texture sampler, and skip unused clip-register reads.


- Compare ordinary COMISS/UCOMISS and COMISD/UCOMISD inputs directly by their IEEE bit encodings, avoiding the general SoftFloat comparison call. Preserve signed-zero equality and all guest status flags; NaNs and subnormal inputs retain the original exceptional path, independently of CPU Boost and host FP mode.
- Reset dynamic line-width metadata when initializing Vulkan pipeline-cache entries. Fresh or recycled clear-pipeline nodes no longer inherit a prior line pipeline's flag or uninitialized allocation bytes, avoiding incorrect line-width state emission. No key/cache format changes.
- Reuse fragment shader keys across unused convolution-kernel settings in shadow and non-PROJECT2D texture stages. Active convolution and generated shader code remain unchanged.


- Load GL shader seed states before stored module keys, copying module keys only when no usable state array exists. Avoid allocating and copying the key array that state-based sibling rebuilding immediately discards; preserve module-only fallback and local-first contents.

- Specialize TCG translation-block hash lookups at their call sites, removing generic hash-reader dispatch and indirect comparison calls on uncontended misses. Preserve atomic publication, sequence-lock retries and RCU reclamation; keep the primary jump-cache hit path separate.
- Add a standalone paired fragment-compiler benchmark with uninstrumented timing, separate allocation profiling and uniform-layout checks. It measures compiler work without adding emulator diagnostics or runtime overhead.


- Reject stale Vulkan static vertex-input pipelines when the active attribute list shrinks. Check the existing zeroed key tail before accepting a matching prefix, including transitions to no attributes. Dynamic vertex-input devices retain their current reuse path; no key or pipeline-cache format changes.
- Preserve complete seed state/key representations with explicit byte copies when compacting or collecting them, including padding used by byte-hashed keys.

- Avoid zero-filling the GL seed module-key destination array before copying complete accepted keys. Keep deterministic temporary-key initialization and the populated-count boundary, removing redundant startup initialization without changing key bytes or ordering.

- Reuse the bound Vulkan pipeline when register writes change only dynamic or unused key bits. Share the key register projection with the dirty check, avoiding repeated key construction, hashing and cache lookup while preserving dynamic-state updates and existing PSO keys.
- Compact GL shader-seed sibling states in their existing owned array. Remove the second state-array allocation and per-input stack copy while preserving canonicalization, hash deduplication and output order; unchanged positions need no whole-state copy.

- Emit signed-value and cube-coordinate shader helpers only when needed, including dot-mapping and bump dependencies. Remove an unused inverse helper while preserving depth arithmetic and existing shader cache keys.

- Remove the extra scanout-rectangle size pass from Vulkan background uploads. Compute fallback staging offsets while copying each rectangle, and omit packed-staging accounting on the direct guest-RAM path. Transfer regions, byte ownership and synchronization are preserved.
- Avoid clearing GL disk-result records before overwriting their state and metadata. Keep binary ownership initialization and libretro-common MPSC publication unchanged, removing redundant startup-cache memory writes.

- Remove the explicit GPU drain from Vulkan scanout-mode cache eviction. Reuse only backgrounds whose upload and display work has completed, within the existing eight-mode/32 MiB cache limits. When no safe reservation exists, retain the published image and retry the requested mode without allocating extra images or adding a frame queue.
- Emit only dot-mapping shader helpers referenced by active texture stages, sharing repeated mappings and preserving reflection look-ahead dependencies. Newly generated ordinary shaders have smaller source and SPIR-V modules; existing cache keys remain valid.

- Track populated jump-cache groups in 256 bytes of preallocated atomic metadata. Full flushes clear only groups touched by insertion or promotion, retaining atomic pointer invalidation without adding checks to successful lookups or allocating during emulation.

- Copy cached GL shader state directly from its mapped file into the disk-result owner, avoiding a whole-state stack intermediate. Complete the copy before the mapping-limit fallback can release the file; cache format and publication order are unchanged.

- Drain Vulkan display synchronization at teardown through the newest pending submission first, avoiding repeated waits on older completed display fences. Preserve per-slot resets and fence/semaphore destruction; per-frame presentation still polls without waiting. Necessary teardown completion still waits.
- Compare GL shader-module cache keys directly in their mapped files instead of copying each key to a temporary. Keep owned key copies for prewarming after unmapping, with unchanged cache format and validation.

- Omit unused convolution tables from generated fragment shaders. Ordinary shaders have smaller source and SPIR-V modules; convolution stages share one table pair. Existing shader cache keys remain valid.


- Keep the direct index shift for Vulkan ready queues of 32 entries or fewer; it copies less than amortized window compaction, including zero shifted indices for a single entry.

- Adopt the oldest ready Vulkan shader module by advancing the existing index window, avoiding an active-index shift on each FIFO hit. Preserve remaining module order, free-slot uniqueness and reference ownership without extra storage.

- Complete Vulkan synchronous readbacks through the shared newest-fence drain. Wait once for the readback submission instead of separately waiting on older uploads; keep FIFO resource retirement and reset the now-empty staging rings for reuse. Required readback completion still waits.
- Skip the free-node search when an LRU cache is full, proceeding directly to the existing eligible-victim search. Return immediately from empty eviction, flush and active-visit operations using the existing counts; preserve ordering, callbacks and ownership without extra storage.


- Keep convolution-filter texel spacing fixed after projective texture-coordinate division in GL and Vulkan. Prevent the blur footprint from shrinking or growing with Q, using the existing nine reads and kernel weights.


- Combine independent SSE rounding/flush eligibility checks into one mode predicate before native arithmetic. Preserve CPU Boost, host-MXCSR tracking and all software fallback conditions while removing two conditional branches from the inspected Win64 native helper path.

- Drain Vulkan auxiliary uploads with one newest-submission fence wait instead of waiting on each pending slot. Release completed ownership and staging ranges in FIFO order, preserving any open recording. No buffers, copies, PSOs or locks are added; necessary drains still wait.
- Avoid rewriting LRU cache links when a hit already leads the global recency list or its hash bin. Preserve comparison callbacks, allocation/eviction behavior and exact cache ordering without extra storage.

- Add GPU regression coverage for signed G8B8 mip filtering near texel boundaries, checking lower clamps, addressing, mixed filters and mip tails against an independent model. This is test-only coverage.


- Drain Vulkan command slots with at most one fence wait, using the latest pending submission on their shared queue. Skip the wait when retirement is already proved; preserve ownership cleanup and timestamps after completion. Actual unfinished drains still wait.

- Keep the shader-worker regression fixture on the production ready-index window, adoption and clear helpers so CI continues checking exact FIFO order and source ownership after compaction changes.

- Keep signed G8B8 bump/color gathers aligned with their interpolation weights near texel boundaries. This prevents host coordinate rounding from selecting the wrong neighboring block, without extra texture reads or CPU/GPU synchronization.


- Inline the Xbox translation-block state calculation in the dispatcher and indirect-branch lookup. Keep one shared calculation and the generic target hook, avoiding the out-of-line state-return call without changing lookup keys or debug policy.

- Reuse Vulkan retirement serials during command-slot reclamation. When allocation retries already proved a submission complete, skip its redundant fence wait while preserving normal ownership, garbage and timestamp cleanup. Unfinished submissions keep their existing wait policy.

- Reduce floating-depth bilinear shader reads from four samples to one unfiltered gather in GL and Vulkan, preserving decode-before-filter results without extra CPU/GPU synchronization.


- Amortize Vulkan shader-ready cache index compaction with a small sliding window, preserving oldest-first eviction and module reference ownership. Keep miss scans contiguous and outline successful-take bookkeeping; module capacity is unchanged.

- Skip CPU lookup and thread-identity checks when DSP guards are already retired. Use an atomic inactive flag so external borrowers keep the fast path without touching CPU-owned callback/TLB state.

- Retire a completed Vulkan command slot when eager submission has already proved its fence ready. The following draw reuses that result instead of calling a fence wait again; existing GPU-RAM ownership, deferred destruction and timestamp retirement still run exactly once.
- Run fixed-frame GPU regression oracles with deterministic guest time so slow software rendering cannot shift pixel checks or leave signed-texture probes unfinished. Preserve exact pixel expectations and normal-mode wait-accounting tests.

- Defer Vulkan FIFO progress at a flip when the next command slot is still in flight. Poll retirement from the existing owner dispatch instead of entering the next draw and waiting for that slot; keep display and frame-sized audio progressing without extra buffers, copies or a frame queue. Mid-method resource and demand-readback waits remain separate work.

- Reuse the proven CPU owner within nested DSP ownership scopes instead of repeating CPU lookup and thread identity checks for each nested memory/device callback. Retain outer-scope validation and external RAM leases.

- Update standalone regression fixtures for DSP callback scopes, RAM loans, TLB victim tracking and sparse GL uploads. Check ownership at callback dispatch, DMA borrowing and GPU fence retirement.

- Run GP on the CPU owner while a guarded EP worker executes its audio tick. Shared RAM and imported GPU ranges retain ownership through completion, with inline fallback for incompatible access; audio producer handoffs, save/load and unload remain ordered. Reuse the existing mix buffer without staging copies or per-tick allocations. NGB throughput remains close to the inline path, with a small measured tradeoff; further dispatcher work remains.

- Decode NV2A floating 16-bit depth texels on the GPU before shadow filtering/comparison in GL and Vulkan. Keep native surface copies separate from encoded RAM, including CPU-overwrite transitions, without adding GPU readbacks or conversion passes.


- Convert Vulkan YUY2 video overlays one pixel pair per compute invocation, sharing packed reads and chroma arithmetic. Preserve integer color output, odd final pixels, captured staging snapshots and CPU fallback.


- Replace OpenGL flip completion waits with deferred fence retirement. Keep subsequent FIFO methods behind a pending flip while the frontend continues, and read cost queries only after their frame fence completes. No new image copies, shader variants, locks or frame queue.
- Assemble Chihiro JVS replies directly into the caller buffer, removing the intermediate framed-response buffer and copy. Truncated prefixes, checksums, escaping ownership and command side effects are preserved.

- Initialize only the optional second-page pointer when preparing x86 block accesses instead of clearing metadata that is immediately overwritten. Preserve probing/coalescing and avoid adjacency arithmetic on a null first mapping.

- Correct x86 block-access direct-pointer checks at page splits: prevent unsigned width underflow and require a real second-page host mapping. Crossing or MMIO accesses retain the MMU slow path instead of using an invalid direct pointer.

- Reuse the page descriptor already resolved by small CPU-store invalidation during collection, avoiding its immediate repeat lookup while preserving precise-SMC return addresses and additional page locks.

- Walk already-collected page descriptors during physical-range invalidation, avoiding a second page-table scan while keeping additional TB pages locked and outside the invalidation targets.

- Reuse known invalidation-page descriptors and avoid recollecting the current locked page while visiting its translation blocks. Distinct physical pages, instruction offsets and sorted lock retries are preserved.

- Avoid binary search for appended/repeated-tail invalidation pages and skip zero-length array moves. Out-of-order insertion and existing sorted page-lock retries are preserved.

- Fetch 16/32-bit instruction operands directly from the mapped first translation page, preserving aligned atomic reads, byte swapping and existing page-crossing/MMIO handling.
- Fixed 16-bit depth textures now retain min/mag filtering at mip zero in Vulkan, correcting affected shadow comparisons, including Force LOD0, without shader readbacks or waits.


- Fetch opcode and prefix bytes directly from the already-mapped first translation page, avoiding the general page-crossing loader call on that path. Second-page, MMIO and fault handling remain unchanged.

- Reuse the TLB-resolved RAM address for CPU Boost unchanged-store checks instead of looking up the same RAM block again. Dirty tracking, watchpoints and invalidation decisions are preserved.

- Compose OpenGL display images on the renderer context and hand them over through owned mailbox slots, removing the CPU frame-end acknowledgement wait without adding an image-copy pass. Restore the frontend GL context after renderer setup and order display-slot reuse with GPU fences.
- Vulkan color volumes with stored mip chains now preserve min/mag filtering when sampling is restricted to mip zero, including Force LOD0; lower mip data and volume layout stay intact.


- Reduce CPU Boost unchanged-store comparison work with exact-width scalar reads, preserving unaligned accesses, page boundaries and invalidation decisions. No additional host CPU instruction requirements.

- Remove the unused multi-threaded TCG selector and configuration path that startup always overrode. Initialize one translator explicitly and retain the existing Xbox CPU limit; translation behavior and cache controls are unchanged.
- Single-level Vulkan color volumes now preserve minification versus magnification filtering at mip zero, including Force LOD0, without adding GPU readbacks or waits.


- Remove redundant mutexes from TCG region allocation and host-code indexing under the core's serialized vCPU/safe-work ownership. Enforce one translator/region and retain existing block recycling, fault/unwind lookup and flush behavior; jump/page synchronization is unchanged.
- Vulkan color cubemaps now retain min/mag filtering at mip zero, including Force LOD0, while keeping lower mips unread and the cube layout intact.


- Bypass generic chardev write locking for the default unlogged null UART sinks, which discard bytes without shared mutable state. Logged sinks and real backends retain their existing write/retry/error behavior.

- Use the resolved OpenGL image dimensions directly during presentation, removing two texture-size driver queries and their temporary texture binding on every displayed frame.
- Remove QEMU block-accounting telemetry, latency histograms and timed averages from IDE/ATAPI I/O, including their mutex-protected counters and per-request clock reads. Retain save-state HDD-change detection with a small retro_atomic write-completion counter; disk errors, DMA/PIO completion and state format are preserved.

- Remove the CPU frame-end acknowledgement wait for shared-device Vulkan. Present the latest safely published image, repeating the previous image when needed, without adding a queued frame or changing audio cadence.
- Reuse captured Vulkan texture-key shape, source/palette offsets and cube face spans during RAM staging and GPU S3TC upload, avoiding repeated register/DMA decoding and cube mip-span walks. Pixel-copy behavior is unchanged.

- Protect Vulkan images held by the frontend or being acquired without waiting locks. Keep the previous image held through presentation, and retire resized images by GPU submission completion rather than frame age. Defer when retirement storage is full instead of destroying a potentially live image.
- Skip unused palette DMA resolution during non-indexed Vulkan texture staging, avoiding redundant descriptor work and validation of palette state those formats never read. Indexed texture uploads are unchanged.
- Vulkan mip-filtered 2D color textures now preserve min/mag selection at LOD0, including single-level images, guest clamps and Force LOD0, without reading lower mips.


- Load both OpenGL shader-seed sections from one local mapping and one embedded-dictionary inflation, copying local/embedded records directly into their final arrays instead of temporary duplicated arrays and reallocations. Seed ordering and file format are unchanged.

- Upload eligible linear depth/stencil surfaces from imported guest RAM directly into the GPU unpack input, avoiding the CPU staging reservation/copy. Padded rows use bounded GPU-copy batches; swizzled/unimported/misaligned inputs retain staging.

- Keep short OpenGL visibility-query lists inside pooled report objects and transfer those objects directly to the report queue, removing per-report query-array allocation for up to eight intervals; long lists grow geometrically and all lists release on clear/completion/teardown.
- Vulkan now preserves different minification and magnification filters for nonmip 2D color textures, keeping reads on the base level even when the image has a mip chain.


- Avoid waiting for a busy Vulkan display command-buffer slot during gameplay. Keep the previous image published and retry on a later scanout check, including display-mode-only changes, without allocating another frame slot. Shutdown draining remains unchanged.

- Flip GL client readback rows in place on SSE2 x86 CPUs without AVX2, removing the temporary-row allocation and extra row copy while retaining the fallback for other CPUs.

- Defer maximum-size inline vertex arrays until an attribute first varies, avoiding sixteen startup allocation requests totaling about 128 MiB while reusing each array across later batches.

- Upload only a few dirty page runs for large OpenGL vertex spans, retaining bulk uploads for dense/fragmented changes and private stale tracking when surfaces consume shared dirty bits.
- Linear textures now consistently use one stored level, preventing Vulkan upload assertions and incorrect signed G8B8 filtering when mip-count or clamp fields are stale.


- Skip per-page inspection of wholly clean or dirty bitmap chunks during display dirty-run collection, preserving concurrent-write and clipped-range behavior.
- Fixed signed bump filtering and Vulkan min/mag selection when linear G8B8 textures request mip filters, matching their single-level storage.

- Reduce Vulkan driver calls for fallback S3TC mipmaps and cube faces by publishing their descriptors together.

- Decode larger unsupported-BC Vulkan textures directly into final GPU mip/cube images, with compressed snapshots or imported-VRAM reads; retain native BC and CPU fallbacks, and protect retired texture resources until auxiliary uploads finish.
- Reuse OpenGL stage-binary export storage across module saves, with a startup reservation and growth that discards obsolete contents instead of copying them.

- Negotiate modern shared OpenGL contexts on Windows instead of forcing 4.0, enabling supported separable-shader and GPU conversion paths while retaining a 4.0 fallback.

- Fixed signed G8B8 bump filtering for one-level textures requesting mip filters with different minification and magnification modes, including address-only changes.

- Update worker-module lifetime tests to exercise the combined module/parameter allocation path rather than the removed per-layout destructor.

- Cache recent Vulkan pipeline-library lookup indices in fixed renderer storage, avoiding repeated full-array scans without per-lookup allocations or pointers invalidated by array growth.

- Make PFIFO yield when a method reports no progress, preserving its command position for a later kick instead of immediately retrying it in a tight loop. This establishes the retry contract for deferred transfers; class 0x39 support is not yet enabled.

- Build speculative Vulkan pipeline keys directly in reserved worker slots, removing the temporary full-key copy before queue publication.

- Copy tightly packed, disjoint CPU blit rows in one transfer in both renderers. Preserve row-order behavior for overlapping copies and preserve pitched layouts, without adding staging buffers or GPU synchronization.

- Decode larger S3TC volume textures directly into GPU images on hardware GL 4.3 drivers without VTC; keep native compressed uploads and CPU fallbacks for small textures, older GL and software Mesa.
- Remove duplicate vertex-description arrays and copies from Vulkan pipeline jobs. Worker jobs reference their owned pipeline key; synchronous creation borrows the caller's key only for the driver call.

- Pack Vulkan shader-module uniform and push-constant storage into the module allocation, removing up to two heap allocations per module while keeping mutable data independent.

- Correct mixed min/mag G8B8 border filtering when a mip chain is clamped to mip zero. Reuse existing mixed point/gather shaders; preserve Vulkan filter selection without reading higher mips, including unsigned channels. Keep existing shader-cache layouts and nonborder keys.

- Reuse Vulkan pipeline-cache export storage across background saves, with startup reservation and geometric growth. Failed file writes remain eligible for retry.

- Resume a runnable guest when device completion races its parked slice exit, instead of advancing idle time past newly available work. Exercise a supported RAM-wait proof in the exact GPU-progress ROM oracle.

- Decode BC2/BC3 alpha directly into final RGBA pixels in the CPU texture fallback, removing per-block alpha expansion storage.

- Remove obsolete intermediate conversion storage from GL and Vulkan swizzled-texture upload paths; retain direct palette/RGB655 expansion and linear YUV conversion.

- Merge shader seeds directly from mapped records, removing the intermediate section allocation and copy while releasing the mapping before file replacement.

- Remove temporary allocations and scratch copies when strings insert or append their own contents; preserve overlapping ranges and buffer growth.

- Run the exact four-trip GPU-progress display oracle in deterministic mode so host scheduling delays cannot cause false failures; retain normal-mode deadline-accounting coverage.

- Fix strict ARM test builds with unsigned char; verify ASCII control classification and shader generation with both char signedness modes.

- Adopt formatted shader-string buffers directly instead of allocating and copying a second buffer during shader generation.

- Run shader-generation and POSIX AIO fixtures against the coreï¿½s compatibility API instead of upstream GLib. Remove the host GLib development dependency from CI, and supply native graphics-test dependencies to the Windows/Wine job.

- Match each utility vertex shaderï¿½s builtin interface in the test-only geometry capture stage, retaining strict Vulkan validation for clear-shader comparisons.

- Build signed-texture guest ROM fixtures with an x86 cross compiler on ARM CI hosts, independently of the native core compiler.

- Preserve geometry input-array extents when parsing point output layouts in the core shader compiler; triangle and quad point modes retain all input vertices. Validate every generated reference moduleï¿½s input extents independently of GPU behavior.

- Separate the unproven RAM-spin cadence fixture from the exact supported wait-proof fixture, retaining the 4x fast-forward requirement for proven waits.

- Supply the Linux graphics-test GLib dependency and link CPU-feature test fixtures with the compatibility string provider required on ARM.

- Reduce x86-64 CPU dispatch overhead by retaining the instruction budget in a nonvolatile host register across translated blocks. Synchronize the canonical 16-bit budget at helper, memory-access slow-path and return boundaries; keep interrupt requests in their independent atomic half. Preserve instruction deadlines, guest clock rate and state layout.

- Keep real-time DSP budget renewals inside native chains, including REP, while preserving the existing 1,000-cycle quantum, budget carry, hardware halt, interrupts and synchronous guest-RAM ordering. Non-real-time DSP mode retains its single-quantum behavior.

- Recognize the existing proven RAM-counter wait at block entry, refunding its unexecuted instructions and retaining interrupt-aware handoff. Omit quiet-counter checks in blocks that cannot start either accepted wait proof, while preserving store resets and page-boundary fallbacks.

- Skip DSP code-invalidation scans for program-memory data words that have never been translated, using 512 bytes of persistent coverage per DSP. Compile modifier-register effective-address loads and non-writable upper status-bit modifications natively.

- Compile DSP status restores and program-memory effective-address reads natively. Ordinary status restores remain in generated code; scaling and DO-loop changes use architectural post-processing. Read program RAM directly without transient buffers, while preserving address updates and bounded slow-path handling.

- Compile DSP register bit operations and reserved-slot parallel moves natively. Avoid redundant parallel self-move temporaries, preserving register-width masking. Keep normal cached JSR/RTS chains native while retaining interrupt, stack-error and loop-boundary post-processing.

- Specialize native DSP blocks for active DO-loop state, omitting per-instruction loop-end checks outside loops. Keep REP translations shared and group both loop indexes into one persistent allocation per scaling mode. Preserve loop transitions, interrupts, program-write invalidation and synchronous guest-RAM DMA ordering. Metadata can grow by up to 160 KiB per DSP; the code arena remains capped at 4 MiB.

- Extend translated-block cache regression coverage through production insertion, class conflicts, PC-relative identities, invalidation and flushing of both cache arrays.

- Reuse valid secondary translated-block cache entries after unrelated primary-slot collisions or primary invalidation. Preserve full PC, execution-mode and validity checks, avoiding unnecessary global-table lookups without allocating another cache.

- Avoid redundant idle-counter work when a translated block reaches its first store through a straight-line prefix without earlier side effects. Preserve checks on conditional paths, helper calls and guest accesses, and keep instruction deadlines unchanged.

- Remove the unused standalone CPU host-pacing budget, busy-wait loop and stall-credit accounting. Translated blocks retain the frame engineï¿½s instruction budget; lock-contention diagnostics remain available.

- Make the frame engine the sole owner of guest time: remove QEMU idle warps, host-clock alignment/sleeps, adaptive rate timers and CPU timing-option parsing. Initialize the fixed Xbox instruction clock directly, preserving the existing guest rate, interrupt handling and saved-state wire layout. Add halted-device-wait and direct-clock-initialization regression coverage.

- Keep DSP immediate logical shifts, long immediate OR and short immediate AND in native code. Replace repeated one-bit interpreter shifts with one bounded native operation, preserving zero-count status, final carry and untouched accumulator fields. Add instruction-boundary and full-frame CI regressions.

- Compile DSP conditional register transfers and ordinary register MOVECs directly, including status-register reads, instead of leaving native code for each instruction. Keep status writes, stack side effects, guest-RAM DMA ordering and audio cadence unchanged. Add native instruction-boundary and complete-frame regression coverage to CI.

- Restore Ninja Gaiden Black timer-wait throughput by proving its complete ordinary-RAM polling loop before yielding. Preserve useful store-free computations, interrupt delivery, counter release and the existing device-wait timing rules; add native CI regression coverage. Run each DSP tick on the engine owner, preserving live guest-RAM DMA ordering while removing its immediately-waited worker handoff, frame ring and queued register writes.

- Correct signed G8B8 filtering with constant-border addressing when matching filters are restricted to mip zero, including Force Texture LOD0. Reuse existing point/gather shaders and cache keys; retain full-mip and mixed-filter border exclusions.

## Unreleased

- Keep the DOA3 patch implementation under `patches/doa3`, with the core and verification tools using that shared location.

- Integrate the scoped DOA3 debris, bubble and Genra effect owners through the existing atomic patch transaction, retaining its fixed workspace and complete source checks.

- DOA3 Genra KO radial feedback keeps its scoped curve, fade, history retention and zoom in native time at90/120 FPS, while drawing each requested frame.
- Prepare the immutable Genra oscillator owner before battle phase2 without widening its runtime timing scope.
- Keep the Iron Hell blink loader guard scoped to consumed instructions so independent effect helpers can coexist.

- DOA3 frame-rate adoption reserves exact camera, crowd and reticle packet lengths when combining game patches.

- DOA3 blizzard wind accelerates at its native rate at 90 and 120 FPS while snowflake positions continue updating every frame.

- DOA3 frame-rate adoption sizes retained helper packets by their actual byte lengths, keeping the temporary transaction workspace bounded as patches are combined.

- DSP: compile the remaining instruction forms recorded in the OutRun 2 startup fallback audit, including control-register and peripheral transfers. Preserve scaling, stack and repeat-count changes, with 45,632 focused headless regression boundaries and production-block fixtures. This does not establish zero fallback for every game.

- Vulkan image allocation pressure now reclaims deferred images whose draw, display and upload work has finished, instead of failing while reusable memory is waiting in the retirement list. Driver image-creation memory errors receive one reclamation retry, with allocation-stage diagnostics if recovery fails. Headless regression tests protect live and in-flight images.


- Long-immediate DSP comparisons now run natively, removing OutRun 2's remaining hot interpreter fallback. Negative 24-bit compare immediates now sign-extend correctly in the interpreter, and native compares clear stale internal status bits. Independent arithmetic/flags tests and production-block loop/code-write regressions cover both engines.


- Register-count DOR, DO and REP loops now run in native DSP code, including status and stack-register sources. Setup preserves count-read order, accumulator limiting and zero-count repeats. New regression matrices and nested-loop programs guard against interpreter fallback and stale status/count values.


- DSP program-memory writes now run natively for ordinary data and address registers, removing OutRun 2's hottest interpreter fallback. Self-modifying code and REP bodies redispatch after writes, while unchanged words retain cached code. Short absolute MOVEM addresses now decode across the full six-bit range. Regression tests cover transfers and code invalidation on x86-64 and AArch64.


- Compile REP and DOR setup natively even when setup coincides with a DO-loop boundary. Preserve repeat zero-count expansion, the first post-processing pass, saved loop state and stack errors without reinterpreting the instruction. Add 7,056 boundary cases and a 65,536-iteration repeat program checked against the interpreter and chunked JIT.

- Keep relative conditional and bit-test branches native when they finish a DO loop; never repeat a completed peripheral read. Compile short BRA and use the native call path for both BSR forms, fixing an extra return-stack push during long-interrupt vectors. Add 48,768 relative-boundary cases and production-block/interpreter/budget-carry regressions.

- Fix Ninja Gaiden Black cold-boot Vulkan image allocation failure. Reserve the boot-to-game render-target working set at startup (128 MiB at 1x/2x, 512 MiB at 4x, 2 GiB at 8x), without runtime heap growth or extra host-buffer padding. Replay the captured boot allocation lifetimes as a heap regression and report image requirements/pool occupancy on allocation failure.

- Replace Vulkan Memory Allocator with an Xbox-specific free-span heap modeled on GSdx/parallel-dc. Pool the exact startup buffer requirements, persistently map host backing, and isolate noncoherent ranges and linear/optimal resources. Reserve a bounded image working set before gameplay and reclaim only retired images under pressure. Remove the C++ runtime build/link dependency. Tests show fewer startup allocations/maps and a smaller DLL. Reserve spare image memory upfront rather than growing the heap during gameplay; higher resolution than the startup reservation requires restarting the core. No general frame-rate gain is claimed.

- Reject shader-cache identity strings with a corrupted terminator and avoid null identity-string crashes when an OpenGL driver does not return its vendor or version. Preserve mapped cache loading and existing cache keys for normal drivers.

- Avoid repeatedly discarding executing code when a guest writes nearby data on the same physical page. Preserve invalidation and precise restart when a write actually changes code, including blocks spanning nonadjacent physical pages.

- Add optional GPU regressions for signed G8B8 minimum mip levels five and six, using larger textures with nontrivial final mip levels. Keep the normal test matrix and emulator runtime unchanged.
- Fuse Vulkan depth packing and swizzling into one dispatch for eligible imported guest-RAM surfaces. Write contiguous final guest words without an intermediate packed-buffer payload; prepare fixed format pipelines and descriptors at startup, retaining the previous paths for unsupported layouts and ranges.

- Skip the obsolete Vulkan transfer dependency after packing depth for direct GPU swizzling. Preserve transfer fallbacks, shader visibility and conversion-buffer reuse ordering without new resources.

- Correct signed G8B8 bump-map reconstruction with minimum mip levels above three in OpenGL and Vulkan. Preserve existing shader-cache keys and layouts through a compact extended encoding; Force Texture LOD0 still overrides the guest minimum. Add filtering, addressing and cache-compatibility regression coverage without runtime diagnostics.
- Remove the intermediate Vulkan ring copy and reservation when swizzling packed depth directly into guest RAM. Reuse a descriptor set allocated at startup; preserve range-limited fallbacks and conversion-buffer synchronization.

- Correct signed G8B8 bump-map filtering with a minimum mip level of three in OpenGL and Vulkan. Force Texture LOD0 still overrides the clamp; existing shader encodings and state layouts remain unchanged. Add guest and sampler-transition regression coverage without runtime diagnostics.

- Trim unused Windows linker libraries and replace the Win8-era PathCch resource-root dependency with allocation-free compatible parsing.

- Remove the DMA map-retry list mutex; frontend-owned callbacks handle cross-thread releases through a lazily created atomic bottom-half notification.

- Eliminate a full-cluster scratch copy on compressed QCOW2 partial writes and zeroing by reusing the invalidated decompression cache as the patch buffer.

- Replace the POSIX FD monitor framework with direct descriptor readiness handling; remove unused TLS poll-array copies, epoll descriptors and busy-poll machinery.

- Remove the AIO handler exclusion gate (QemuLockCnt); enforce frontend-owned registration/dispatch and retain nesting-based deferred reclamation.

- Remove unused AIO recursive mutexes, worker-pool settings and graph-registration stubs; keep the socket/eventcount wake paths.

- Remove all four timer-queue mutexes; enforce frontend ownership and retain atomic deadline snapshots for observing threads. Remove unreachable GPU host-time timer code.

- Remove four unused timer-dispatch completion events: clock enablement and callback dispatch share the emulation thread.

What changed in the libretro core of this fork, newest first. Changes that come with a merge of upstream xemu are in upstream's own history; a merge is noted here with the upstream version it brought in.

## Unreleased

- Keep the DOA3 patch implementation under `patches/doa3`, with the core and verification tools using that shared location.

- Integrate the scoped DOA3 debris, bubble and Genra effect owners through the existing atomic patch transaction, retaining its fixed workspace and complete source checks.

- DOA3 Genra KO radial feedback keeps its scoped curve, fade, history retention and zoom in native time at90/120 FPS, while drawing each requested frame.
- Prepare the immutable Genra oscillator owner before battle phase2 without widening its runtime timing scope.
- Keep the Iron Hell blink loader guard scoped to consumed instructions so independent effect helpers can coexist.

- DOA3 frame-rate adoption reserves exact camera, crowd and reticle packet lengths when combining game patches.

- DOA3 blizzard wind accelerates at its native rate at 90 and 120 FPS while snowflake positions continue updating every frame.

- DOA3 frame-rate adoption sizes retained helper packets by their actual byte lengths, keeping the temporary transaction workspace bounded as patches are combined.

- Vulkan: specialize compressed-volume CPU reordering for 8/16-byte BC blocks, reducing runtime copy-size dispatch while retaining direct VRAM and generic fallback behavior.


- Compile immediate and effective-address DSP jumps, conditional jumps and conditional subroutine calls natively. Preserve untaken-branch address updates, loop completion, stack errors and long-interrupt call behavior without reinterpreting the instruction. Add exhaustive condition/status tests and a production-block jump/call regression.

- OHCI asynchronous transfers are tracked per USB endpoint, so one pending transfer no longer stalls unrelated endpoints. Compact endpoint keys and reusable, demand-sized payload buffers replace the shared 8 KiB buffer. Reset, detach and state load cancel host requests; guest descriptors resume after loading. Completions delivered during endpoint flush are consumed in the same service pass. TD service is bounded so malformed descriptor cycles cannot monopolize a frame.

- Remove unused allocating texture conversion APIs; keep caller-owned outputs and make the S3TC decoder independent of QEMU/GLib headers.

- Compile DSP MAX natively and correct its interpreter subtraction direction, full-accumulator transfer and carry result. Check every legal parallel ALU encoding without interpreter fallback, with 178,209 boundary cases and a repeated MAX program that preserves deferred arithmetic flags.

- Compile all ten DSP magnitude-compare and four accumulator rotate forms natively, preserving parallel loads/stores and accumulator fields. Expand the native regression suite to 173,793 cases, including an ALU encoding sweep. Correct rotates to shift in the previous carry bit. Fix MACR X1,Y0,B rounding an uninitialized temporary in the interpreter; round the completed sum instead. Rebuild DSP tests when included emulator or emitter headers change.

- OpenGL: discard obsolete texture scratch pixels on growth instead of preserving them through realloc; retain capacity reuse and independent conversion slots.

- Compile all X/Y-to-A/B DSP add-with-carry and subtract-with-carry forms natively. Preserve carry, overflow and sticky-limit flags through both arithmetic stages and keep parallel memory moves intact. Add boundary and randomized equivalence tests that forbid interpreter fallback.

- Fix OutRun 2's long black screen after the Xbox logo: register-only work and read-only scans no longer count as idle waits merely because they run without stores. Verified kernel idle loops and repeated device polls still skip waiting time.

- Compile DSP subroutine calls, unsigned compares, peripheral/register moves and bit-test jumps natively, including long-interrupt vector calls. Add instruction-boundary equivalence tests that also require zero interpreter calls for the covered forms. Reserve the Windows code arena without committing all 4 MiB, grow committed pages on translation overflow, and allocate only the scaling-mode tables actually used.

- Fix OutRun 2's DSP scatter/gather assertion when its audio scratch area grows. Finish each DSP tick before the Xbox CPU can update the live scratch pages and page tables it uses.

- Vertex state programs: stop decoding at their end marker and reuse unchanged decoded instructions without per-launch allocation. Exact source checks preserve partial uploads and restored programs; constant updates still execute on every launch.

- Vulkan: remove runtime SPIR-V reflection. The shader compiler supplies uniform and push constant layouts, shared without copying names or descriptors across cached modules. Fixed shaders pass compiler-owned words directly to Vulkan without a byte-array wrapper. Fix a compiler read past the end of shader sources without a trailing newline.

- R6G5B5 textures: decode Morton texels directly into GL RGB or Vulkan RGBA, eliminating raw scratch and the Vulkan alpha-expansion pass. Small exact channel tables preserve signed endpoints and integer rounding.



- APU streaming segments may start at physical RAM address zero without terminating the core. The source bytes are played normally, with no skipped audio cycle, extra buffering or new synchronization. The rare jingle signature probe is kept out of the ordinary voice-processing stack.
- Pack fallback Vulkan depth/stencil readbacks directly into mapped readback
  storage when the device range permits, removing the intermediate packed-buffer
  GPU copy. Keep CPU completion/visibility and oversized/direct-RAM fallbacks.
  Allocate one fixed host-pack descriptor set at startup and refresh it after
  readback-buffer growth; no extra pixel buffer or per-download allocation.


- Paletted textures: expand Morton indices directly to final RGBA pixels for OpenGL and Vulkan CPU fallback uploads, eliminating the intermediate index buffer and second traversal. Keep Vulkan GPU unswizzle preferred.


- OHCI preserves in-flight USB payloads when another transfer is blocked, including completed packets awaiting writeback. Blocked descriptors now skip guest-memory reads, payload copies and device lookup.
- Renderer regression tests now exercise non-neutral bump luminance, negative scale and saturation across all channel-sign masks. The audited single-level paths already match the reference model, so emulator behavior is unchanged.

- GPU fence polling now acquires the host-side effects published by preceding FIFO methods, using libretro-common release/acquire atomics. Polling remains lock-free; ordinary register accesses keep their existing ordering, and no GPU completion wait or frame delay is added.

- OpenGL: reuse lazy fallback-transfer scratch capacity instead of reallocating on every scaled/irregular upload or readback; discard obsolete contents on growth and release the buffer with the renderer.


- Signed G8B8 lower mip clamps one/two now support mixed min/mag filters. OpenGL applies a sampler minimum without rebasing the image, matching Vulkan filter selection for unsigned channels too. Positive lower clamps reuse minification-only reconstruction; Force LOD0 retains mixed filtering. Separate cached views preserve existing nonmipmap sampler behavior. Existing zero-lower-clamp keys/programs and serialized state layout remain unchanged.
- Pack only visible texels when linear Vulkan textures need staging, avoiding
  guest row-padding copies and staging-ring reservations. Retain direct VRAM
  reads and the single-copy fast path for tightly packed rows. Sparse pitches
  save substantial bytes; tiny padded rows can have extra row-copy overhead.


- OpenGL: swap flipped readback rows in place on AVX2 CPUs without a heap row temporary; keep the tuned portable copy path and handle empty/single-row images safely.

- Keep a retired Vulkan overlay's image view with its pooled image, avoiding
  view creation when returning to a compatible mode. Fence retirement and
  existing image-pool budgets protect reuse; texture/surface acquisitions
  discard the overlay view so their own component mappings remain correct.

- Prepare the fixed Vulkan overlay conversion pipeline, descriptor pool/sets
  and sampler before gameplay instead of on first use. Query storage-image
  support once at initialization; keep CPU conversion on unsupported devices
  and defer image-dependent descriptor bindings to a retired upload slot.


- OpenGL: upload representable pitched surfaces directly and expand pitched CPU fallbacks without repacking; remove the dedicated 4 MiB pitch scratch buffer.

- Reuse fence-retired Vulkan video-overlay image allocations through the existing
  budget-aware image pool, and keep the dimension-independent sampler across
  mode changes. Repeated modes avoid fresh VRAM allocations when a compatible
  image has retired; new modes and replacement image views can still allocate.


- Signed G8B8 textures with matching min/mag filters now decode before mip filtering when the lower mip clamp selects level one or two. Vulkan explicit fetches enforce that lower bound even on drivers whose LOD query omits it. Existing zero-lower-clamp shader keys and programs remain unchanged; mixed filters and higher lower clamps retain their previous path.

- Retire resized Vulkan video-overlay images after their upload and display
  fences complete instead of synchronously draining rendering and submitting
  an empty auxiliary command. Give each auxiliary slot its own conversion
  descriptors, and reserve normal deferred-destruction storage before gameplay.

- OpenGL: fuse CPU downscale/swizzle fallback readbacks, avoiding a native-size scratch image and an extra pixel pass.

- Vulkan: convert packed video overlays directly into the GPU image, avoiding CPU RGBA staging and its buffer-to-image copy; roughly halve CPU-written overlay bytes while preserving native filtering.


- Signed G8B8 mip filtering now supports mirrored repeat on either or both axes, paired with wrap or clamp-to-edge. Texels reflect at each edge before signed interpolation, including mixed min/mag filters and Force LOD0. Existing supported address modes retain their shader keys and generated programs.

- Reuse Vulkan PVIDEO pixels while their guest RAM source is unchanged:
  skip CPU conversion, staging writes/flushes, GPU copies and auxiliary
  submissions. Track writes independently of texture/VGA consumers, including
  emulated GPU writebacks, and invalidate the cache on state loads.
- Share packed YUV chroma calculations per pixel pair and convert directly
  into existing RGBA destinations on both renderers. Preserve odd-width
  chroma and byte-exact color rounding. Stop RAM dirty queries at the first
  clean consumer instead of consulting every bitmap.


- Signed G8B8 mip filtering now handles wrapping on one texture axis and clamp-to-edge on the other, including mixed min/mag filters and Force LOD0. Each axis addresses texels independently before signed interpolation. Existing equal-address shaders and serialized shader-state layout are preserved.
- Windows: replace libepoxy with libretro-common GL dispatch; keep shared worker contexts and Vulkan/GL interop.


- Base-only wrapping signed G8B8 textures with matching filters now reuse the existing point/gather shader keys, extending the same specialization already used for clamp-to-edge. Mixed filters and real mip selection retain their existing programs; no runtime diagnostic logging is added.

- Base-only clamped signed G8B8 textures with matching min/mag filters now reuse the existing point/gather shaders and cache keys, avoiding explicit mip texel fetching and edge-clamp work. Mixed filters, wrap addressing and real mip selection are unchanged; no runtime diagnostic logging is added.

- Signed G8B8 mip filtering now supports clamp-to-edge on both texture axes, including mixed min/mag filters and Force LOD0. Each texel is clamped and decoded before interpolation. Existing wrap shaders and shader-seed layout remain unchanged; no runtime diagnostic logging is added.

- Bound non-deterministic GPU waits by the next guest timer deadline so CPU
  timers can run while rendering continues. Preserve DOAX guest-work tracking,
  deterministic timing and the frontend image-completion barrier. Reuse the
  eventcount's timed-wait resources, initialized before guest boot.

- Repair Windows regression-test compilation and leave fixed depth-dispatch
  coverage with its current SPIR-V test instead of the removed selector.

- Remove the clock-state spin lock, seqlock and elapsed-clock retry loop.
  The libretro emulation thread owns raw clock updates and host elapsed-time
  reads; other threads retain the published instruction-clock timestamp.

- Extend the DOAX guest-GPU-progress CI regression to PFIFO register writes and NV_USER DMA PUT, GET and REF updates across channels. Verify that these wakes keep unfinished GPU work pending and preserve the requested register values. Emulation behavior is unchanged.

- Publish coherent instruction-clock timestamps through libretro-common
  atomics. Virtual clock observers avoid seqlock retries and raw count/bias
  reads; state loads rebuild the runtime timestamp without changing its format.

- Fix DOAX gameplay cadence regressing while frontend FPS stays full speed. PGRAPH flip-release, interrupt-acknowledgement and FIFO-enable writes, plus PCRTC scanout changes, now publish guest GPU work before waking the FIFO. An idle CPU waits for that work instead of advancing guest time past it. The kernel idle shortcut, lock-free handoffs and uncounted core-only redraws remain.

- Rearm pending timers in place when the new deadline leaves their queue
  position unchanged. Avoid redundant unlink/reinsert scans and inactive
  timer removal scans while preserving atomic deadline reads and tie order.

- Publish all-timer and non-external timer deadlines through libretro-common
  atomics. Core deadline and expired checks avoid queue locks and timer-node
  reads, preserving cancellation, callbacks, clock pause and filtered timing.

- Remove both descriptor-array copies from Windows high-resolution polling.
  Append its timer directly to the native wait set, preserve exact-size caller
  arrays and descriptor readiness, and saturate the backup timeout safely.

- Replace Windows TLS key once-lock initialization with libretro-common atomic
  publication and TLS primitives. Keep one permanent module key, discard losing
  candidates and preserve RCU reader addresses after the first thread exits.

- Remove the unused coroutine compatibility engine, queues, annotations and
  unreachable coroutine branches. Use ordinary TLS accessors without yield
  barriers, preserving module-lifetime Windows keys and RCU reader addresses.

- Reduce the timer subsystem to one static queue per clock. Remove unused per-AIO timer groups, their allocations/mutexes/events and repeated empty-list scans, plus unused timer helper APIs. Device timers, RTC/host clocks, callback ordering, filtered guest deadlines and libretro frame pacing retain their existing behavior.

- Vulkan display command buffers, fences and cross-queue semaphores are created during renderer initialization rather than the first presented frame. Resource counts and teardown remain unchanged; mode-dependent frame images still allocate separately.

- Vulkan display retirement probes newest submissions first. One completed fence retires earlier display work on the same queue, avoiding redundant status queries and waits at older slot reuse. Busy submissions retain nonblocking fallback probes; every reused fence is still reset and unfinished work still waits. No GPU ordering dependencies are removed.

- Vulkan lightgun crosshairs draw as solid attachment rectangles in the existing display pass. Remove their 12 KiB staging buffer, first-use allocation/upload, buffer-to-image copies and transfer-layout detour while preserving colors, clipping and player overlap.

- Replace the VM-stop request mutex and split prepare/publish API with a libretro-common atomic mailbox. Taking a pending reason also clears it atomically, retaining latest-request coalescing, enum-zero reasons and publication before notification without a request lock.

- Vulkan fallback surface readbacks skip allocator cache-invalidation calls for coherent memory. Non-coherent readbacks invalidate only the bytes consumed and check errors, using refreshed allocation properties after recreation. GPU-to-host barriers and fence completion remain unchanged.

- Vulkan upload and readback staging buffers grow independently. An oversized upload no longer reallocates the unrelated readback buffer, reducing peak memory and allocation work during growth; compute and rotating draw-buffer families remain paired.

- NVNet transmits complete single-descriptor RAM packets directly from a borrowed guest mapping, removing the intermediate TX-buffer copy. Fragmented packets keep their existing snapshots, and MMIO or incomplete mappings retain the DMA-read fallback without speculative MMIO reads. Direct mappings preserve GPU ownership synchronization; failed RAM mappings now release their region reference.

- Vulkan texture uploads flush wrapped CPU staging data as separate tail/head spans, avoiding untouched ring memory that may still be read by earlier GPU submissions. No extra buffers, copies or allocations are added.

- Vulkan texture, surface, background and PVIDEO uploads omit redundant HOST barriers for CPU staging data written/flushed before auxiliary queue submission. Imported guest-RAM barriers, image transitions and compute/transfer dependencies remain. Coherent staging memory and empty ranges skip allocator flush calls; non-coherent staging still flushes before submission and separates allocations by the device flush atom, rechecking memory properties after growth. No copies, buffers or allocations are added.

- Remove the standalone QEMU debug-file logger, which the core always configured with no file and a zero mask. Eliminate its configuration mutex, stream locking, per-thread file/TLS state and deferred RCU closures; compile disabled translation logging out. Frontend logs, error/warning reports and fatal CPU diagnostics retain their existing output.

- Vulkan submits staging copies and draws as one ordered command-buffer list, removing two internal binary semaphores and their signal/wait operations. Submissions with no staged data skip the staging-sync recording entirely. Host writes are flushed before queue submission, replacing redundant recorded HOST barriers; transfer barriers now cover both vertex and fragment uniform reads. Non-coherent staging allocations are explicitly flushed before their copies, with memory properties refreshed on allocation/recreation. Frontend queue handoff and slot-fence ownership remain unchanged.

- Remove the standalone UI main-loop mutex: only the libretro emulation thread acquired it, including nested frame/renderer waits. Keep BQL release/reacquire and event notifications unchanged. Delete the unused host VFIO passthrough helper, its DMA-map mutex and trace declarations; emulated Xbox/Chihiro PCI devices retain their existing DMA paths.

- Vulkan vertex RAM mirrors skip allocator flushes when coherent or unchanged. Non-coherent mirrors flush the envelope of newly copied bytes instead of the whole allocation; initial full-mirror uploads still flush their full range. Dirty tracking is updated after any download/settlement that can submit older writes, and GPU visibility barriers remain unchanged.

- Remove the unused host RAM preallocation service and thread-context QOM object, including their POSIX mutexes, condition variable and temporary SIGBUS handler. Xbox and Chihiro keep their existing RAM allocation and sizes; the core never enabled these host preallocation options.

- Vulkan vertex copy-on-write arenas flush only new host-written tails on non-coherent memory and skip allocator flush calls for coherent or unchanged arenas. New snapshots respect the device flush-atom alignment, including atoms larger than 256 bytes. Existing GPU visibility barriers remain; no vertex payload buffers or copies are added.

- Fix Vulkan ring ownership when a recording wraps and fills a ring exactly: equal start/end positions no longer make occupied bytes look unused.
- Vulkan staging and unswizzle rings check their available space before polling auxiliary GPU fences. Uploads that already fit avoid those driver calls; under pressure, completed ranges retire before any required wait. Remove redundant per-submission ring endpoints and their repeated writes. Existing ring capacity, growth and submission limits are unchanged.

- Reset shared parking channels before RCU restarts workers in a POSIX fork child, discarding inherited waiter links while retaining the bounded allocations. Add fork isolation and worker-start ordering regression tests.

- Vulkan indexed textures that require RAM now materialize their palette and index producers in one ordered readback batch instead of waiting separately. Possible surface-to-texture and cube paths preserve palette-first handling; hashing and conversion still see fully settled bytes. No new buffers, transfers or allocations are added.

- Vulkan texture readbacks now batch live and parked surface producers together, avoiding separate waits for each compatible parked image. Ownership callbacks retire only after the existing batch fence; incompatible conversions and explicit no-copy retirement keep their synchronous fallback. CPU palette hashing still requires materialized RAM.

- QEMU manual-reset events and AIO counter-lock waits now park through libretro-common eventcounts. Remove the duplicate pthread fallback and QEMU futex wrapper, including its direct Windows 8 address-wait imports and synchronization library dependency. Bounded shared parking channels preserve event retirement after signaling without enlarging each event. The AIO exclusion gate remains; it is not made lock-free by changing its parking backend.

- Vulkan reuses the completed occlusion value fetched by an idle-report wait when the following poll has exactly that one unread query. The poll borrows the saved value directly, avoiding a second query-result readback call; multi-query ranges still use the existing nonblocking path, and the required guest wait is unchanged.

- Vulkan reserves 1,024 report queue nodes at renderer initialization and recycles them as reports complete, replacing per-request allocation/free for queues within that reserve. Larger queues retain the existing heap fallback, without new GPU waits or request limits.

- Vulkan occlusion-report polling reuses a fixed 16 KiB value/availability array in renderer state instead of allocating and freeing a results buffer on every poll. Vulkan writes directly into it; query availability, report windows and synchronization stay unchanged.

- Vulkan swizzle and unswizzle pipelines now load immutable SPIR-V at initialization, removing their runtime source compilation and temporary compiler payloads. Palette lookup, 3D texture conversion and GPU-only ring/image transfers retain their existing behavior; no extra pipelines or VRAM are reserved.

- Vulkan startup skips unused shader reflection and uniform metadata for the fixed swizzle kernels and GPU capability probes. Their compiler output is borrowed directly during native module creation, then released; shader code, layouts and GPU transfers are unchanged.

- Vulkan depth/stencil conversion now prepares four pipelines at initialization from immutable SPIR-V, replacing the 100-entry, per-workgroup-size LRU. Conversion no longer compiles shaders or creates pipelines on first use or size changes. Bounds-checked 128/256-thread kernels support balanced 2D dispatch; descriptors and conversion buffers keep their existing ownership. Four pipelines remain resident until shutdown.

- TCG helper-call layouts now publish immutable candidates through libretro-common atomics instead of entering the GLib once registry. A stalled initializer cannot block another translator; one layout per used helper stays for the core lifetime. Windows thread-name API lookup likewise publishes a function or cached absence without once locking or an extra kernel32 reference.

- Chihiro DIMM states stream changed pages directly into the frontend state buffer and borrow the input blob during restore. Replace the full intermediate blob with a page-number list; preserve the v1 wire format and game-image identity checks.

- Remove the unused QEMU yank registry, its startup mutex, QAPI definitions and chardev handover fields. Remove unreachable KVM private-memory setup and its discard-counter mutex; unsupported private-memory requests still fail explicitly. Xbox and Chihiro emulation features are unchanged.

- Vulkan clear shaders and the shared fullscreen display vertex shader now use immutable SPIR-V directly. Creating them no longer allocates compiler payloads, array wrappers or uniform metadata, and Vulkan borrows their static words without an intermediate copy. Pipeline creation and driver compilation remain.
- OpenGL shader-cache loading transfers file ownership with the binary view instead of copying every payload. Release mappings after GL consumption, duplicate rejection or eviction; retain at most 64 mapped files, using the existing copy path beyond that limit. Cache formats and emulation behavior are unchanged.

- Remove the two remaining unused migration mutex objects and their initialization/destruction. Saved states retain their existing frontend/BQL ownership.

- Vulkan startup checks now inspect the five required pixels directly in mapped readback memory, avoiding a 1,228,800-byte heap allocation and image copy. GPU synchronization and winding detection are unchanged.

- Remove unused QEMU I/O channel classes, socket/file transport and GLib watch adapters after saved states moved to direct memory. Remove dead block-channel abort plumbing and unused TDX guest/quote structures, including their unused mutex. Xbox and Chihiro behavior is unchanged.

- Remove 19 unused migration/postcopy synchronization objects and an unreachable recovery loop, including ten unused semaphores and two mutexes. Saved-state behavior is unchanged.

- Saved-state streams now use small caller-owned cursors directly over frontend memory. Remove the channel/GObject wrapper, 32 KiB scratch allocations, iovec staging, descriptor-receive and live-migration RAM-discard machinery. Payloads copy once to their final destination; input views borrow the state buffer. The state format is unchanged.
- Vulkan emits triangle and quad wireframe/point geometry directly as SPIR-V. Edge slopes, point depth varyings, flat colours, winding and quad-strip parity keep their existing behavior. Repeated endpoints share lazily loaded input values; the final shader word allocation transfers to the cache without copying.

- Vulkan emits filled quads and quad strips directly as SPIR-V, retaining their separate triangle depth planes and quad-strip parity rule. One final word allocation transfers into the cache without copying; repeated quad vertices reuse input values on first use, and flat-colour inputs and output-member pointers are shared across emissions.

- Vulkan emits filled-triangle geometry directly as SPIR-V for triangle lists, strips, fans and filled polygons. It preserves winding, flat colours, strip parity and depth-slope precision while bypassing GLSL strings and compiler scratch buffers. The module cache takes the one final word allocation without copying.

- Thread cleanup for frontend-owned threads now runs during core deinit, before TLS is destroyed. Windows keeps separate per-thread notifier lists instead of retaining TLS pointers in a process-exit list, preventing a shutdown crash; cached AIO objects can register cleanup again on reload.

- RCU deferred callbacks now use fully published libretro-common MPSC batches, each detached before its grace period. This replaces the legacy dummy/tail queue and separate callback count implicated by an intermittent Windows startup abort.

- Trim unused GLib compatibility services (trees, datalists, mapped files, date objects, timers and helper-process plumbing), including the unused datalist spinlock and migration page-request lock objects. Xbox and Chihiro emulation features remain available. Logging formats timestamps on the stack, and Windows UTF conversions transfer their result buffers without an intermediate copy.
- Vulkan emits narrow-line geometry shaders directly as SPIR-V, on both render-thread misses and background prewarming. The final word allocation is transferred into the module cache without copying; other stages and geometry variants retain the GLSL compiler.
- The fallback SPIR-V compiler appends word streams in bulk, inserts into its existing function buffer, consumes initializer buffers and reuses the function allocation for the final module instead of assembling another complete copy.

- RCU epoch publication now uses its existing release/acquire ordering instead of an extra process-wide flush before each period; old-reader scans retain their global memory barrier.

- Short RCU handoffs poll their queue and completion predicate briefly before registering sleepers, and idle-reader grace periods avoid unnecessary waiter bookkeeping. Polling uses the existing calibrated eventcount budget and is disabled by a zero spin override.

- Loading the core no longer leaves the host loader thread registered as an RCU reader. Only threads that actually run emulator work register, so a short-lived loading thread cannot leave a stale TLS record behind.

- RCU registry updates and grace periods now run on a dedicated owner through libretro-common MPSC requests and eventcounts, removing both RCU mutexes. Reader unregistration acknowledges TLS lifetime before a thread exits; overlapping grace periods keep their own completion boundaries.

- OpenGL disk-cache loading now publishes binaries for the render thread to adopt, removing the shader-cache mutex and preventing cache eviction on the disk thread. Save workers own immutable binary snapshots; cache shutdown joins loaders and releases entries even when caching is disabled.

- Background OpenGL shader-source generation now hands jobs and completed sources between the render thread and its worker through atomic slot publication, without a job mutex or condition variable.

- CPU callback dispatch uses a libretro-common MPSC queue and eventcount completion. The single guest CPU no longer needs SMP exclusion locks or unused halt/ioctl synchronization objects. GLib interned strings and default context use immutable atomic publication; global random draws use an atomic counter. Other emulator locks remain.


- Reduced worker wakeup overhead, especially short Windows handoffs, while preserving support for older Windows versions and existing high-resolution timeout handling.

- x87 double loads and register moves now retain their precision when single-precision arithmetic is selected. The hard-FPU cache keeps binary64 values and rounds affected arithmetic results explicitly; soft-FPU double loads widen at extended precision before restoring the control state. This corrects integer conversions that previously saw an already-truncated input. Hard-FPU remains a binary64 approximation of x87.
- Signed G8B8 mipmapped textures now honor mixed point/linear minification and magnification filters, including sampler bias. Base-clamped Vulkan G8B8 samplers retain the correct filter without reading another mip. Matching-filter shaders and shader-seed layout are preserved; no runtime diagnostic logging is added.
- Headers no longer declare 1,776 functions that no longer exist anywhere in the tree (about 4,400 lines): left behind by QEMU subsystems the core never had (the HMP monitor, virtio, KVM, block jobs) and by earlier removals. Nothing changes for someone using the core.

- Code for QEMU features the core is never built with is gone from the source (about 2,500 lines in 88 files): KVM, Xen, HVF and the other hypervisors, TCG plugins and the TCG interpreter, VNC, SPICE, curses, io_uring and Linux AIO, and the like. None of it was compiled; nothing changes for someone using the core.

- QEMU's command-line parser is gone: the core always started the machine with the same seven options, which QEMU parsed through its full table of about a hundred. The core now hands each one to what it sets directly, and the option table, its 5,850-line source and the code only other options reached (about 10,000 lines) are gone. QEMU no longer looks for a host qemu.conf at start either. Nothing else changes for someone using the core.


- Signed G8B8 mipmapped textures now decode each texel before filtering within and between mip levels in both renderers. Matching point/linear reconstruction with wrap addressing and a zero lower mip clamp is covered; Force LOD0 remains effective. No runtime diagnostic logging is added.
- Windows asynchronous network handlers now accept raw Winsock handles as well as CRT-wrapped sockets. Failed raw-handle event registration leaves an existing handler intact, and readiness masks follow the supplied read/write callbacks. Winsock event registration makes raw sockets nonblocking; no new waits or synchronization primitives are added.


- RDPMC reads of the Xbox CPU's two unmodelled performance counters now return zero instead of an illegal-instruction fault. Privilege checks and virtualization intercepts remain active, unsupported indices raise a general-protection fault, and repeated reads do not produce diagnostic logging. Performance event counting itself is not emulated.

- OpenGL and Vulkan retry overflowing barycentric depth calculations in a shared power-of-two coordinate frame. Ordinary calculations retain their previous arithmetic path; very large projected coordinates can now produce finite interpolation weights instead of NaNs without additional shader variants or GPU/CPU synchronization. GL binaries from older generator revisions are rebuilt; existing seed states remain usable.
- CPU Boost retains class-specific translations in a secondary cache consulted only after a primary miss, avoiding repeated global code-table lookups. The primary generated lookup is unchanged. This costs 1 MiB of preallocated CPU metadata, with no mid-game cache allocation or guest-buffer copy; code and page invalidation cover both caches.


- Single-level signed G8B8 textures now honor mixed point/linear LOD0 minification and magnification filters, including sampler LOD bias, in both renderers. Vulkan preserves minification selection without sampling another mip level. Matching-filter shader paths are unchanged; no runtime diagnostic logging is added.
- The Conexant TV encoder now advances its field counter with each guest vblank, including while the previous interrupt is still pending. Encoder registers, the SMBus transaction and its read cursor are preserved in savestates, so the counter can stay aligned with guest frame/flip tracking after a load.


- OpenGL and Vulkan use the Xbox forced destination-alpha value when blending on XRGB-style targets, fixing colors that depended on unused host alpha bits. Vulkan applies the correction to both static pipeline keys and dynamic blend state, including guest format changes sharing the same host attachment format.


- Guest indirect branches use the x86 state hook directly with CPU boost both enabled and disabled, and avoid the debug-flag helper call during normal execution. Single-step, one-instruction and no-chain debug modes keep their existing flag policy.


- Vulkan devices with host query reset keep render passes open across visibility-report boundaries, avoiding repeated pass setup and pipeline binds. Query scopes still close at real pass boundaries, and game visibility queries do not overlap cost-model occlusion queries. Devices requiring command-buffer query resets retain their existing path.

- Signed G8B8 textures now decode each texel before bilinear filtering and supply signed color values to the combiner in both renderers, fixing the speckled water in the tested Ninja Gaiden Black scene. This covers single-level, projective 2D textures with matching point or linear filters; mixed filters, mip chains, texture-border layouts, color keys and signed alpha-kill retain their previous paths. Force Quality Filtering preserves the sampling footprint of G8B8 data. No runtime diagnostic logging is added.
- Vulkan converts unsupported three-component byte/short and signed-scaled short vertex formats directly into mapped staging memory, including inline arrays. Device capabilities are checked once at renderer startup; guest dword padding and provoking values remain intact, and GPUs supporting the native formats keep their existing upload path.


- Vulkan vertex remapping skips leading vertices that the draw does not use, keeps packed copies contiguous, and specializes small strided copies. Remap metadata is passed by reference rather than copied; existing indices, staging capacity and in-flight snapshot protection are preserved.

- Vulkan retains a compatible larger linear depth buffer when a game switches to a smaller color target, avoiding depth downloads and reuploads. Cached target switches keep the color-sized render area and clip, and partial clears preserve the rest of the depth/stencil image.
- CPU Boost probes cached destinations supporting every carry class before calling the dispatcher when outgoing flag classes are dynamic. Specific-class targets still use the helper; independent-only probes reject incompatible cache entries before extra identity loads.

- Extend native file-I/O regression coverage to partial vectored/scalar transfers, interrupted calls, EOF, zero-progress transfers and terminal errors using real files with fault injection at the syscall boundary.

- CPU Boost retains safe direct chaining after variable-count shifts when zero and nonzero counts have the same carry class. Class-changing shifts still invalidate the proof, preserving the recent flag correctness fix.

- Texture and shader cache visits walk resident nodes instead of scanning all 65,536 hash bins, reducing empty-bin memory traffic without another cache, allocation or lock. Callback eviction remains supported.

- Vulkan no longer mistakes the previous submission's final surface write for work in the next command buffer, avoiding redundant display/readback/upload submissions. Existing fences still protect GPU work in flight; no extra frame, copy or synchronization primitive is added.

- Scalar file reads and writes now reject negative or overflowing signed-offset ranges before transferring data or padding EOF, matching vector-request range checks.

- Native and mapped file-vector operations reject malformed or overflowing requests before touching files or destinations. Empty native requests skip system calls; vectored native I/O reuses the validated total.

- Frontend VFS reads validate the full scatter/gather range before any provider I/O. Empty reads no longer seek, and invalid or overflowing requests leave the provider cursor and destination unchanged.


- Vulkan surface conversion no longer hangs on GPUs with compute workgroup limits below 1024. Workgroup selection respects both invocation and dimension limits.
- Network reception resumes after the guest returns RX buffers, including descriptors returned without a register write. Recovery polling stops when reception is disabled or ready, and is rebuilt after loading a savestate.
- The GPU's PBUS PCI configuration mirror handles both hardware aliases and byte/word accesses through the normal PCI write masks.
- Vulkan uses standard border-color samplers where their values are exact, reducing custom-sampler consumption without adding shader variants or changing integer depth-texture border values.
- Memory-backed Chihiro media reports failed address-space transactions as I/O errors and stops subsequent transfers, rather than reporting successful reads, writes or zeroing.

- Reject negative-length block discards before dispatch, including memory-backed media, instead of silently accepting an invalid range.


- Block I/O completion excludes the active callback from nested drains and cancellation, preventing duplicate callbacks and pending-counter underflow while retaining its request slot until return.


- CPU Boost invalidates stale entry flag assumptions after variable-count shifts, fixing incorrect carry/overflow reads. It compares reconstructed byte/32-bit subtraction operands at block entry instead of materializing all flags for relational conditions. SAHF also skips discarded flag calculations when overflow is already known clear. Both retain pending floating-point publication and safe block-class handling.
- Added an opt-in bump-filter observation probe covering 192 G8B8 sampling cases. Rendering behavior is unchanged.

- Completed IDE buffered reads leave the pending list before their callbacks run. A callback that cancels pending work no longer receives a second completion for the request already being completed; buffer cleanup still happens after the callback returns.

- IDE buffered-read cancellation marks pending reads orphaned before invoking their callbacks and captures callback arguments before the list can change. Re-entrant cancellation no longer repeats callbacks, and a callback that drains completions no longer leaves the cancellation loop using freed requests.

- qcow2 checks scatter/gather counts and total lengths before I/O, rejecting integer-overflowing requests instead of accepting wrapped totals as empty transfers. Valid empty requests remain supported.

- CPU Boost carries byte-subtraction borrow across translated blocks directly instead of calling the carry helper. It uses the remaining carry-class encoding without widening the block key and preserves pending floating-point state.

- qcow2-to-raw conversion reads only the valid bytes of an uncompressed final cluster and skips zero-only logical tails even when unused cluster padding is nonzero. Partial-word tails retain their last valid byte.

- Retain GLib callback data until active dispatches finish. Replacing a callback or destroying its source from inside a callback no longer runs its data destructor while the callback still uses that data, including nested dispatch.

- CPU Boost computes parity-only conditions after addition, subtraction, increment/decrement and shifts directly from the low result byte. Other flags remain available lazily, and zero-count shifts preserve their incoming flags.

- Preserve the caller's file position when the GLib descriptor-mapping wrapper reads a file. A temporary native mapping replaces the seek/read loop, while the returned storage remains a private copy independent of the caller's descriptor.

- Native POSIX disk sync retries interrupted system calls, including the final sync when a writable image closes. Genuine sync errors still propagate instead of being retried indefinitely.

- CPU Boost emits the MMX exit tag update directly instead of calling a helper; native MMX entry updates all eight tags with one wide store. Floating-point publication, TOP and register contents are preserved.

- Honor bounded UTF-8/UTF-16 input and report actual consumed lengths in the Windows GLib conversion wrappers. Empty conversions now succeed, and UTF-16 conversion no longer includes text beyond the requested prefix.

- Successful native sparse zero operations on Windows and Linux skip the preceding file-size query. Fallback writes still query and clip to EOF, and large/invalid ranges are checked without overflowing offsets.

- The test suite runs every test script: 25 test scripts were never run by run.sh, and four of them no longer compiled against the code they check (DMA mapping, vertex fetch spans, the vertex snapshot cache, the Vulkan shader-module cache). They are fixed and run now, the GL and MCPX boot ones with the Linux core and the Vulkan copy ones where there is a Vulkan device.

- 47 source files the core compiled but never linked (QEMU utilities such as the dirty-bitmap, throttling, readline and keymap code, and stubs nothing calls) and 163 headers nothing includes are gone, about 29,000 lines. Nothing changes for someone using the core.

- The generated QAPI code is pruned to what the core uses: QEMU generates a type, a visitor and a QMP event for everything in its management schemas (block jobs, migration, the QMP schema's own 32,000-line introspection table), and the core reaches about a quarter of them. About 80,000 generated lines go: 98 of the 139 generated sources and 103 of the 186 generated headers. Nothing changes for someone using the core.

- QEMU's trace points are gone from the build: they were compiled with no backend, so each was already an empty call, but their event tables (about 50,000 generated lines), the trace control code and the -trace option were still built. Nothing changes for someone using the core.

- Detach surviving GLib child sources when their parent is finalized. A retained child can now be attached and readied independently without following a dangling parent pointer.

- Failed qcow2 L2 entry writes no longer publish the new mapping in memory. A failed whole-cluster zero keeps reading the original data, and retrying still updates the on-disk entry.
- Native floating-point comparisons capture condition flags in registers on x86-64 hosts with LAHF support, avoiding the stack push/pop roundtrip while preserving RAX and normal register allocation. Older hosts retain the existing path; extended CPUID probing now correctly detects LAHF and LZCNT.

- Keep GLib sources alive while prepare/check callbacks run, and skip sources removed by a callback. This prevents use-after-free when a source removes itself or another source during a main-context readiness walk; ordinary walks reuse their snapshot storage.

- CPU Boost computes parity-only conditions after logical operations directly from the low result byte, avoiding a full flag helper while retaining other lazy flags and existing floating-point flush boundaries.

- Native scattered reads stop issuing host reads once EOF is confirmed, zero-filling remaining destinations directly while preserving gaps. Short reads before EOF still retry, and read errors still propagate.

- Release GLib main-context pending-source references when a readiness check is replaced or a context is destroyed before dispatch. This fixes leaked sources and skipped finalizers during cleanup.

- qcow2 writes clear autoclear header flags before modifying existing data as well as allocating clusters. Failed header writes remain pending for retry; empty requests leave the header untouched.

- Fix GLib hash-table replacement writing through a stale slot after a destructor clears/resizes the table, and keyed-data replacement using a freed node after recursive cleanup. Hash clearing now detaches old entries before callbacks, replacement releases discarded references even for equal pointers, and keyed-data operations serialize their list access.

- A failed qcow2 metadata sync remains pending, so later flushes retry the host sync instead of silently reporting success. Successful syncs still let clean flushes skip host I/O.

- Correct the test frontend's Vulkan close/reopen lifecycle: tear down the old device and negotiate a fresh device before resetting the core context. This removes a harness-only reload crash and stale GPU handles; it is not a fix for the reported RetroArch heap corruption.

- Fix Windows thread-local key publication races in RCU readers and QEMU helpers, GLib global string/random state races, non-atomic shared-object references, shared-array use-after-free, nested one-time initialization deadlocks, and duplicate default-context initialization. These are confirmed defects; the intermittent heap-corruption report is not yet conclusively attributed.

- Partial zeroing of exclusive qcow2 clusters uses the native sparse range-zero operation, avoiding zero-buffer writes where supported. Tiny ranges retain a single bulk write; shared clusters retain copy-on-write, and unsupported filesystems retain bulk zero-write fallback.

- Full-cluster qcow2 replacement writes bypass scratch copies and old-data reads/decompression. Partial writes still preserve unchanged bytes, and snapshot copy-on-write remains intact.

- Adjacent native disk-write spans now share bulk writes on Windows and other platforms without vectored writes, avoiding one host call per span without staging copies.
- CPU Boost processes eligible packed SSE add/subtract/multiply operations four floats or two doubles at a time, reducing per-lane loads and stores while retaining the existing rounding, flushing and software-fallback rules.

- x87 status/control-word reads use generated loads instead of C helper calls, avoiding their general register bookkeeping while preserving floating-point stack flushes and instruction-pointer publication.

- Video gains a separate Force Quality Filtering option (restart required, disabled by default), requesting up to 16x anisotropic filtering on wrapping/mirrored linear 2D color textures. Point/depth, cube and clamped/bordered sampling keep game filtering, and OpenGL isolates forced filtering from shared point-sampled bindings. Force Texture LOD0 remains independent.

- Force Texture LOD0 keeps eligible Vulkan mixed RAM/GPU cubemaps at internal resolution without GPU-face readback; RAM faces expand on the GPU and temporary images retire through the existing pool. Compatible Vulkan 2D surfaces continue to use direct sampling.

- RCU startup is initialized once and its callback queue admits only one worker. This prevents the duplicate-consumer queue abort observed during startup fast-forward; fork children can still replace their inherited worker.

- The PC machine code the Xbox is built on loses what the Xbox never has: memory hotplug (DIMMs, NVDIMMs, virtio memory), the fw_cfg firmware interface (and the -fw_cfg option) and the ACPI table builder the PC BIOS reads. The Xbox's own ACPI power management (acpi_xbox.c) stays. Nothing changes for someone using the core.

- Devices and services the Xbox machine never creates are removed: the TLS channel, credentials and sessions, the command, DNS-resolver and network-listener channels, the qtest server (and its -qtest options), and the IOAPIC (the Xbox's interrupts go through the MCPX's i8259 pair). Nothing changes for someone using the core.

- The test harness checks audio cadence with an integer phase, avoiding false sample-count failures when hard-FPU tests change host rounding. The declared timing is checked explicitly, and failed x87 test output is retained in CI logs. Core audio output is unchanged.

- CPU Boost avoids saving dead x87 operand scratch values into CPU state between instructions. Real stack registers, helper synchronization and rounding retain their existing handling.
- Savestate loads revalidate bound texture state after restoring GPU registers, fixing OpenGL retaining a later mip clamp. Mip/LOD0 regression covers CPU edits and states loaded under the opposite frontend setting.

- Voice lock masks use unsigned 64-bit shifts at voices 63, 127, 191 and 255. Regression checks now exercise the production lock helpers and verify that locked voices stop advancing, without relying on signed-wrap behavior.
- qcow2 HDD transfers combine adjacent memory spans before the bounded file-I/O vector is built, avoiding extra read/write calls and fragmented copies for contiguous buffers. Empty spans are skipped; scattered buffers and cluster boundaries keep their existing behavior.

- ParaEQ and spatial direct/room filters scale negative samples with defined multiplication, and voice register masks reaching bit 31 are unsigned. Existing filtered output and rounding are preserved; the voice regression now checks signed filter histories without signed-wrap assumptions.

- Audio filter feedback uses defined signed scaling instead of shifting negative values. Existing fixed-point rounding and clipping are unchanged; a wide-integer regression checks boundary values and filter histories without signed-wrap compiler assumptions.

- The Run-Ahead audio regression now covers the EP DSP burst-output queue, checking an unbroken ramp and byte-identical output after repeated save/load cycles. Runtime audio behavior is unchanged.

- CPU Boost lowers all legacy register SHUFPS selectors directly, extending the existing broadcast optimization. Identity shuffles avoid the helper and self-copy; other selectors read every input before writing any result. Memory operands and other encodings keep their existing paths.

- Frontend VFS disc reads combine adjacent destination spans into bulk provider requests without staging buffers. Seeks honor the API's zero-on-success result, URI-backed Xbox discs are classified correctly, and short reads during partition probing are retried. Local disc probes borrow libretro-common mapped views; gapped spans and EOF zero-fill are preserved.
- Read-only frontend VFS reads safely skip empty scatter spans when filling a request past EOF, avoiding a null-pointer library call for zero-length vectors.

- Savestates no longer go through QEMU's live-migration code: the guest's RAM is written once, every page, while the machine is stopped (migration/ram-libretro.c), in the same stream format, so savestates made before load after and the other way round. Gone with it (about 9,000 lines): postcopy, multifd, XBZRLE compression and its page cache, COLO, background snapshots, auto-converge throttling and the migration commands only two running QEMUs exchange. Saving no longer turns on dirty-memory logging for the whole RAM.

- CPU Boost checks native SSE arithmetic eligibility once per add, subtract or multiply instruction rather than once per lane. Rounding, flushing and software fallback behavior retain the existing policy.

- The host-audio precision regression avoids undefined signed shifts and now runs with undefined-behavior sanitizer traps. Audio output is unchanged.
- CPU Boost lowers legacy same-register SHUFPS lane broadcasts without the generic shuffle helper call. All bit patterns and bytes above 128 bits are preserved; other selectors, memory sources, VEX/double encodings and big-endian layouts retain their existing paths.

- Fixed the non-futex lock-counter build: its retro_atomic compare/exchange helper is shared with macOS and other non-futex platforms, rather than being hidden in the futex-only section.

- Otogi can start from an unmodified XISO or full disc image with Complex 4627. Runtime Disc-check Compatibility adjusts only the loaded executable's physical-disc check flag before entry; disable it to retain the original checks. No security dump or image preparation is needed for this workaround.
- Read-only local images use libretro-common mapped views, removing repeated read syscalls and allowing zero-copy metadata access. Scatter reads go straight into guest buffers and combine adjacent spans. Native positional I/O remains the fallback, writable HDDs stay sparse, and frontend VFS reads avoid redundant seeks and handle partial reads correctly.
- Vulkan cubemap redraws copy only changed GPU faces when updating the existing texture image. Replacement images and RAM uploads still restore every required GPU face.

- Another round of the code no build of the core calls is removed now that QEMU's user-mode, coroutine and atomics code is gone (about 6,900 lines): among it QEMU's ELF, a.out and multiboot loaders (the Xbox boots its own BIOS), most of its socket address handling, the block layer's dictionary helpers and the task objects channels ran in a thread. Nothing changes for someone using the core.

- CPU Boost reuses checked jump-cache entries for same-page branches into instructions spanning two code pages, avoiding repeated dispatcher trips without installing unsafe permanent links. Cache misses, remapping, code writes, debugger restrictions and instruction budgets retain their existing handling. Only targets in the final 14 bytes of a page gain the extra fallback code.

- Vulkan mixed cubemaps no longer re-upload unchanged RAM faces for an in-place GPU-only face update. RAM layers are still restored when an update needs a replacement image.

- RCU's readers (dirty-memory tracking, device and DMA accesses through an address space, the event loop's handler lists) no longer run a full memory barrier on entering and leaving a read section on Linux and Windows: the rarely run writer makes every thread of the process take one instead, with Linux's membarrier or Windows' FlushProcessWriteBuffers. On macOS, Android, or a Linux kernel older than 4.14, readers keep their barriers.

- QEMU's own atomics (qemu/atomic.h) are replaced by libretro-common's retro_atomic.h, as the emulated GPU and sound chip already used, and qemu/atomic.h is gone: the object and QObject reference counts, the QOM cast caches, RCU's grace-period counter, reader state and call_rcu queue, and the lists RCU readers walk (the RAM blocks, the CPUs, each bus's devices, the event loop's handlers and bottom halves), the vCPU's shared state (its exit and interrupt requests, its kick and running flags) and TCG's (the compile flags, chained jumps, jump cache and page descriptors), the translated-code hash table, spinlocks, events, lock counters, seqlocks, the 64-bit statistics counters, the dirty-memory bitmaps and the blocks that hold them, the RAM block list's cached block and version, each address space's memory map and DMA bounce-buffer count, the memory maps' reference counts, the event loop's bottom halves and wakeups, the timer lists, the log file, the CPUs' exclusive sections and work items, device realization, the shutdown request and migration's counters and states. QEMU's lock profiler (-enable-sync-profile), which the core never turned on, is gone, and locking a mutex no longer goes through a function pointer; so are the I/O thread object, which nothing created, and the 128-bit atomics only QEMU's parallel mode used. Guest code reads and translated-code patching stay single plain-width accesses. Nothing changes for someone using the core.

- OpenGL permits clears after rebinding an exactly matching swizzled color view, avoiding the old assertion while preserving channel masks and rectangles. Layout changes, larger cached views and depth targets retain their guards.

- Vulkan permits partial-channel and partial-rectangle clears after rebinding an exactly matching swizzled color view. Format, size, layout, anti-aliasing, scaling mode and clip bounds must still match; depth views and layout migration remain guarded.

- CPU Boost can chain STI to its one shadowed instruction using the existing checked cache lookup. Pending-stop and instruction-budget checks remain at the next block, and interrupts are checked when the shadow ends. Segment-changing MOV/POP SS, debug and resume paths retain their exits. The guarded kernel-idle proof also accepts the loop's second NOP, retaining opcode and empty-work checks. Already-posted CPU interrupts/stops go through the normal interrupt handler before the idle proof; masked interrupts do not disable idle handling.

- OpenGL reuses a still-current speculative surface readback when eviction requests the same data, avoiding a duplicate GPU download and fence replacement. Redraws still invalidate and replace stale snapshots.

- The coroutine plumbing the core never ran is removed (scheduling coroutines on the event loop, channels yielding in one, the waits for one in incoming migration), as are 47 pregenerated QEMU sources no build compiled: the QMP command handlers and the block layer's generated wrappers. Nothing changes for someone using the core.

- QEMU's user-mode emulation code (linux-user's side of TCG and the target) and TCG's debug build checks, which no build of the core turned on, are removed; so are the lockless-lookup atomics of the interval tree, which only TCG's optimizer still uses, on one thread. Nothing changes for someone using the core.

- Vulkan no longer emits normal-draw dynamic state while a clear pipeline is bound. Partial-channel clears preserve untouched channels, and subsequent draws restore their own state.

- Vulkan permits full-surface, all-channel clears when rebinding an exactly matching live swizzled color view, avoiding the previous assertion. Partial clears, depth views and layout/size changes retain their existing guards.

- Vulkan combines live GPU cubemap faces with RAM-backed faces at native resolution for single-level ARGB cubes, avoiding GPU face readback at texture binds. Scaled, unsupported and ambiguously aliased cubes retain the existing fallback.

- Added a two-renderer regression for GPU-copied cubemaps becoming RAM-backed: independent CPU face edits, a filter change and face switching must preserve both changed and untouched faces.

- Strengthened the synthetic texture-lifetime tests so ongoing draws reach the captured surface. Added a depth-cache transition test that verifies CPU-written zeros and subsequent GPU depth writes across a filter change.

- Vulkan keeps the six GPU-produced cubemap sources available while their copied texture is sampled, avoiding six face readbacks and a cubemap upload on a later filter change. Sources still expire after sampling stops.

- Kernel idle checks inspect freshly translated RAM directly instead of copying overlapping instruction windows and list words through debug buffers. Page-boundary and non-RAM mappings retain the existing reads; idle instructions, work checks and interrupt handling are unchanged.
- Deterministic mode now finishes submitted GPU work and display composition before handing the frame to the frontend, just like normal mode. This prevents repeated or incomplete pictures when CPU execution outruns the render thread, without advancing guest time during the wait.

- Vulkan keeps actively sampled GPU depth-copy sources available across filter changes, avoiding an age-triggered readback and texture upload. D16 and D24 conversion arithmetic and idle expiry remain unchanged.

- Vulkan keeps actively sampled ARGB-to-RGB565 source surfaces available across sampler changes, avoiding a source readback and texture re-upload after age-based eviction. Idle surfaces still expire normally.

- OpenGL refreshes render-target surface age when its GPU texture copy is sampled, including unchanged-state reuse and cubemap sources. Actively sampled sources no longer expire into a readback and native texture re-upload after 60 frames.

- Vulkan keeps compatible surface images alive while bound texture views are still sampled, including unchanged-state draws. This avoids expiry-triggered readback and private texture upload during continued GPU sampling. Surfaces still expire after sampling stops.

- Vulkan surface expiry now uses the existing lazy/eager eviction policy instead of forcing every dirty surface back to RAM after five frames. GPU-only content remains owed to a later reader, avoiding a premature CPU readback while preserving CPU reads and savestates.

- The synthetic GPU suite now checks a GPU-written palette change while the indexed texture and sampler stay bound. This extends the unchanged-state surface-write regression from texture bytes to independently addressed palettes.

- Vulkan surface writes now invalidate overlapping bound texture and palette views, including when the game draws again without resending texture state. This fixes stale samples from GPU-owned data that has not been written back to RAM. Only the four bound units are checked at write time.

- About 170,000 lines of QEMU no build of the core compiles are gone: QEMU's whole block layer (block.c, block/io.c, its qcow2 driver, the mirror/backup/stream jobs, blockdev), NBD, the LUKS and qcow crypto, the coroutine library, and the 745 headers nothing includes any more (the ARM, s390x, virtio and other machines' devices among them). The core reads and writes its disks through its own libretro disk layer, as before; the macOS build no longer links IOKit, which only QEMU's host CD-ROM code used.

- libretro-common is in step with RetroArch's again (retro_atomic, the SPSC queue, rtime and CRC32 had fallen behind): rtime_localtime() now uses the C library's thread-safe localtime_r()/localtime_s() instead of a spin flag, and the SPSC queue gains retro_spsc_grow_into().

- The CPU emulation no longer carries QEMU's parallel mode, which this core never used: it runs its one vCPU serially, so guest loads and stores to RAM are now plain host loads and stores instead of going through atomicity checks that always came out the same, and the out-of-line atomic helpers and the stop-the-world fallback are gone (about 2,700 lines).

- Indexed draws track vertex bounds while accepting index commands instead of scanning the finished list in both renderers. Non-incrementing index packets are decoded in one dispatch with per-word tracing preserved. Bounds are rebuilt from legacy savestates; the state format, index order and GPU uploads are unchanged.

- Vulkan can grow a clean vertex snapshot by appending only its new tail, keeping the prefix immutable for earlier GPU readers. The active arena tracks its last allocation without searching, and needed prefix pages are rechecked after downloads/settles. Dirty/invalidated, non-tail, out-of-space and unsafe non-coherent atom boundaries retain the existing copy path; arena capacity and VRAM allocation are unchanged.

- Vulkan now checks bound texture and palette dirty pages before taking its unchanged-state bind fast path. CPU-written texture pixels can refresh on the next draw even when the game does not resend texture state; clean pages avoid content hashing.

- Vulkan now revalidates a cached texture immediately when a newly detected dirty page contains a CPU write after an earlier draw in the same frame. This fixes stale pixels caused by the frame validation throttle; clean textures keep their fast path.

- Fix Ninja Gaiden Black running in slow motion near the door despite low core latency. The short STI/CLI idle shortcut now requires a recognised kernel idle loop and empty work queues, retaining its fast path without skipping active game work. Instruction-threshold and device-poll waits remain.

- The synthetic GPU suite now checks one-pixel YUY2 and UYVY textures, including cache updates when their shared chroma byte changes beyond the first pixel's nominal two bytes. This protects complete-pair conversion and its full hash span.

- Both renderers now ignore unread padding after the final row when hashing unconverted linear textures. Padding-only writes no longer recreate or upload an unchanged texture; dirty tracking and guest allocation spans stay complete, and converted formats retain their full hashes.

- Vulkan linear texture staging no longer copies padding after the final image row. Earlier rows retain guest pitch and each staged level still uses one copy; direct VRAM upload retains its full guest span.

- About 300 more functions in QEMU's generic code that nothing in the core calls are gone (the TCG op builders, the I/O channel and socket layers, the TLS sessions, ELF and ROM loading, the memory-region IOMMU hooks and more), about 9,000 lines with their header declarations, now that the non-Xbox code that named them is gone. Nothing changes for someone using the core.

- When compressed volume data is already in slice order but cannot use direct VRAM upload, Vulkan now stages it with one contiguous copy rather than a copy for each compression block. Layouts needing rearrangement keep the existing block conversion.

- Vulkan can upload compressed volume levels directly from VRAM when they have one depth slice or one compression block per slice. Eligible levels avoid the CPU staging copy; other block layouts and unavailable/misaligned VRAM retain the existing rearrangement path.

- OpenGL fallback upload tests now cover BC1/BC2/BC3 partial blocks, one-pixel rows, and mip tails at all unpack alignments, checking exact RGBA8 pixels and restoration of the caller's unpack alignment.

- The OpenGL compressed-volume regression oracle now verifies interpolated RGB, transparent BC1 colors, and BC2/BC3 alpha through actual RGBA8 fallback uploads, including odd dimensions and one-texel mip tails.

- The test script (libretro/tests/run.sh) removes the temporary folder it makes, about 500 MB, when it ends, whether the tests passed or failed; each run used to leave one behind. A folder given as its second argument is still kept.

- The code QEMU and xemu kept for builds other than the Xbox one is gone: every `#ifndef XBOX` branch, which this core never compiles, about 5,900 lines, most of them the PC CPU models (Skylake, EPYC and the rest) the core never offers. Nothing changes for someone using the core.

- Audio regression tests now compare captured GP and EP DSP output against an exact decimal host-volume oracle. EP coverage includes every S16 input at mute and 20/40/60/80 percent volume on both DSP engines, guarding against double attenuation and biased rounding.

- About 1,100 functions in QEMU's generic code that nothing in the core ever calls are gone (TCG, softfloat, ACPI, PCI, the character devices, QAPI/QObject helpers, the console and input layers, networking and more), about 24,000 lines with their header declarations. The core behaves the same; the Windows build is smaller, since its linker keeps every function it is given.

- The synthetic GPU fixture now publishes the wrapped pushbuffer write pointer before waiting for the read pointer, preventing old-command replay and stalls at ring wrap. New tests retain both draws across same-frame texture and palette updates and verify their distinct colors.

- The synthetic GPU suite now checks two same-frame updates to GPU-produced texture bytes and indexed texture indices, extending the palette-only coverage of immediate cache invalidation across both renderers and all tested scales.

- Vulkan now revalidates cached texture and palette views immediately when GPU surface writeback changes their RAM, even if they were already sampled in the same frame. This fixes stale indexed colors after multiple GPU palette updates before a flip while retaining the RAM-only validation throttle.

- OpenGL and Vulkan track the bytes actually fetched by each vertex attribute: the final element contributes its width, not a full trailing stride. This avoids unnecessary upload/dirty pages and includes the full last element when attributes overlap. OpenGL skips uniform-only empty syncs without activating its quick cache and accepts a vertex fetch ending at VRAM end. Vulkan also reuses the draw-array bounds already maintained by command batching.

- The synthetic GPU suite now repeatedly rebinds an unchanged GPU-produced palette for 40 draws and checks that its final blue color remains stable on both renderers at 1x, 2x and 4x.

- Indexed textures now see palette colors rendered by the GPU before CPU palette expansion and cache validation. Both renderers synchronize overlapping palette surfaces; OpenGL also handles parked surfaces. This fixes stale or one-update-late colors when a render target supplies a palette.

- Vulkan vertex uploads coalesce connected attribute ranges without sorting, merge other ranges in place, and clear only the COW dispatch entries used by the draw. Uniform-only zero-stride attributes no longer queue empty vertex-buffer syncs. Packed unaligned vertex data uses one bulk copy instead of one copy per vertex.

- The synthetic GPU regression suite now renders textures and indexed palettes ending exactly at the 64 MiB VRAM boundary, and checks that cached texture views sharing the last dirty page refresh together on both renderers at 1x, 2x and 4x.

- CPU translation-block hashes reuse executable RAM pointers already resolved by decoding or invalidated-block lookup. Page-crossing hashes consume RAM as separate XXH3 spans, avoiding byte-by-byte reads and a page-sized gathering buffer. Device/sub-page spans retain ordered reads through 64-byte scratch storage instead of a size-dependent gathering array, and following-page resolution stays in fetch order.

- Both renderers now accept texture dirty-page queries ending exactly at the end of VRAM. Empty spans no longer clear or invalidate a page; texture and palette invalidation retains page-wide coverage so cached views sharing a dirty page stay coherent.

- Added an offline image-preparation utility with an explicit runtime disc-check adjustment for Otogi. It creates a separate image and preserves the input. Startup notes record DOA2 Ultimate's roughly 100-second initial black screen with both MCPX boot paths.

- QEMU's migration code is cut down to what the savestates use (a state is one stream into the frontend's buffer): the migration transports (socket, exec, fd, file, TLS), multifd compression, RDMA, COLO, dirty-rate measurement and the QMP migration commands are gone, about 15,000 lines, and the -incoming and -loadvm options with them. The migration capabilities, which nothing in the core ever turned on, are constants now, so the code behind them is not built either. States saved before load as they did.

- CPU block generation reuses its executable-page resolution for invalidated-block lookup, avoiding a second probe of the same address. Ordinary cache lookups still resolve their address, and MMIO/non-cacheable mappings retain their bypass behavior.

- OpenGL now writes back GPU surfaces before uploading a one-byte texture view that overlaps them, fixing stale texture pixels from an inclusive-end off-by-one. Both renderers share an overflow-safe half-open VRAM overlap test; empty ranges no longer trigger surface writeback or reject GPU texture reuse.

- Vulkan bordered cubemap base uploads now skip the same four-texel source border as OpenGL. Higher mip copies fit their destination levels and compressed rows retain block alignment. Copy skips remain separate from allocation/flush spans. Higher mip source origins retain the existing Vulkan policy pending an Xbox layout reference.

- Vulkan shader preparation reuses identical immutable SPIR-V modules across queued states, avoiding repeated generation/compilation and array-wrapper reconstruction. Temporary reflection borrows the input words; both parser metadata and the moduleï¿½s input reference are released after extracting persistent layouts. A 64-entry worker memo retains at most 4 MiB of CPU payload and is cleared after quiescence; no GPU cache or VRAM reservation is added. GArray/GByteArray references use retro atomics, and ownership-transfer arrays no longer allocate a discarded dummy buffer. Ready-table removal moves slot indices instead of shader-key records, preserving FIFO eviction; module teardown releases its packed uniform storage.

- Retail Xbox games queue their learned shader seeds from the first flip instead of waiting 15 seconds to name the disc. This gives the existing workers boot time to prepare known shaders and avoids delaying seed loading into play. Chihiro retains its detected-title priority and fallback delay.

- Texture face offsets and dirty-tracking ranges now share the renderers' mip-storage rules: tiny DXT cubemaps retain complete blocks, padded borders are included, and volume mip depths shrink per level. This fixes zero face strides and stale bordered texture ranges while avoiding excess volume hashing/readback ranges. Sampling LOD clamps leave storage offsets unchanged.

- Vulkan stores converted R6G5B5 textures as RGBA8 SNORM with opaque alpha, preserving the existing RGB bytes while avoiding unsupported three-channel optimal images and misaligned three-byte copy offsets. This uses one additional host byte per texel; guest storage and conversion arithmetic stay unchanged.
- The Windows shader-dictionary test builds its helper with the Windows compiler and runs it under Wine when cross-testing. Helper failures now propagate instead of being hidden by the summary pipeline.

- macOS links the system resolver library required by the bundled libslirp DNS backend, fixing the final core link.

- CPU translation-block hashes read executable RAM directly when the code fits in one guest page, avoiding a temporary byte copy and one guest-memory helper call per byte. Hash values and code-invalidation checks are unchanged. Cross-page, device-backed and sub-page mappings retain their existing fetch behavior.

- macOS architecture and deployment-target flags now reach every compiled source group, including libretro-common and libslirp, fixing Intel core builds on Apple Silicon runners.

- Linux and Android no longer compile the unused vhost-user server utility, whose dependency was removed with the meson subprojects. This fixes clean builds without restoring that dependency.

- OpenGL texture uploads now use byte-aligned rows and restore the prior unpack alignment, fixing corrupted narrow mip levels, small volume slices and tightly packed RGB conversion output. Linear guest pitches remain explicit row lengths. Bordered palette/RGB cubemaps also crop using the expanded host pixel stride.

- Every platform uses the bundled Vulkan headers, fixing macOS builds that could not find Homebrew's headers through the MacPorts dependency paths.

- Apple Silicon JIT write protection uses libretro-common's `memjit_write_begin/end` helpers. A per-thread adapter preserves QEMU's absolute write/execute switches, including repeated requests across the CPU and DSP JITs. Intel macOS keeps no-op switches.

- OpenGL DXT volume textures preserve the Xbox block order when native VTC compression is available, fixing scrambled slices/colors from the old slice reorder and avoiding that CPU copy. Drivers with 2D S3TC but no VTC use the RGBA8 volume fallback.

- The meson build is gone (meson.build files, configure, the meson subprojects, Kconfig and the device configs): every platform is built by the Makefile, and the buildbot's Linux jobs now are too, so the buildbot's Linux core is built the same way as the GitHub one. The macOS meson job is dropped; the Makefile's macOS job takes its place.

- With APU DSP Emulation disabled, audio now preserves normalized PCM values at unity volume and rounds once to the nearest output sample after host volume. This removes avoidable low-level truncation and the 32767-scale amplitude loss in the host float output path. DSP arithmetic and its integer output path are unchanged.

- An absent MCPX boot ROM uses an experimental, independently implemented MCPX 1.0 HLE boot path. The flash BIOS is still required. Supplied ROMs retain the existing boot path; Chihiro retains its BIOS's built-in boot code. MCPX 1.1/FBL boot is not implemented by the fallback.

- Android is built with the plain Makefile (`make platform=android NDK=... ANDROID_ABI=arm64-v8a` or `x86_64`), with nothing but the NDK: libepoxy (EGL) and libslirp come from `deps/`, the core's own GLib from `libretro/glib`. The Android core now has NAT networking too, which the meson build left out.

- Vulkan shader switches reuse the current immutable descriptor set when its textures, uniform buffer and both uniform ranges still match. Dynamic offsets continue to select each draw's snapshots. This avoids redundant descriptor writes and pool consumption without another cache or GPU allocation.

- OpenGL allocates native-size readback buffers for depth and swizzled color surfaces already converted to native pixels on the GPU, avoiding scale-squared excess allocation. Scaled color buffers remain available for GPU-only surface restoration.

- GLib is no longer linked into the core on any platform. QEMU and libslirp are built on the core's own `libretro/glib`, only the part of GLib's API they use, on libretro-common where it has the piece (file streams and its VFS, paths, directories, UTF-8 and UTF-16, base64, SHA-1, the clock, atomics). Its main context is a list of sources driven by QEMU's own loop, without GLib's wakeup pipe, locks, or an allocation on each dispatch. The Linux core is one file now: libslirp is built from `deps/` and linked in, so `libslirp.so.0` no longer goes next to it, and building needs neither GLib nor libslirp installed. The Windows build no longer compiles GLib, PCRE2 and proxy-libintl from `deps/`.

- OpenGL avoids uploading pending RAM pixels when a full-surface, all-channel color clear immediately replaces them. Partial or masked clears, clip offsets, multisampled surfaces and forced uploads keep the existing path.

- OpenGL now keeps live, tightly packed ARGB-to-RGB565 texture reinterpretation on the GPU, including at higher internal resolutions. Pixel buffers preserve the original bytes without CPU readback or texture upload; unsupported layouts and competing dirty surfaces retain the existing fallback.
- Vulkan reuses unchanged shaders' immutable uniform snapshots within the current staging generation. Switching back to a shader can select its existing offset, avoiding another CPU upload copy and duplicate GPU-buffer transfer bytes. Changed values, state loads and staging resets/rotation invalidate reuse; existing fences still protect in-flight draws. No buffers or VRAM allocations are added. Unchanged draw bindings retain their fast path.

- The core is about 2 MB smaller (15.7 to 13.7 MB on Linux): it is built with each function in a section of its own, and the link drops the 4,400 or so QEMU functions nothing in the core calls. Every build does it: the Makefile on Linux, Windows and macOS, and meson.

- Vulkan can reinterpret a live, tightly packed ARGB surface as a twice-wide RGB565 texture entirely on the GPU. A device-buffer transfer preserves the original bytes; at higher scales a nearest native-size GPU copy comes first. Other layouts, competing dirty views and unavailable transfer storage retain the RAM fallback. Texture snapshots and redraw invalidation are preserved.

- The GPU test ROM now checks compatible and incompatible render-to-texture views, including reinterpretation of ARGB bytes as RGB565 and refreshing an aliased texture after a GPU redraw.

- The Vulkan test harness now captures outputs larger than 1920x1080 instead of silently skipping their pixel/hash checks. Readback buffers grow on demand; timing-only runs allocate none, and capture failures are explicit.

- Vulkan compares uniforms directly against each shader's packed block, removing the fixed 2.65 MiB duplicate CPU value cache and the extra copy of changed fields into it. Only generation metadata is kept per shader; state loads invalidate it by epoch. Contiguous arrays copy in bulk, padded arrays update only changed elements, and small padded vectors use inline bitwise comparisons/copies. The staging copy that protects in-flight GPU draws is retained.

- Vulkan no longer uploads old RAM contents before a single-sample clear that replaces every color pixel and all RGBA channels. This also avoids the command-buffer drain those uploads could require. Partial clears, offset clip regions, multisample surfaces and depth/stencil keep their existing upload behavior.

- Dirty-memory reprotection skips primary TLB groups whose conservative host-address tags cannot overlap the changed range, instead of scanning every entry in every populated mode. The index uses 512 bytes per MMU mode, with no allocation; fills, first writes, victim restores and flushes maintain it under the existing TLB lock. Tag collisions still run the ordinary checks. Victim translation entries and their slow-path metadata now swap together under that lock.

- Windows builds retain the file-truncation helper needed by migration file channels after removal of the old block backend.

- The hard disk and the DVD drive no longer go through QEMU's block layer (its request layers, coroutines and I/O thread pool, about 65,000 lines): the core reads and writes them itself, each request one system call straight between the image and the guest's memory, on the emulator thread, with no thread switch and no allocation. A disk request now takes the same, fixed guest time every run (the moment it completes no longer depends on the host), which keeps run-ahead and deterministic emulation exact through disk access. Savestates (and each run-ahead frame) no longer sync the hard disk image to the disk when the game has written to it; the image is synced when the content closes, and a write is in the system's cache, safe from a crash of RetroArch, as soon as it is made.

- The hard disk image may be a qcow2 (`xbox_hdd.qcow2`) or a raw image (`xbox_hdd.img`). A qcow2 is read and written as it is, so standalone xemu and the core can keep sharing one, its internal snapshots kept. When there is no image, the core writes its bundled one as a raw `xbox_hdd.img` (8 GB, of which only the data, about 2.5 MB, takes space), or as `xbox_hdd.qcow2` on FAT32 and exFAT, which have no sparse files. A qcow2's tables are written as each write needs them, so a crash or a kill of RetroArch leaves at most unused space in it (which `qemu-img check` reports as leaked), not lost writes.

- Trim HDD on Close empties X, Y and Z and gives their space back to the disk in place: it no longer rewrites the image, needs no free space, and runs whether or not the image holds a snapshot.

- A full host disk is now a write error to the game, as on an Xbox, instead of a machine stopped for good.

- The Chihiro's snapshot store (`chihiro_snapshots.qcow2`) is no longer made: it held QEMU's own snapshots, which the core never took (its savestates are its own).

- QEMU's coroutines and thread pools are no longer built into the core, and a state load no longer makes and destroys a thread pool each time (each frame with run-ahead).

- More of QEMU that the core never used is gone, from the code and not only from the build: record/replay, the GDB debugger stub, the last of the monitor (the "info" printers, device and network commands, the -monitor, -qmp, -mon, -gdb, -add-fd and --preconfig options), the TAP, stream and datagram network backends (networking is NAT, and the Chihiro cabinet link uses the socket backend, which stays), the accelerator statistics and the ring-buffer character device. Record/replay sat on the emulator's paths even when off: the main loop, the timers, the CPU's interrupt and exception handling and every input event went through it, and they no longer do. The Android and macOS builds drop the same pieces.

- Vulkan draws that reuse vertex data first check four recently used immutable snapshots before searching the full 512-entry cache. Repeated draws avoid those searches without another RAM copy or more VRAM; invalidated snapshots and recycled arena generations still miss. This reduces CPU bookkeeping for repeated vertex draws; the guest instruction count and the work sent to the GPU stay the same.

- Software DXT decoding now keeps the original endpoint precision through color interpolation and rounds once to RGBA8; DXT5 alpha interpolation also rounds to nearest. This removes the fallback decoder's downward bias, verified against Microsoft's DirectXTex decoder. Native compressed texture uploads are unchanged.

- OpenGL's software DXT fallback explicitly requests RGBA8 storage for decoded 2D textures and cubemap faces, matching the existing 3D fallback and preserving all eight decoded bits per channel.

- Audio Volume now rounds attenuated DSP output symmetrically instead of rounding negative samples downward, removing a small DC bias added by the host volume control. At 100% volume the samples are unchanged; the Xbox DSP's own precision stays the same.

- Video > Force Texture LOD0 (Restart) bypasses mipmapping in OpenGL and Vulkan, sampling the largest texture level even when a game requests a smaller one. Disabled by default; enabling it can sharpen distant textures at the cost of shimmering.

- OpenGL offset scanout uploads only visible dirty background regions, directly from guest RAM, and merges adjacent runs into one strided upload. Pixels hidden by GPU tiles remain pending until exposed. Background scaling skips regions immediately covered by those tiles when the bounded rectangle plan saves enough work. Video overlays reuse their texture storage until their dimensions change. Vulkan display fences already observed complete during retirement polling no longer incur a redundant CPU wait call when their command buffers are reused. This does not remove waits for unfinished GPU work or the OpenGL composition images.

- Vulkan offset scanout now reinterprets supported swizzled and mismatched color layouts directly from existing GPU images, including packed 8-, 16- and 32-bit color bytes and differing row strides with padding. Normal and byte-conversion display pipelines are compiled separately at startup, keeping conversion work out of ordinary frames. It avoids their scanout readback and subsequent RAM-background upload. Deferred older overlapping writebacks are settled before younger ones, so later surface recycling cannot overwrite newer pixels in RAM. All bounded layer counts draw into the final display image; the old scaled composition fallback and its tile copies are gone. Display bindings are reserved at startup. Common native background modes are prepared at startup in an eight-entry, 32 MiB bounded cache (about 10 MiB initially, twice that on AMD's scratch path), independent of render scale. Coverage changes refresh only the old GPU footprint, preserving unrelated cached CPU background tiles. Dirty background batches share one host dependency, one source-retirement dependency and one staging flush. Visible CPU-written bytes still use the existing native-image upload path; live guest RAM is not sampled asynchronously.

- QEMU's monitor (its HMP and QMP command interfaces, about 100 pieces: the command tables, the monitor itself and the commands' handlers) is no longer built into the core: nothing in the core ever opened one, and the frontend is its only interface. The core is about 0.3 MB smaller. QEMU's events now go nowhere instead of through the monitor's queue.

- Android and macOS builds: the same unused QEMU pieces are no longer built there either (their sources are gone from the tree), and the build no longer fails on the savestate code since the switch to libretro-common's atomics.

- Less work between the game's instructions: the emulator's main loop no longer goes through GLib's main loop and a poll() system call on every pass of the frame loop (about 30 times a frame). Deferred device work and timers now run directly, and when the emulator has to wait for the GPU or a disk read, it sleeps until that work signals it is done. In the test ROMs this cut the core's system calls by 38 to 62%. The core also no longer sets up signal handling of its own (SIGBUS, SIGALRM, SIGIO): those signals belong to the frontend. With NAT networking on, the network sockets are still polled as before.

- About 150 pieces of QEMU that nothing in the core ever reaches are no longer built into it (unused USB, SCSI, ACPI, chardev, block filter and network filter devices, TLS and auth backends, and stubs nothing calls): the core is about 0.8 MB smaller and registers fewer device types at load.

- Two of QEMU's ways of running the emulated CPU that the core never uses (one thread per CPU, and round-robin) are no longer built into it.

- Vulkan offset scanout shades only the background rectangles left visible by its GPU regions, instead of shading the whole background and painting over it again. The exact rectangle plan is cached until coverage changes; adjacent pieces coalesce. It uses at most eight background draws sharing one descriptor set, with the previous full-background draw retained for complex layouts or too little covered area to justify extra draw calls. Video overlay coordinates and color keying are unchanged. Timing-only Vulkan harness runs now submit a completion marker without an unintended frame readback.

- macOS: the audio DSPs' JIT works on Apple Silicon. macOS there only hands out memory that can hold code being written and run when asked for it as JIT memory; the core did not ask, its request failed, and the DSPs ran on the slower interpreter instead. It now asks for JIT memory and switches the thread between writing code and running it, as QEMU's CPU JIT does. Not yet seen running on a Mac.

- The macOS core can be built with the plain Makefile (`make` on a Mac, `ARCH=x86_64` for Intel), as the Linux and Windows cores are, with the same MacPorts libraries upstream xemu uses. The CI builds it alongside the meson build for now.

- The stock xemu GPU the fork carried as a fallback is gone (about 28,000 lines and 0.6 MB of the core). The core never ran it: GPU boost is always on in the core, and the stock GPU has none of the core's handover to RetroArch.

- The emulated GPU and sound chip, and the core's glue to RetroArch, now use libretro-common's atomics (retro_atomic) for everything their threads share, instead of QEMU's. Along the way, several places that forced the PC's CPU to wait for all its outstanding memory writes no longer do where it isn't needed, mostly on x86: whenever a game touches memory the GPU draws into, and whenever the GPU marks a picture it drew as not yet written back. Two ordering slips that could hand the GPU's thread a stale download request or lose a register write from the game on a CPU with weaker memory ordering than x86 (ARM) are fixed too. Savestates are unchanged.

- Run-Ahead no longer breaks up the sound. Loading a state (which Run-Ahead does every frame) threw away the sound queued for RetroArch and started it again from a short silence, restarted every voice's resampler and filters from scratch, and made the frame after the load run two frames' worth of the game's time. States now carry the queued sound, the audio engine's timing, the voices' resampler and filter state and 3D-sound (HRTF) table, and the frame loop's timing, so a load carries on exactly where the save left off: with Run-Ahead the sound is now the same, sample for sample, as without it. This also makes loading any state seamless, and a state loaded after restarting RetroArch keeps its 3D sound. States saved by earlier versions still load, as before.

- Vulkan offset scanout uploads only dirty native background tiles that are visible, rather than the whole framebuffer after any CPU write. Fully GPU-covered tiles remain deferred until exposed. Dirty page ranges are collected without allocating a bitmap snapshot, uploads share one recording, and imported RAM stays the direct source. Staging devices pack straight into the existing upload ring; the scratch-image workaround also copies only the selected regions.

- Vulkan offset scanout samples up to 32 compatible GPU surfaces directly into the final frontend display image. The common path no longer allocates a scaled intermediate composition image or copies its tiles; only a native-size RAM background is kept. Larger layer sets retain the previous compositor. Video overlays reuse their image/sampler between size changes and queue uploads without a per-frame CPU drain. Retired renderer resources also wait for outstanding display reads before recycling.

- Games whose sound goes through the Xbox's encoder DSP (the EP) now have it written straight into the queue RetroArch takes its sound from, eight engine frames (256 samples) at a time, with the volume applied there. Before, it went into a buffer first and was copied out and cleared 32 samples at a time. The sound is the same, sample for sample, except after a reset that came in the middle of the encoder's eight frames: the queue used to repeat up to a few hundred samples there, and now it does not.

- Savestates now include the Xbox's AC97 sound controller. Before, loading a state left the controller wherever the running session had it, so its playback position no longer matched the game's (in the test, half a second ahead and stopped at the end of its buffers). States made by earlier versions still load, with the controller left as it is, as before.

- Vulkan color upload/readback scratch images now use the native Xbox dimensions instead of reserving the scaled render-target size. A 640x480 RGBA scratch image at 8x needs about 1.17 MiB rather than 75 MiB. Packed depth/stencil conversion keeps its required scaled storage.

- Offset framebuffer scanout no longer uploads the whole background or recomposes an unchanged picture every frame. GPU-only tile changes preserve its existing background. OpenGL allocates mailbox images only while earlier ones are held, rather than three at once. Recently used display modes retain their images within a bounded cache, avoiding repeated allocations and Vulkan drains on a warm mode switch. Incompatible byte layouts read back only their dependent views; independent compatible surfaces stay on GPU.

- RetroArch's thread no longer waits each frame for the emulated audio DSPs to finish their last 32 samples before taking the frame's sound. The core's sound queue now starts with one more 32-sample frame of silence (0.67 ms) to cover it, so every frame hands over the same samples as before, however the threads were scheduled, and the DSPs' last frame runs alongside RetroArch instead of in front of it. A counter of dropped audio frames that nothing read is gone too.

- QEMU's audio layer is gone from the core: about 7,000 lines, with what hung off it. Game audio never went through it: it goes from the Xbox's audio processor straight to RetroArch, as before. What did go through it was thrown away at the end, after real work: the AC97 controller read every sample queued on it out of the Xbox's memory (192 KB a second while it plays), and QEMU's mixer resampled, converted and mixed them every 10 ms of the game's time. The AC97 controller now keeps only what a game can see of it, how fast it takes samples: its position, its buffer-complete status and its interrupts, at the codec's rate in the Xbox's time, exactly as before (checked by a new test). It reads no sample data at all. Also removed: QEMU's generic Intel AC97 card, its USB speaker and audio record/replay code, none of which any Xbox or Chihiro software can drive, the PC speaker's tone generator (its port, which guests time delays with, stays), and the `-audio`/`-audiodev` options that chose host sound drivers the core never had.

- The core's once-a-second check of the running game's title (for the Auto aspect ratio) no longer copies the game's headers into a newly allocated buffer, nor searches the emulated machine's device tree for the EEPROM.

- DVD and hard disk reads no longer allocate memory while a game runs (about seven allocations per read before): the request records, scatter-gather lists and coroutine bookkeeping of a finished read are kept and reused by the next.

- Translating the game's code no longer allocates memory for each new block (about 2,500 times in ten seconds of Ninja Gaiden): the index of translated blocks is a sorted array kept from one code-cache flush to the next, instead of a tree with a node allocated per block. With this, Ninja Gaiden's gameplay no longer allocates in the core at all, except for a few DVD reads.
- OpenGL and Vulkan: frames drawn into surfaces offset inside the displayed framebuffer now appear with their CPU-written borders, instead of a black or stale picture (adapted from xemu PR #2190). Compatible linear color surfaces are composed on the GPU without reading them back to RAM. Other layouts use ordered guest-byte readback, batched on Vulkan where supported, so an older parked surface cannot overwrite newer pixels. Composition images are reused; the ordinary direct scanout path does not allocate them.

- Graphics: a game that clears its depth buffer (or colour) while it has depth writes (or colour writes) turned off now finds the cleared values in memory when it reads them back, uses them as a texture, or saves a state. The Xbox clears regardless of those write settings, as measured on hardware by nxdk_pgraph_tests, and so did the core's GPU, but the core took the picture for unchanged and kept handing out the old contents. Both renderers.

- Game code that writes over code already translated (self-modifying code) no longer allocates memory on each such write; the pages it locks are kept in a small array instead.

- Translating the game's code no longer allocates and frees memory for every block translated (about 17,000 times in ten seconds of Ninja Gaiden): the table of the block's constants is made once and emptied in one step.

- The GPU no longer allocates memory each time it raises an interrupt (a few hundred times in ten seconds of Ninja Gaiden): the callback that raises it is made once and reused.

- The emulated graphics chip no longer draws every frame a second time, the old VGA way, into a picture nothing shows: the core shows what the GPU renders. That drawing allocated memory on most frames and made the game's next writes to the screen's memory take the slow path again.

- OpenGL: when a game reads back a picture it drew into a swizzled texture (render-to-texture effects), the GPU now puts it in the Xbox's swizzled order itself, shrinking it to the Xbox's size on the way at higher internal resolutions, and the driver writes it straight into the Xbox's memory. Before, it was read into a scratch buffer and the CPU shrank and swizzled it pixel by pixel. Depth buffers keep the CPU path.

- Vulkan: a cached texture can now switch from a private image to sampling a compatible render surface in place. Previously, a texture first loaded from RAM or used for feedback kept copying that surface even after it could be sampled directly (one 640x480 image copy per rendered frame in the tested Jet Set Radio Future scene at native resolution). Recorded draws retain their original images until they finish.

- Vulkan: every picture the game draws into (its render targets) now takes half the graphics memory and half the allocations on non-AMD GPUs. Each one used to come with a second, same-size image that the Xbox's memory was copied through on its way in, an extra copy of the whole picture each time; that detour is only needed for a driver bug on AMD, where it stays. Render targets the game drops are also kept for reuse, within the GPU's memory budget, instead of being freed and allocated again.

- Games that wait in a loop for a hardware register to change (the vblank, the GPU) no longer run many times slower when the compiled loop also stores to memory each turn, which game code does when it keeps the value it read on the stack. Such a loop was taken for real work, so the Xbox's time was spent instruction by instruction instead of moving on to the next event: the test ROM's display test ran at 0.08x real time instead of 3.7x. A tight loop reading the same unchanged register over and over is now recognised as a wait however it is compiled, and sooner than before (a plain polling loop runs about three times faster too).

- CPU Boost: repeated STOS memory fills now chain between translated iterations, as MOVS copies do. Each element still uses the normal guest store and instruction-budget checks, with the same debugger, interrupt-shadow and shortened-budget exclusions.

- A game waiting for room in its GPU command buffer no longer keeps a PC core busy spinning while the GPU works through it: reading the GPU's read pointer while the GPU still has commands left counts as a wait, so the core waits for the GPU instead (Jet Set Radio Future's boot: about 2% less time per frame).

- Vulkan: converting depth buffers between the Xbox's format and the PC GPU's (when a game reads its depth buffer back, writes it with the CPU, or uses it as a texture) no longer makes the core stop and wait for the GPU to finish all its work every 1,024 conversions. Depth read-backs now also go to the GPU together with the other read-backs, in one submission with one wait.

- CPU Boost: repeated MOVS copies chain between translated iterations instead of returning to the dispatcher for every element. Each element still performs the normal guest load/store and instruction-budget checks; debugger, interrupt-shadow and shortened-budget blocks retain their existing paths. No host bulk copy replaces the emulated memory accesses.

- The emulator thread no longer takes a lock shared with the GPU thread when a game touches memory the GPU draws into. It used to wait for the GPU thread to finish up to 64 commands first; now it only marks the pages it touched and the GPU thread picks that up before its next command. It still waits when the game reads something the GPU has drawn but not yet written back to memory, and then only for that read-back.

- Vulkan: when several pictures the GPU drew are read back in a row (all of them for a savestate, so every frame with run-ahead; those a texture or a CPU read needs), they are now read back in one go, with one wait for the GPU instead of one wait per picture.

- Savestates are smaller and quicker: loading one takes a quarter less time (Ninja Gaiden Black: 79 ms instead of 104, mid-game) and saving one a fifth less (88 ms instead of 112). The GPU's two inline vertex and index buffers went into every state whole, 4 MB written and read a number at a time, although at the end of a frame they nearly never hold anything; a state now holds only the part in use. States saved before load as they did.

- Vulkan: when a game reads back what the GPU drew (a render-to-texture effect, a screenshot, a savestate), the GPU now writes the picture straight into the Xbox's memory itself. Before, it went through a staging buffer the CPU then copied into the Xbox's memory row by row, and a swizzled picture was copied once more into a scratch buffer and swizzled by the CPU; a depth buffer also took an extra GPU copy into the staging buffer. Now there is no CPU copy at all, and swizzling is done on the GPU. Where the GPU driver cannot use the Xbox's memory directly (no host-memory import, such as on MoltenVK), the old path stays, minus the scratch copy. OpenGL: a swizzled picture read back asynchronously is swizzled straight out of the driver's buffer instead of being copied out first.

- Graphics: a game that renders into a swizzled texture with a surface pitch that does not match its width now gets the picture the Xbox gets. The Xbox ignores the pitch of a swizzled render target and lays its texels out by width and height alone (measured on hardware by nxdk_pgraph_tests); the core used the pitch, so a pitch smaller than a row folded the rows onto each other when the picture was read back, and a larger one made the core treat memory past the surface as part of it, throwing away unrelated surfaces there. Both renderers. Based on xemu pull request 942 by Matt Borgerson.

- CPU Boost uses a 65,536-entry dispatch cache instead of 16,384 entries, reducing collisions and expensive block lookups. The per-CPU allocation grows by 768 KiB; CPU Boost off still uses the original 4,096-entry lookup range. Page invalidation and block-validity checks are unchanged.

- CPU emulation no longer revives a translated block deliberately discarded to learn an I/O instruction boundary. Its guest bytes were unchanged, so the reuse cache kept restoring the old block and forcing the same device access to rewind it again. Ordinary code invalidation still retains block reuse.

- Saving a state is about a fifth faster (Ninja Gaiden Black: 112 ms instead of 142). The state fills only part of the buffer RetroArch gives it (66 MB of 146 MB there), and the core zeroed all of the rest, so the system had to clear every page of it first; it now writes zeroes only where the buffer is not already zero.

- CPU memory writes: updating a clean page's translation flags skips empty MMU modes, matching the earlier GPU dirty-range optimization. Populated primary and victim mappings still receive the same flag updates under the existing lock.

- Vulkan: a depth buffer uploaded from the Xbox's memory (a game writing its depth buffer with the CPU, a loaded savestate) no longer stalls the GPU thread until all earlier uploads have finished on the GPU; the GPU orders them itself.

- Vulkan: uniform-only draw changes reuse their descriptor set, passing the two uniform offsets at draw binding instead of rewriting the uniform and texture descriptors. Texture/shader changes still use immutable sets, and upload-buffer rotation still retires the recording before reuse.

- Reading the Xbox CPU's timestamp counter (rdtsc: games time with it, and the kernel's performance counter is it) is cheaper: the conversion from the Xbox's time used a 128-bit division, a quarter of the time of a loop timing a delay with it; it is now the same value from 64-bit arithmetic. A loop polling an I/O port that keeps the same value (a status port) is a wait too now, as one polling a memory-mapped register already was. About 6% less time per frame on Jet Set Radio Future's boot (lavapipe).

- Vulkan: changing one shader stage's uniforms no longer copies the unchanged stage's block into the upload buffer. Module switches invalidate their own stage; buffer rotation/reset still uploads both. Capacity checks include each stage's alignment padding.

- Games that poll a hardware register in a loop (waiting for the vblank, or for the GPU to catch up) no longer burn the PC's CPU doing it: a loop that only reads the same register and gets the same value is a wait, like the kernel's idle loop, and the Xbox's time moves on to the next event at once. Each such read had also been costing a full exit from the translated code and a rewind of its block; the instructions that read devices now end their blocks, so no read pays that again. Measured on Jet Set Radio Future's boot (lavapipe): 23% less time per frame, the worst frame 318 ms instead of 2.9 s. The core's test suite runs in half the time.

- Performance: GPU memory dirty checks skip empty CPU address-translation modes and avoid touching large TLB metadata for mappings outside the affected range. Write tracking, watchpoints and memory-access behavior are unchanged.

- Ninja Gaiden Black (and any game that waits for its GPU to finish) no longer runs in slow motion with Deterministic Emulation off. While a game waited for its GPU, the core moved the Xbox's time on to its next timer instead of waiting, again and again, so the whole frame passed while the GPU was still drawing (16.5 of 16.7 ms skipped in a heavy scene): the game missed its frames, and each run took about 1 ms. Now the game waits for the GPU, and its time moves on only by as long as the GPU work really took.

- Memory: direct DMA mappings honor GPU surface access callbacks before lending RAM. Pending GPU writes are settled before DMA reads or overwrites the range, preventing a later readback from replacing newer DMA data while keeping the direct transfer path.

- Audio: steady-pitch voices reuse their quantized source step instead of recalculating an exponential every MCPX frame. Pitch ramps, resets and multipass transitions invalidate the cached step.

- Audio: ADPCM voices decode directly from guest RAM for stream blocks and buffered blocks inside one SGE page. Only blocks split across SGE pages use a gather buffer, reducing copies and address translations without retaining guest pointers.

- Tests: the shader seed validation tool links the libretro timing implementation required by CPU feature helpers, allowing the Windows test suite to continue past its shader-tool build.

- Audio: the eight-point resampler exposes its fixed tap loop to the compiler without changing sample accumulation or adding copies. Native x86-64 GCC tests keep identical output while reducing the measured fractional-pitch kernel cost; this is not a whole-game performance claim.

- Audio: natural source endings wait for decoded samples and the eight-point interpolation window to reach the mix before completing the voice, instead of cutting off short voices or their tails during lookahead. Inclusive buffer and stream-segment ends retain their last sample. Persistent stream underruns stay active for refill; explicit stops remain immediate. VP reset clears transient playback history, and a zero-progress fetch cannot stall the frame.

- Audio: register, envelope and LFO pitch changes ramp across each MCPX frame in logarithmic pitch space. Steady frames calculate one source step; changing frames avoid a scratch step array. Voice restart begins at its current pitch.

- Audio: guest MCPX voices use eight-point Lagrange interpolation with a fixed-point source cursor instead of the Hermite approximation. Circular history avoids shifting samples, and integer source positions bypass interpolation.

- Vulkan: when a game's CPU reads a picture the GPU drew (a screenshot for a save, effects done on the CPU), the read-back buffer is no longer mapped and unmapped each time, and only the rows read are made visible to the CPU instead of the whole 64 MB buffer.

- Audio: both voice LFOs now modulate volume, pitch and filter cutoff with signed depths and optional delays. Previously ignored delay/depth writes are handled, explicit mute remains silent, and processing reads each packed LFO word once per frame.

- Audio: DLS2 and ParaEQ cutoff changes move across each 32-sample voice frame. Existing coefficient storage holds the next starting value, avoiding duplicate endpoint arrays; restart and re-enabled filters begin at their current target.

- Audio: the filter envelope now bends DLS2 and ParaEQ cutoff using the signed cutoff scale, including the mono cascade and null-HRTF filter paths, without another sample frame.

- DVD reads go from the disc image straight into the Xbox's memory, the whole read at once, as the hard disk's already did. They went in 128 KB pieces, each read into a buffer allocated for it, copied into the drive's own buffer and copied again into the Xbox's memory: two copies of everything a game loads from its disc. On Android, where RetroArch hands the core its content through the storage framework, the image's reads also no longer go through a buffer allocated for each.

- Audio: volume and envelope changes ramp across each 32-sample MCPX frame, including first-frame fade-in and the DSP-off output. Integer ramp steps replace per-sample rounding calls; no extra sample frame is copied.

- Audio: envelopes use measured phase lengths and quantized levels; attack and decay start from zero, release has its measured tail, and an inactive filter envelope contributes no pitch modulation. Envelope processing reads only parameters needed by its active phase.

- Audio: voice attenuation follows the measured MCPX curve, including the quiet tail and silence at 63 dB. A shared constant table replaces per-route exponential calculations.

- Audio: spatial voices now apply independent I3DL2 direct and room filters in modes 1-3; room sends 5 and 7 use the room filter. Processing reuses the discarded source-channel slot instead of allocating or copying a room frame.

- Audio: ParaEQ modes now apply their frequency, signed gain and Q fields, including the DLS2/ParaEQ cascade for mono voices. The filter operates in place and voice restart clears its history.

- Audio: DLS2 filters use measured coefficient and state rounding, retain their intended gain and resonance, and no longer apply an artificial waveshaper or output clamp. Mono 2D filter parameters are computed once for both histories.

- HRTF: both ears share one mono history and borrow the active entry during processing, removing duplicate history writes and a target-parameter copy while retaining independent ear delays and gains.

- HRTF: edits to active entries and changes of handle take effect on the next processed frame; tap gains move across that 32-sample frame. A restarted voice begins at its current entry rather than stale coefficients.

- HRTF: 3D voices use channel zero, routes 0-1 carry the left ear and 2-3 the right, while routes 4-7 retain the dry voice. Null HRTF entries silence only the ear routes and select the existing 2D DLS2 behavior. All routes use their mix bin headroom; HRTF bypass avoids a frame copy.

- The Xbox's CPU runs on while its GPU draws, as on the console. The core used to stop the Xbox's time whenever the GPU's thread had work, so a frame cost the CPU's work plus the GPU's (about half of each frame was spent stopped, measured on Jet Set Radio Future); now they overlap, and at the end of each run the core waits for the GPU's thread to finish what the frame gave it and to draw the display from it, so each run still hands over the picture drawn in it: no repeated frame and no frame of delay. System > Deterministic Emulation (off by default) brings back the old behaviour, where every run of a game is the same however fast the PC is, for Run-Ahead and netplay.

- Audio: the emulator worker mixes directly into the DSP output during parallel frames too, avoiding a redundant 4 KiB scratch clear and full-buffer accumulation each frame.

- Audio: nonstandard multipass bins, uncleared submixes and interleaved source lists run in voice order instead of asserting. Serial frames mix directly into the DSP buffer, and parallel scheduling reads each voice dependency once.

- HRTF: filter taps retain their hardware gain and use the measured sign-magnitude minifloat format; updating a zero left-ear filter also updates the right ear.

- Audio: multipass submixes restore their voice format headroom (up to 42 dB previously lost); mix-bin conversion rounds halfway values toward positive infinity to match hardware.

- Audio: setting DSP output buffers no longer overwrites voice sample addresses, and an inactive linked voice with its trap disabled no longer aborts the core.

- A game that black-screened after the Xbox logo on every boot after RetroArch crashed or was killed with it running (Jet Set Radio Future, Ninja Gaiden Black) starts again without Trim HDD on Close: the core marks the hard disk image open while content runs, and finds the mark at the next load when the last session never closed. It then empties the cache partitions X, Y and Z before the game starts - they only ever hold caches the games rebuild - since a session cut off mid-write could leave them naming data that never reached the image, and the game read its broken cache back. C and E, the system and the saves, are not touched.

- A reset (RetroArch's Restart, and the reset a savestate load starts from) with a game's audio running crashed the core: the APU's global registers were cleared but its two DSPs kept running their program against them, and the next audio frame divided by a FIFO of no size (or walked past an empty page table). The reset now stops the DSPs' thread for its frame, clears the processors' registers too and resets both DSP cores, as the hardware's reset does.

- The emulator thread's hold on the GPU for a reset, a savestate or a renderer switch is a request count and two eventcounts: the GPU thread parks between two batches, says so, and sleeps until the hold is released, where it signalled a condition variable under the FIFO's lock and the holder took both locks. The renderer's own lock and condition variable around the frontend's framebuffer are an atomic flag and an eventcount. The surface scale change halts the pusher with the flag alone. A one-time message to stderr at the first flip stall is gone.

- Vulkan: a game's picture went black, or froze, when the game showed a frame without drawing to it again for a while - a loading or title screen, a movie the CPU writes into the front buffer (Jet Set Radio Future after the Xbox logo). Since the display is drawn at the guest's flip, nothing marked the front buffer as on screen any more, so after five frames it was dropped as an old surface; and a front buffer the CPU wrote, or a change of display mode, did not count as a new picture. The display now marks it at every look, and redraws when the CPU wrote the front buffer or the mode changed, as OpenGL's display does.

- Vulkan: a game that cleared the screen and then drew with nothing else changed drew with the clear's pipeline, which has another layout and none of the dynamic states a draw sets; NVIDIA's driver crashed on it (Jet Set Radio Future at boot, since the pipeline-dirty fix above stopped every vertex-array draw from looking its pipeline up again, which had hidden it). The clear's pipeline now always counts as changed for the next draw, and a pipeline evicted from the cache - a pipeline the worker made landing in its place - is never bound again from a stale pointer.

- Vulkan: with dynamic vertex input (every desktop driver), a draw with a vertex array counted its pipeline as changed every time - the key carries no vertex descriptions in that mode, and the check compared the live ones against the key's zeros - so each draw rebuilt, hashed and looked up a 3 KB pipeline key for nothing; the check skips the descriptions in that mode. The shader state is hashed once per change, not twice.

- The frame reaches RetroArch without the frontend's thread waiting for the GPU thread, on either renderer. Vulkan: the GPU thread draws the display when the guest moves the scanout (its flip), into the next of the renderer's own frame images, and publishes it; retro_run takes the last published one - no lock, no wait - and repeats the last frame when nothing new was drawn, asking the GPU thread for another look (a front buffer drawn in place, the video overlay). Before, every retro_run took the FIFO's lock, asked the GPU thread to draw the display into the frontend's image of the moment, and waited for it. OpenGL: the front-buffer ticket passes through a three-slot mailbox with no lock, the surface references are atomic counts freed on the render thread, the UI's fence is swapped atomically, and the first frame no longer waits for the render thread (it is taken at the next run).

- A request another thread makes of the GPU thread and waits for - a flush, a display sync, a surface download for a CPU read, the dirty surfaces before a savestate, the shader cache or seed written out at shutdown, a renderer switch - is a flag and a libretro-common eventcount, where it was a flag and a QEMU event with a lock taken around the asking; the requester takes no lock. The OpenGL shader cache's shutdown writeback released its waiter only when the list file could be opened; it does so either way now.

- The guest's PGRAPH and PFIFO register reads and writes take no lock: every register is one atomic word, the interrupt words are changed with atomic bit operations by the vCPU (the ack) and the GPU thread (the raise), the flip counter in NV_PGRAPH_SURFACE with compare-and-swaps by both, and a context restore by the driver is taken by the GPU thread at its next method, which then reloads the switch registers and counts every register as changed. The GPU thread's "waiting for a NOP" and "waiting for a context switch" are the interrupt bits themselves, not flags beside them (a savestate keeps its two bytes, unused). A one-time message to stderr at the first flip is gone. The frames are the same on both renderers.

- The GPU thread's wake-up is lock-free: a kick (the guest's pushbuffer PUT write, the vblank, the display asking for a frame, a surface sync) sets a flag and notifies an eventcount, where it took the FIFO's lock and signalled a condition variable; the thread prepares its wait under the lock and commits it without, so no kick is lost and no kicker waits for the thread. The guest's pushbuffer registers (PUT, GET, REF) are read and written as single atomic words, with no lock at all, where every write took the FIFO's lock the GPU thread was holding. The GPU thread runs the pushbuffer's methods in batches of 64 under the two locks it used to take and release around each (four lock operations a method, 14,000 methods a frame in Dead or Alive 3), letting both go between batches and at once when a guest-side thread wants one (`pfifo_guest_lock`: a register access from the vCPU, a display request), so no one waits longer than before - the method under way - and the thread spends 60,000 fewer lock operations a frame. The frames are the same on both renderers. Measured on lavapipe, where a method is a software draw and the vCPU's waits for the GPU's locks swing with the machine's scheduling, the wait totals are within their run-to-run spread; the gain is the render thread's lock traffic, which a real GPU's frame budget feels.

- The code is the core's only: every `#ifdef LIBRETRO` is gone, with the standalone's side of each (QEMU's `main()`, the wall-clock vblank and flip timers, the standalone's thread and interrupt paths, its timed waits), and the `LIBRETRO` define with them. The source reads as what runs. (Merges of upstream xemu now conflict where upstream touches a line that was in one of those branches; the resolution is the core's side.)

- No allocation on the surface and texture paths mid-game, on either renderer. What was allocated and freed as surfaces and textures came and went now comes from pools made at the renderer's start (`hw/xbox/nv2a/pgraph/pool.h`): the surface bindings (both renderers), OpenGL's texture bindings, its query reports (one per report the game asked for, each frame) and the display's tickets. The copies a surface goes through - a swizzled surface written back to RAM, OpenGL's unswizzle and pitch repack on upload, its surface-to-texture read and the video overlay's YUV conversion - go through buffers kept for the renderer's life, sized at start for a 1024x1024 32-bit surface and grown only by a larger one. The debug labels of Vulkan images are formatted on the stack. The frames are the same (Dead or Alive 3, both renderers).

- Vulkan: a game with a learned seed of more shader states than the first-meet worker's ring holds asserted at boot (`put == sizeof(d)`, shaders.c): the seed was queued whole, the worker compiled it all, and the ring that hands the modules back to the render thread - drained only when a draw looks - overflowed. The queue is now bounded by what has been drained (a ring's worth of states at a time), the seed is fed from a list a ring's worth per flip until it is through, and a module the ring cannot take is dropped (the state then draws as its sibling) rather than asserted on. Reproduced here with a 9,334-state seed.

- Vulkan: a state met for the first time no longer compiles its pipeline on the render thread. Its shaders already came from a worker while the draw used the state's dynamic sibling; now the pipeline does too: once the words land, the draw path hands the whole pipeline (the sibling's key with the state's own shaders) to the pipeline worker and keeps drawing with the sibling, and the state is switched to once its pipeline is in the cache. On a real driver that compile was a few milliseconds on the frame per new state, each session, for the states the seed and the pipeline cache did not cover. The draw path no longer waits on any worker: the fragment half that the fork compiled on the worker while the render thread compiled the vertex half (then waited for) is compiled on the render thread with the rest, for the states that have no sibling and no seed. The pipeline worker (`vk-pipe`) and the seed library pump are one thread fed through a lock-free ring (release/acquire counters, an eventcount to sleep on; the two mutex and condition-variable pairs are gone); at the renderer's end what is queued is skipped and only the compile under way is waited for, the same for the shader worker. Verified on lavapipe (Dead or Alive 3's frames identical with and without; 22 states landed ahead in a 300-frame fight, none compiled twice); the hitch it removes is only measurable on a real GPU.

- Vulkan: the GLSL to SPIR-V compiler takes `out` and `inout` function parameters. The geometry shaders of games that draw quads (`calc_quadz`, two `out mat4`s) use them, and the compiler refused them, so those games asserted at their first draw - Dead or Alive 3 on a real GPU among them, which the lavapipe runs here never reached. Every Vulkan shader of the shipped seed dictionary (74,614, for every state the games are known to meet, both push-constant variants) now compiles; the test suite runs them all (`libretro/tests/seedshaders.c`, `make seedshaders`, in `run.sh`), each distinct module passes the Vulkan validator and reflects as glslang's did. A shader the compiler still refuses is written to `shader_compile_failed.glsl` next to the session log, which names the line and the reason.

- The test harness measures stutter (`harness --stutter`): per run, `retro_run`'s time on the CPU and the frame's time on the GPU - a timestamp the GPU writes once it is through with the frame (a Vulkan timestamp query in the harness's readback, a GL timer query), never waited for - reported as mean, median, 99th percentile, max, the runs over twice the median and the five worst, so a change is judged on its worst frames and not its average; `--csv` then carries both times per run.

- Loading a savestate reads it where RetroArch hands it over: QEMU's state reader (`QEMUFile`) takes its 32 KiB window straight over the state instead of copying the state into its buffer 32 KiB at a time first, so a RAM page is copied once (into the guest's RAM) and what a device's loader takes in place is not copied at all. One pass over the state fewer (79 MB for an Xbox game, more for Chihiro); the load's time on this machine is within its run-to-run noise either way, as the load is mostly elsewhere (the reset, the devices, the TLB and translated code the RAM load flushes).

- Vulkan: the shaders are compiled to SPIR-V by the core's own compiler (`hw/xbox/nv2a/pgraph/spv`, plain C, one pass), and glslang is gone from the core. The compiler takes the GLSL the NV2A generators and the renderer's compute and display shaders write - and only that: a construct they do not write is an error, not a guess - and makes SPIR-V 1.5 or 1.6 that the Vulkan validator passes and that reflects (sets, bindings, blocks, offsets, strides, locations) exactly as glslang's did. On this machine it compiles the 41 shaders of a Dead or Alive 3 fight in 0.18 ms each on average where glslang took 7.7 ms: 42 times faster, so a shader the game meets for the first time costs a fraction of a frame instead of most of one. The first-meet worker that compiles unseen states off the render thread now hands the words over through lock-free rings (libretro-common's SPSC queue and eventcount; the mutex and the condition variable are gone) instead of writing a `.spv` file the render thread then read back from disk: the `vk_shader_cache` directory is no longer written or read. Both GPUs (GPU boost on and off) compile this way. The frames are pixel for pixel what glslang's shaders gave (Dead or Alive 3, 120 frames hashed, on lavapipe; the compiler has not run on a real GPU here). The Linux build needs no `glslang-dev` or `spirv-tools`; the Windows build no `deps/glslang`; the meson builds for macOS and Android no glslang subproject or package.

- Files the core reads whole are read where they lie: libretro-common's filestream maps them (POSIX mmap, Win32 file mappings) and the parser, the driver or the comparison reads the page cache in place, with no buffer of the file's size allocated and filled first. Chihiro: the netboot image is mapped once for the session when the game is put in the machine, and every savestate - saved or loaded - diffs the DIMM against that mapping, where each one used to allocate a buffer as big as the DIMM, read the whole image into it and CRC it (a few hundred MB, twice per save and load); its CRC is taken once. Also the shader seeds, the OpenGL shader and module caches (the driver takes the program binary straight from the file), the Vulkan pipeline cache and the network firmware's version. Where files cannot be mapped the file is read in one call instead. The game's disc and HDD were already read by QEMU's block layer straight into the guest's RAM (DMA) and stay so. `libretro.h` and `libretro_vulkan.h` live in `libretro-common/include`, as in RetroArch.

- libretro-common's inflate (the seed dictionary, the HDD image's compressed clusters) synced from RetroArch, where it got faster: a 4 MiB binary decodes at 375 MB/s on this machine (338 before), the seed dictionary's kind of data at 272 (226), stored blocks at 1.7 GB/s (1.1), and a gzip header that an input slice ends inside no longer fails the stream.

- zlib and xxHash are gone from the core; libretro-common's own code does what they did, identical in every value. Hashing (`fast_hash`: shader states, texture and surface keys, the shader cache's file names, the seed dictionary) is libretro-common's XXH3, which picks AVX-512, AVX2 or SSE2 at run time instead of the SSE2-only build of xxHash the core carried: the same hashes, three times the throughput here. The Chihiro DIMM image's CRC-32 is libretro-common's carry-less-multiply CRC: twelve times the zlib 1.3.1 the Windows build carried. The seed dictionary, compressed qcow2 clusters (the shipped HDD image is compressed), `gunzip` and the guest memory dump use libretro-common's inflate and deflate; its inflate runs half as fast again as that zlib 1.3.1 on this machine and a quarter slower than a distribution's patched zlib. The Linux build needs no `zlib1g-dev`, the Windows build no `deps/zlib`, and the Windows build's unused copy of miniz is gone. `ui/libretro.h` is RetroArch's current header. (The meson builds for macOS and Android still link zlib for the rest of QEMU.)

- Vulkan: the GPU is no longer waited for at every flip. At each frame's flip the GPU's thread submitted the frame and waited on the CPU until the GPU had drawn all of it (and the emulator thread, with nothing to do while the guest waited for the GPU, waited behind it): a frame cost the game's CPU time plus its GPU time, one after the other. Now the flip submits and goes on; the guest starts its next frame while the GPU draws this one, and the one wait left is the ordinary one of a double-buffered renderer, when a frame's command buffer is to be reused and the GPU is still two submissions behind. What the wait used to make safe is handled as submissions retire instead: each slot has its own half of the descriptor sets; resources evicted mid-frame (pipelines, samplers, images) are destroyed once the last submission that could use them has retired; the frame's GPU time (which decides how often the renderer submits early) is read back from the submissions that have retired, through a ring of timestamps. The display's draw, which reads the frame's surface, is ordered after the frame on the GPU rather than waited for. With Real hardware speed on (standalone only) the flip stays synchronous, as its fragment queries are read there. Verified for correctness on lavapipe (frames identical, no validation errors, savestates); the gain is on a real GPU, which this machine has none of.

- Vulkan: swizzled textures and surfaces are unswizzled by the GPU. A compute shader reads the Morton-ordered texels straight from the Xbox's RAM (its buffer) and writes them out linear into a 24 MB device-side ring, from which they are copied into the image; an 8-bit palette texture is looked up through its palette on the way. Nothing of a swizzled level passes through the CPU any more - the last CPU pass on the texture path. YUV and R6G5B5 textures, the few that need a conversion the shader does not do, still go through the CPU and the staging ring, as does everything where the RAM could not be imported. The pictures are bit for bit what the CPU made (Dead or Alive 3, hashed).

- Vulkan: the core offers version 2 of libretro's context negotiation interface (`create_instance`, `create_device2`): RetroArch makes the instance and the device through the core and adds its own extensions and features to them on the way, which is how it gets its low-latency path (NVIDIA Reflex through `VK_NV_low_latency2`, AMD Anti-Lag) and its video queues on the core's device. A frontend that knows only version 1 is answered with version 1, as before (the core asks which version the frontend supports; one too old to be asked gets version 1). `ui/libretro_vulkan.h` is RetroArch's current header. The core's tests run the Vulkan context both ways.

- OpenGL: DXT1/3/5 textures are uploaded as they are (`glCompressedTexImage`, with `GL_EXT_texture_compression_s3tc`, which every desktop GL has) straight from the Xbox's RAM, instead of being decoded to RGBA8 on the CPU, and linear textures go up straight from the RAM too; a swizzled level is unswizzled into a scratch buffer the renderer keeps (grown to the largest level once, never allocated per upload) instead of one `malloc`ed and freed for every level. Without the extension the CPU decode stays, into the scratch.

- Vulkan: the Xbox's RAM (64 MB, or Chihiro's 128 MB) is imported as a Vulkan buffer where the GPU can take host memory (`VK_EXT_external_memory_host`: NVIDIA, AMD, Intel and Mesa drivers have it), and what the GPU can take as it lies there is copied straight out of it: DXT textures where they go up as BC, linear textures and linear surfaces (their rows the pitch apart). No pass through the CPU and no staging for those; swizzled textures and surfaces still go through the staging ring, unswizzled. Without the extension, or if the driver cannot import the RAM, every upload goes through the ring as before.

- Vulkan: texture and surface uploads no longer wait for the GPU or allocate. Every upload waited on the CPU for the previous one's command buffer to finish before it could reuse it and its staging buffer (a GPU round trip per texture), decoded or unswizzled each mip level into a buffer `malloc`ed for it, then copied that into the staging buffer, mapping and unmapping it each time. Now eight single-time command buffers rotate, each with its own fence, and a 64 MB staging ring stays mapped: a level is decoded, unswizzled or copied straight into the ring, the command buffer is submitted, and the only wait left is when the ring is full or the GPU is eight uploads behind. Where the GPU samples BC (`textureCompressionBC`; every desktop GPU), DXT1/3/5 textures are uploaded as their blocks are, as BC1/BC2/BC3, instead of being decoded to RGBA8 on the CPU - a quarter to an eighth of the bytes, and no decode; a cubemap's border crop is a proper top-left crop now. Where the GPU has no BC the CPU decode stays, into the ring. Surfaces uploaded from the Xbox's RAM are unswizzled straight into the ring too. The display's descriptor set is one of eight, as its command buffer is no longer waited for before the next frame's set is written (the validation layer flagged this after the previous change).

- A frame less of lag: the guest's vblank now comes just before the end of each run of guest time (1 ms of it before, the time its vblank interrupt takes to flip), not at the start. The frame the game drew in a run is flipped at that vblank and handed to RetroArch when the run is done - drawn between two vblanks and shown at the next, as on the Xbox. Before, the vblank at the start of a run flipped the frame drawn in the run before, so RetroArch got every frame one run late: the pad RetroArch read at the start of a run reached the screen two runs later, now one. The frames themselves are the same (the same sequence hashed on Dead or Alive 3).

- Vulkan: the frame goes to RetroArch without the emulator waiting for the GPU. The display was drawn into an image of the renderer's, copied into the frame image of RetroArch's sync index, and the GPU's thread then waited for the GPU to finish all of it (and the emulator thread waited for the GPU's thread) before the frame was handed over, every frame: the game's next frame could not start on the CPU until the GPU had drawn this one. Now the display is drawn straight into RetroArch's frame image, the command buffer is submitted and handed over as it is, and RetroArch's own work on the frame is ordered after the draw on the GPU: by the queue where the renderer draws on RetroArch's queue, and by a pair of semaphores the renderer owns where it draws on a queue of its own (never by semaphores handed to RetroArch, which a frame skipped under fast-forward would leave hanging). The copy is gone too. The frames are pixel for pixel what they were (checked on Dead or Alive 3, 120 frames hashed through the core's tests on lavapipe).
- The core's test harness has a Vulkan mode (`harness --vulkan`), a Vulkan context as RetroArch's vulkan driver gives one: the device made by the core's negotiation interface, the frame an image the core hands over, read back through a command buffer per sync index on the shared queue, under the queue lock, with `--hash-video` and `--shot` working as on OpenGL. `run.sh` runs the idle guest on it where there is a Vulkan device (Mesa's lavapipe will do; CI installs it) and skips it where there is none. The Windows harness prints its lines without carriage returns, which `run.sh`'s checks of the pad test did not match under Wine.

- The DSP JIT runs on AArch64 too (Linux and Android builds, and Windows on ARM): the translator is one for all hosts, and each host's instructions are in a file of their own (`hw/xbox/mcpx/apu/dsp/jit/host_x86.h`, `host_a64.h`). Checked with `dspdiff` under qemu-aarch64 on the test program and on Dead or Alive 3's GP and EP programs: the same state as the interpreter after every frame. Android builds had run the interpreter, and had no DSP JIT option; they have the JIT and the option now.
- `libretro/tests/dspdiff` (`make dspdiff`) runs a DSP program on the interpreter and on the JIT side by side and compares the whole DSP state after every frame; `libretro/tests/run.sh` runs it on the test ROM's GP program. It takes a dump of a game's DSP too, so a JIT bug in a game's program can be pinned down without the game.
- The DSPs' DMA converts the DSP's words straight into and out of the Xbox's RAM, page by page, with no buffer in between (it went through a 24 KB scratch buffer each way, and read or wrote the DSP's memory a word at a time through a function call); the sound engine's mixbins go straight into the GP's mixbuffer and the GP's 32 output samples straight into RetroArch's queue (both went through a function call per word, the output through a copy as well); and the EP's output lands in the DSP thread's buffer as the DMA makes it instead of being copied there. The sound is bit for bit what it was.
- The APU DSP's JIT is the core's own, in C (`hw/xbox/mcpx/apu/dsp/jit`), in place of the prebuilt Rust library (mborgerson's dsp56300, Cranelift) the core downloaded at build time. It translates the DSPs' programs to x86-64 code a block at a time on the interpreter's own state, instruction for instruction and flag for flag (the interpreter and the JIT leave the same registers and memory after every frame, checked on Dead or Alive 3 and the test program), with the accumulators in host registers, the condition codes computed once for a run of operations, REP loops as loops, DO loops and branches going straight to the next block, and the code of a program that rewrites itself dropped a word at a time instead of all of it. On the test program (16 x 4096 MACs a sound-engine frame) it runs 2.5 times real time where the Rust JIT ran 1.7 and the interpreter 0.4; in a Dead or Alive 3 fight the DSPs' thread takes half the CPU time it took on the Rust JIT and a third of the interpreter's. On hosts the JIT has no code for yet (AArch64) the interpreter runs, as before on Android. Nothing is downloaded at build time any more, `make HAVE_DSP_JIT=0` is gone, and the Windows DLL no longer carries the Rust runtime.
- Closing content stops and frees the APU's DSP thread and both DSPs, which were left running and leaked with every load, and frees the sound queue; the DSP DMA no longer grows a buffer with `malloc` on the DSP thread (leaking the old one each time). Content loaded after another (Vulkan) has sound again: a leftover flag from the first content left the new one's output point unset, so it played nothing.
- A stick pushed fully up no longer reads as fully down (Jet Set Radio Future turned round instead of running forward; halfway up worked): RetroArch's full up is -32768, and turning it the Xbox's way up overflowed a 16-bit value. It is 32767 now, on both sticks.
- Sound no longer stutters. A sound-engine frame that fell while the game held a voice locked (it was changing it) was put off, and one put off past the end of the video frame left that frame short of samples and the next one over: a dropout of up to a video frame about every second in games that lock voices often, worse under fast-forward and after a state was loaded. A locked voice now sits that frame out instead, as the engine keeps its tick. The sound's queue also starts with two engine frames instead of one, since the 25 or 26 engine frames in a video frame against its 800 or 801 samples could leave it one short at the worst phase.
- The sound goes to RetroArch without copying: the APU's DSP thread (or the voice processor, with APU DSP Emulation off) writes each frame's samples straight into the queue RetroArch is handed a pointer into, with the volume applied on the way, where before every sample was copied three times (into a frame buffer, through the volume, into the queue) and once more out of it. The DSP thread's input (the voices' mix) is written by the voice processor into the thread's own buffer too, instead of being copied over. The engine's frame no longer waits for the DSP thread before mixing the voices: the two overlap, the mix of one frame alongside the DSPs on the one before.
- libsamplerate is gone. The core never resampled its output (48 kHz, raw, as the Xbox makes it); the library was only the APU's per-voice pitch, every voice's samples played at its rate through a sinc filter, which allocated at the first play of each voice. That is now a 4-point cubic interpolation in the voice processor, allocation-free. Linux builds no longer need `libsamplerate0-dev`, Windows builds one library fewer.
- Sound with APU DSP Emulation on no longer crackles: the DSP thread's encoder rewrote the output every 8th sound-engine frame while the engine was reading its frame of it, so every 8th frame could come out garbled or silent, and a fast PC hit it most. The engine now reads its frame before the thread is started on the next.
- The core is ParaLLEl Xbox: `parallel_xbox_libretro.so` / `.dll`, core name `parallel_xbox`, "Microsoft - Xbox / Sega Chihiro (ParaLLEl Xbox)" in RetroArch. Its files stay under `system/xemu/`, and its options keep their names, so nothing of yours moves. The Windows build no longer links libatomic, which nothing in the core used.
- The analog sticks and triggers work: the core now tells RetroArch its ports take an analog RetroPad ("Xbox Controller"), without which RetroArch answered every stick read with zero. Rumble was already reaching RetroArch; the core's tests now drive the sticks and the motors through the Xbox's USB pad both ways.
- The APU's DSPs (the GP and the EP) run on a thread of their own, one sound-engine frame (0.67 ms) behind the engine, so the game's sound programs no longer hold up the emulator thread: with APU DSP Emulation on, a Dead or Alive 3 fight took 18% less of it. A game's own reads and writes of the DSPs wait for the frame under way, which is short.
- The game's indirect jumps and returns look their target up inline, as CPU Boost does for standalone: QEMU had kept them on a slower helper call under instruction counting. About 15% more of the game's code runs a second (Dead or Alive 3 in a fight, 111 to 133 million instructions a second on the test machine).
- The Xbox kernel's idle thread, which spins with interrupts toggling ("sti; nop; nop; cli; cmp; je") rather than halting, is recognised as waiting after a few turns (16 block ends with nothing stored), not after 8192 instructions: a game that has done its frame's work and waits for the GPU or the next vblank now costs nothing on the CPU while it waits, where before the idle thread ran 7.6 million times a second through the emulator (about half the core's time per frame in Dead or Alive 3's title screen, measured). While the GPU has work the game may be waiting for, the game is parked, with its time standing still, until the GPU is done, instead of spinning.
- The core's tests read the pad through the Xbox's USB controller the way the kernel does (`libretro/tests/rom/pad.c`), so a change that stops RetroArch's input from reaching a game is caught.
- Waiting is skipped: when the Xbox's CPU runs 8192 instructions that store nothing and touch no device, it is waiting (the kernel's idle thread spins like that, and so does a game between its frame's work and the next vblank), and its time moves on to the next event instead of being emulated instruction by instruction. Before, with the Xbox's time counted in instructions, a frame cost the full count of a real Xbox's CPU even when the game had nothing to do, 20 to 26 ms on a Ryzen 9 9950X3D, 38 to 56 frames a second and RetroArch's Core latency of 20 to 26 ms; now a frame costs the game's own work. A wait on something the GPU or the disk is doing is not skipped, it ends when the work does; a loop timed on the TSC is run in full.
- Chihiro: the media board's V850 and the network board's MIPS CPU catch up with the game's time when a millisecond of that time has passed, instead of looking every millisecond of the PC's clock.
- The Xbox's time is counted in its CPU's instructions (1.977 ns each, the pace of a Pentium III on game code that standalone's Real hardware speed uses), not by the PC's clock. Before, the game's time passed as the PC's while its CPU ran, so a frame always took at least 16.7 ms of real time whatever the PC: the core took about 20 ms a frame (RetroArch's Core latency), a game ran at 49 to 56 frames a second instead of 60 when the sound's DSPs or the GPU added their time on top, and fast-forward did nothing in a game that keeps its CPU busy. Now a frame takes only as long as the PC needs for the game's work in it, and fast-forward goes as fast as the PC can run the game. The game's speed, its sound and what it computes no longer depend on the PC's speed or load: the same frames do the same work, run flat out or paced.
- Nothing in the core waits on a clock any more: RetroArch's thread waits for the frame to be done, not at most a second; the GPU's thread waits for the host GPU to finish an occlusion query instead of looking every millisecond; a renderer switch waits for the switch, not at most 5 seconds; and the GPU's vblank and flip timers on the PC's clock are gone from the core (its vblank opens each frame of the game's time, as before). While the game waits for the GPU or a disk read, its time stands still until the work is done.
- Audio > APU DSP Emulation is on by default (standalone has it off), where the core has the DSP JIT (every build but Android's): the game's own sound programs run on the APU's DSPs, as on an Xbox, so effects such as reverb and the encoder's output are the game's. The JIT runs them fast enough (2.8 times real time on a heavy program). Options saved before keep their value: RetroArch's Reset Options, or the option itself, turns it on.
- Windows builds with the Makefile too: `make` in MSYS2's MINGW64 shell, with nothing installed but the compiler, builds `xemu_libretro.dll`, every library it links (GLib, libslirp, libepoxy, libsamplerate, zlib, glslang) built from source and linked in. The DLL needs only Windows' own DLLs, and exports only the libretro API (meson's build exported GLib's too). libsamplerate has only the converter the APU uses, which leaves 9 MB of unused filter tables out.
- The core builds with a plain Makefile (`make`), without meson, ninja or python, on Linux x86_64 and aarch64; the code QEMU's build generates is pregenerated in `libretro/gen`. Its builds run the guest's CPU about 6% faster than meson's: QEMU's trace points compile to nothing instead of being checked at run time, and it leaves out QEMU's hardening flags (zeroing every local variable, clearing registers on every return), which a game console's emulator has no need of. Windows, macOS and Android are still built with meson.
- Savestates are real RetroArch states: the whole machine (CPU, devices, the Xbox's RAM, what the GPU had drawn) goes into RetroArch's state file, about 8 MB to 79 MB before RetroArch compresses it. Before, every slot was the same snapshot inside the HDD image, as big as the RAM, and RetroArch's file held only a 4 KB marker; the HDD image also could not be trimmed while it held one. That snapshot is removed from the HDD when content starts, so states saved by earlier versions no longer load. The hard disk's contents are not in a state (they would make every state as big as all the game has written): when a state is loaded after the game has written to the disk since it was saved, RetroArch shows a warning.
- The machine no longer allocates a second, unused copy of the Xbox's RAM (64 MB, 128 MB on Chihiro and debug kits).
- Audio > DSP JIT is on by default (standalone has it off): with APU DSP Emulation on, it runs the game's sound programs about 5 times faster than the interpreter, with the same sound. Builds without the JIT's library (Android) no longer show the option, which did nothing there.
- The Xbox's time no longer passes while the core emulates its devices between the guest's instructions. With APU DSP Emulation on and a sound program heavier than the host could run in real time (on the DSP interpreter, or a slow PC), each piece of sound took longer than the 0.67 ms it covers, which made more of them due than were done: the game slowed to a frame a second instead of running somewhat below full speed. The game's CPU now also gets its full frame of time, which the devices' work had taken a little of.
- The core no longer does process setup in RetroArch's process: it installed signal handlers (on Windows a console Ctrl handler that slept 10 seconds), turned off the buffering of RetroArch's stdout and stderr, and raised the file descriptor limit.
- The guest runs on RetroArch's frames: each frame RetroArch asks for runs exactly one frame of the Xbox's time (1001/60 ms) and hands over that frame's picture and its 800 or 801 samples, no more and no fewer. The sound's pitch and pace are the game's whatever the host's speed, without the crackles and gaps that came from the sound being made by the PC's clock and the frames by RetroArch's. Fast-forward, slow motion, pause and the menu now apply to the game itself: it stops between frames (a game no longer runs on while the menu is open, Akrido's Ninja Gaiden dirty disc error after the menu), and while the Xbox has nothing to do its time moves straight on, so fast-forward goes as fast as the host can run the game. The core declares the Xbox's exact NTSC rate, 59.9401 frames a second.
- The pads are read once a frame, when RetroArch polls them, not from the emulator's thread in the middle of a frame, where RetroArch does not expect it.
- Audio > Audio Volume works: it scaled nothing in the core.
- Audio > Audio Thread is gone: the sound comes with the frames.
- Audio > Voice Processor Threads Auto is up to 4 threads (half the logical CPUs), not one per logical CPU.
- The log lines every 300 frames about the time a frame took are gone, with the waits they measured.
- The Xbox's RAM is the core's system memory for RetroArch (cheats, RetroAchievements' memory inspection).
- SDL is gone from the source: the standalone's SDL display, input and GL context code, SDL3 as a subproject, and the Xbox Live Communicator, which played and recorded through SDL and was never in the core.
- QEMU's host audio drivers (ALSA, CoreAudio, D-Bus, DirectSound, JACK, OSS, PulseAudio, PipeWire, SDL, sndio, Spice, WAV and the null driver) are gone: the core's one audio backend is the frontend. The Xbox's AC'97 was put on a host driver of its own: DirectSound on Windows and CoreAudio on macOS builds.
- Internal Resolution Scale is Internal Resolution Scale (Restart), taken when the content starts: raised while running above the scale it started with, it made RetroArch rebuild its video context and the core crashed (NNshi).
- New category Controls, after Audio: Rumble (Player 1) and (Player 2), on by default, turn off everything that rumbles that player's pad, the Xbox games' and a Chihiro racing game's force feedback; Analog Dead Zone (Player 1) and (Player 2), 0 to 30%, 10% by default, for both sticks, Xbox and Chihiro alike, with the rest of the travel scaled up to full (OutRun 2 stopped at a drive board error when the stick moved during its test) (NNshi).
- The core carries xemu-dashboard's pre-formatted hard disk (`xbox_hdd.qcow2`, 1.6 MB, MIT: an unsigned dashboard and no Microsoft software) and writes it to `system/xemu/` when there is no HDD, so only the boot ROM and the BIOS have to be supplied (NNshi).
- Options: new defaults, unlike standalone's: Skip Boot Animation on, System Aspect Ratio 16:9, Light Gun Aim Analog Stick, Force Feedback Rumble 100% and Vulkan Fast Paths No Pipeline Libraries (RalliSport Challenge 2 and Conker crash with them). The System category is System (Restart), as its options are taken when the content starts, and its options no longer say (Restart) each; Trim HDD on Close is no longer Experimental and comes last there. Shader Cache (OpenGL) is gone: OpenGL's shader cache is always on, as Vulkan's is (NNshi).
- Options: Display Filtering is gone, it set what only standalone's UI reads (RetroArch's own filtering is what applies). Shader Cache is Shader Cache (OpenGL), as only the OpenGL renderer has it to switch (Vulkan's modules are always kept on disk). System Memory, Network Backend, Skip Boot Animation, Hardware FPU Emulation and AV Pack say (Restart), as they are read when the content starts. New in Audio, with standalone's defaults: DSP JIT (off), HRTF (on) and Voice Processor Threads (Restart, Auto) (NNshi).
- New option Video > System Aspect Ratio (Restart): Dashboard (as before), 4:3, 16:9 or Letterbox, set in the emulated EEPROM's video settings at each start, so a game that supports widescreen runs in it without going to the dashboard; the EEPROM file keeps the dashboard's own setting. Aspect Ratio is now Core Aspect Ratio, after it; its Auto follows the setting (NNshi).
- Aspect Ratio Auto: 16:9 when Widescreen is on in the dashboard's video settings and the game is one that renders 16:9 then, 4:3 otherwise and always on a Chihiro. The core knows the games by their Title ID, from a list of 200 games (226 releases) with 16:9 support; before, Auto waited for the game to switch the AV pack to widescreen, which games hardly do, and stayed at 4:3. The log says which Title ID runs, whether it is on the list and what the dashboard is set to (NNshi).
- New option System > Trim HDD on Close (Experimental), off by default: when the game is closed, the hard disk's cache partitions X, Y and Z are emptied (games format them again when they need them) and the image is rewritten without unused space, so `xbox_hdd.qcow2` shrinks. It needs as much free space as the image's data for a moment, and is skipped while the image holds a savestate, which would keep the space and be lost by the rewrite (NNshi, Akrido).

- The source tree holds the core and nothing else: every file no platform's build compiles or includes is gone (about 7,900 files): QEMU's other targets and their machines, user-mode emulation, the standalone's tools (qemu-img, qemu-io, the guest agent and the like), its tests, documentation, scripts, Python and Rust code, translations, firmware blobs and ROM sources, and the unused devices, accelerators and backends. They are listed in `.upstream-excluded`, so a merge of upstream does not bring them back.

- The core info file says the core takes savestates (basic: Run-Ahead and netplay need System > Deterministic Emulation on), so RetroArch offers Save State and Load State for it, and names the core "ParaLLEl Xbox", as libretro-super's copy does.

- OpenGL: the render thread no longer waits on the shader generation worker. Both took one lock around generating GLSL, so a draw that needed a shader generated on the spot, or adopted one the worker made, could wait for the whole of another shader's generation. The generators read only the state they are given, as the Vulkan renderer already relied on, so the lock is gone.

- CPU Boost: the CPU emulation no longer calls a helper to find the carry flag at the start of a block of guest code. When a loop's block begins with INC or DEC (or ADC, SBB, JC) before anything in it has set the flags, it needed the carry flag the previous block left, and found it through a function call each time; now the block is translated knowing which kind of instruction set the flags last and computes the carry inline. A test loop of that kind runs 10% faster, a loop counting in RAM 8% faster; the guest's results are the same. A block that sets the flags itself before it reads them is translated once, however the block before it set them, so the extra translations stay with the blocks that need them: the GPU test ROM translates 419 blocks, against 441 without this and 414 with CPU Boost off.

- The CPU emulation no longer stalls at the start of every block of guest code. Each block takes its instructions off the instruction budget and stores what is left as 16 bits; the next block read it back as 32 bits (with the exit-request half beside it), a load the processor cannot take from the store still on its way to the cache, so it waited for the store each time. Blocks now read the two halves separately. A guest that keeps the CPU busy runs 36% faster (16.5 s to 10.5 s for 600 frames of the test ROM), one that spins the way the Xbox kernel's idle thread does about 30% faster; the guest's results are the same.

- The CPU emulation no longer clears its 1 MB block lookup cache when the guest flushes a TLB that holds nothing. The GPU test ROM does that about once a frame, and 95% of the flushes found nothing to drop.

- Audio: the voice processor no longer fills in the standalone's audio debug window (voice by voice, 1,500 times a second, then copied whole), which the core never shows. Its voice mute and solo controls, reachable only from that window, are gone with it.

- Audio: the voice processor works in integers from the decoded source to the DSPs, as the hardware does, instead of converting every sample to float and back to 24 bits at the mix bins. Each stage keeps the integer steps measured on hardware (the resampler's weights in 1/65536, the filters' 1/16-sample grid, gains in 1/16384), with nothing rounded that the hardware does not round, and the mix bins add up exactly, so the sound is the same whatever the number of Voice Processor Threads. The test ROMs' sound is bit for bit what it was; filtered voices differ from before by at most 48 steps of a 24-bit sample, where float rounding used to flip a filter step, and a filter driven unstable now clips instead of going silent. Savestates from earlier versions still load.

- Audio: an ADPCM block with a header the decoder rejects plays silence. It used to play whatever was left in memory, which could differ from run to run (and between Run-Ahead's runs of the same frame).

- Audio: the voice processor's control math is integer too: the pitch steps, the filter cutoff curve, the envelopes' decay and release curves, and the LFOs, from exact tables instead of the C library's exp2, exp and floor in double precision. The results are the same as before: checked over every input of the cutoff curve and every envelope count and rate, every steady pitch and 400 million pitch ramps, 1.1 billion values with no difference. Nothing in the voice processor or in its hand-off to the DSPs uses floating point any more.

- The guest's time no longer depends on how busy the host is. When the guest waited and the GPU's thread was busy with work of the core's own (setting itself up at boot, after a reset), the guest's time moved on by the host time that took, so the same frames could hold different amounts of the guest's work from run to run; the test suite's "same work flat out and paced" check failed now and then for it. The guest now waits only for work it gave the GPU.

- Audio: 3D voices with HRTF take less than half the time they did: the convolution reads its history straight instead of through a ring's division per tap, and ramps its taps by an addition a sample. The sound is the same, bit for bit.

- Audio: the emulator thread no longer sleeps on the Voice Processor Threads. Each audio frame (1,500 a second) it handed them shares of the voices and slept until the last was done; now it takes voices from the same list as they do and, when none is left, waits only for voices a thread has already started, a few microseconds, without sleeping. It also fixes a multipass voice that mixes back into the bin it reads: the next multipass voice could run on another thread and read an empty bin, so its sound depended on how the voices were split.

- Audio with APU DSP Emulation on: the emulator thread no longer waits for the DSPs' thread. It waited before every audio frame for the frame before to be done, and whenever the game wrote to a DSP or to a register the DSPs use; now the DSPs may be up to 8 audio frames behind, and the game's writes go to them in order between frames, where they would have landed. It still waits for a game reading a DSP's memory. The sound queue starts with 7 more audio frames of silence to cover the frames in flight (about 5 ms more latency), so every video frame hands over the same samples as before. With the sound engine stopped, its silent frames no longer wait either.

- The emulator thread, which runs QEMU's main loop and the guest's CPU, is registered with QEMU's RCU, as upstream's main and CPU threads are. It never was: QEMU's background thread that frees what a change replaced (the translated code's hash table when it grows, the old memory map after a device moves) did not wait for it, and could free memory the guest's CPU was still reading, a crash at random. Now it waits until the CPU is out of the translated code, and kicks it out of a long run for it.

- The machine runs on RetroArch's own thread, in retro_run, instead of on a thread of its own that retro_run handed each frame to and slept on until it was done. That was two thread wake-ups a frame (about 0.1 ms on the test machine) on the way into the frame and out of it, and a thread less now. Building the machine puts the frontend's OpenGL context back as it found it.

- At the end of each frame RetroArch's thread asks the emulated GPU once to finish the frame's work and draw the display, and waits once. It used to wait for the work, then ask for the redraw and wait again: two handoffs between the threads a frame. On the test ROM's GPU scenario the wait at the frame's end is 10 to 30% shorter with Vulkan; with OpenGL the difference is within noise.

- Audio: the Voice Processor Threads are woken only when an audio frame has work for them: a frame with one voice, or one group of voices that must stay together, runs on the emulator thread alone. Before, every thread was woken 1,500 times a second of game time whatever the frame held: with 4 threads and one voice playing, 35,000 thread switches in 300 video frames of the test ROM, 2,700 now.

- Audio with APU DSP Emulation on: the DSPs' thread is woken for four audio frames at a time, and for the rest at the end of each video frame, instead of for every audio frame (1,500 a second of game time). With the game's CPU busy, as in a game, the test ROM went from 8,100 thread switches in 300 video frames to 2,700, and the time spent in the system from 0.30 to 0.23 s. When the core has to wait for the DSPs, it wakes them first, so nothing waits longer.

- `libretro/tests/dspdiff` compares the DSP JIT's registers, memories, cycle count and loop state with the interpreter's for real: it compared a copy of them that nothing filled in, so only the scratch RAM, the FIFOs and the interrupts were ever checked. The JIT and the interpreter do agree on the test program (checked with the fix).

- Run-Ahead, and loading states, are faster. A state load wrote all of the guest's 64 MB of RAM back, threw away every piece of translated CPU code, and had the GPU renderer copy the whole RAM again, twice (OpenGL and Vulkan alike). Now it writes back only the pages that differ, drops only the translated code from those pages, and the renderer takes RAM again only where its draws read it. On the test ROM Run-Ahead 1 runs at 0.69x real time where it ran at 0.39x on OpenGL, 0.64x where it ran at 0.39x on Vulkan; games keep their translated code across the load as well, which the test ROM barely has.

- Saving and loading states takes less work again (a sixth less CPU time with Run-Ahead 1 on the test ROM): a state no longer ends with a description of every field in it that nothing reads, the guest's RAM goes into it without being checked for empty pages first and without a copy on the way, and the devices' numbers are written and read four or eight bytes at a time instead of one. What is left is copying the 64 MB of RAM into the state and comparing it back on load. States from earlier builds still load.

## Test build 4 - 2026-10-25

- The core info file names the core "Microsoft - Xbox / Sega Chihiro (xemu)" (NNshi).
- Chihiro: the Chihiro options are in a category of their own, Sega Chihiro, the last one (NNshi).
- Chihiro gun games: new option Sega Chihiro > Light Gun Aim, Mouse or Analog Stick. With the mouse it aims, the left button fires, the right one is the gun's button (House of the Dead III's pump reload, Virtua Cop 3's change weapon, Ghost Squad's action) and the middle one Virtua Cop 3's pedal or Ghost Squad's fire rate, as standalone binds them; RetroArch's light gun still works. With the stick the left stick or D-pad aims, R2 fires, L2 is the gun's button, L the pedal or fire rate and R shoots off the screen. New option Sega Chihiro > Crosshair, on by default: each player's aim drawn over the picture, player 1 red and player 2 blue, where standalone shows the mouse cursor; with one mouse only player 1's (NNshi).
- Vulkan: new option Video > Vulkan Fast Paths (All by default, as standalone), to leave out the pipeline libraries or the dynamic states on a GPU that crashes with one of them (Akrido).
- Vulkan on RetroArch's device: the device is made with the extended dynamic states, vertex input dynamic state, graphics pipeline libraries, host query reset and shader demote where the GPU has them, as standalone's own device is. Without them the renderer's fast paths were off and every new state compiled a whole pipeline while drawing: shader stutters of up to two seconds where standalone barely hitched (NNshi).
- Chihiro: another Chihiro game loads without restarting RetroArch: its image goes into the media board's memory, the last game's backup is written to its save file, and the cabinet, board type, card readers and save file follow the new game. Only a game larger than the media board memory of the first one (Gundam after a 512 MB game) still asks for a restart; an Xbox game after a Chihiro one, or the other way round, too (NNshi).
- Chihiro: new option Sega Chihiro > Force Feedback Rumble, off by default as in standalone, or 25-200%: the drive board's force feedback in OutRun 2 and Maximum Tune rumbles port 1's pad, as standalone gives it to a gamepad (NNshi).
- Vulkan: the picture handed to RetroArch is taken once the game has handled the vblank of that run, which is where it points the display at the frame it just finished. Taken right away, it raced the game: about a quarter of the frames came twice and as many were skipped while the game itself ran at 60 (NNshi: OutRun 2 between 30 and 60 fps, 224 new pictures in 300 runs).
- The log's line every 300 runs has a second one: how many frames the game flipped, when it issued each flip after the vblank it waits for, how long it then waited, and how late the vblank came after RetroArch asked for the frame - for telling a slow game from a late vblank (NNshi: OutRun 2 at about 44 fps where standalone holds 60).
- The core is built on Tovarichtch's xemu fork (main and perf-experimental) in place of mainline xemu: Sega Chihiro emulation (an image that is not an Xbox disc boots a Chihiro), and the fork's tuned guest CPU and NV2A renderer. New options: System > CPU Boost (the fork's native SSE and wider jump cache, on by default) and Video > Smooth First Play (the shaders a game is known to use are compiled while it boots, on by default). The fork's GPU boost is always on in the core: the stock renderer it keeps for it being off has none of the core's frontend handover. The guest's vblank still comes with each retro_run, not from the fork's wall-clock timer, so RetroArch keeps pacing the frames; the fork's Real hardware speed is left off for the same reason (NNshi).
- Chihiro: the cabinet controls are on RetroArch's pads and light guns, per game (README, Chihiro controls), and the Chihiro files are read from `system/xemu/Chihiro/` under MAME's names (NNshi). Chihiro games load as `.bin` netboot images. The machine is built once per RetroArch start, so a Chihiro game after an Xbox one (or the other way round) is refused with a message to restart RetroArch. New option Sega Chihiro > Free Play, on by default (NNshi).
- Reduced Vulkan Buffers is gone: the fork's renderer keeps its inline vertex buffer at 16 MB on every card, smaller than the option's smallest; the depth/stencil conversion buffers still follow the resolution scale.

## Test build 3 - 2026-10-12

- The console's files are also found in `system/` itself, where an older core info file had them, and the BIOS also as `Complex_4627.bin`. `system/xemu/` and `Complex_4627v1.03.bin` stay the documented place and name (boardsofcanada).
- Reduced Vulkan Buffers (Video, on by default): the Vulkan renderer's buffer for inline vertex data is a tenth of xemu's size on every graphics card, as it already was on those with less than 4 GB - about 1.2 GB less video memory and as much less system memory (3.16 to 2.01 GB in NNshi's run, frame times unchanged). Off reserves xemu's size.
- Linux: the core no longer links libX11, so it loads where X11 is absent. The one Xlib function the OpenGL renderer's GLX path called is found at run time, in the frontend's own libX11.
- Every 300 runs the core logs where a run's time went on the shared Vulkan device: how often it ran, how many of the pictures were another frame of the game's, and the time spent waiting for the renderer and in RetroArch's video and audio callbacks.
- A recipe for the libretro buildbot (`.gitlab-ci.yml`): Linux x64, Linux aarch64 and Windows x64, built by the scripts in `.ci/`; the Linux core there has libslirp linked in, as the buildbot ships one file. QEMU's own GitLab CI files are removed. A GitHub workflow replays the jobs in the same images.
- Vulkan on RetroArch's own device: the renderer draws on the device RetroArch makes with the core and each frame is handed over as an image, with no copy between two devices. The core's and RetroArch's frame times are no longer disconnected, and scrolling that was choppy on Vulkan is smooth (tested by NNshi).
- Graphics API option (Video): Vulkan by default, OpenGL as the fallback. Android always uses Vulkan, macOS always OpenGL.
- Aspect Ratio option (Video): Auto, 4:3 or 16:9. Auto follows the console's aspect line, as standalone does; 16:9 is for a game that renders widescreen but is shown squashed.
- Audio paces the core: RetroArch gets one frame of audio per run, and the sound chip waits once about 64 ms is queued.
- Rumble through RetroArch's rumble interface.
- Internal Resolution Scale works on OpenGL: the frame is handed over at the size it was rendered at. The largest picture RetroArch is told to expect follows the scale, so its shader passes are not sized for a resolution that is not in use.
- Closing content stops the emulated console and flushes its disk. Before, the console ran on and was cut off mid-write when RetroArch exited, which could break the hard disk image.
- Another game can be loaded without restarting RetroArch, on Vulkan: the emulated console stays built when content is closed, and the next game puts its disc in the drive, resets the console and starts it again (six games in a row without a crash, tested by NNshi). On OpenGL a second game is still refused with a message. Core options that need a restart, such as the memory size and Graphics API, keep the first game's values until RetroArch is restarted.
- Start Core without content boots the dashboard with an empty tray.
- The core's version names upstream's version and commit and this repository's.
- Vulkan starts on Linux and on GPUs with little memory: the surfaceless EGL display is made in a way libepoxy accepts, and the compute and vertex buffers are sized for the surface scale and the memory there is.
- CI uploads the Linux core unstripped as its own artifact, for profiling and backtraces.
- The core option texts can be translated through libretro's Crowdin project: the options header is on the standard template, with the `intl/` scripts and the upload and sync workflows. All texts are English until the first sync.
- Closing content or RetroArch no longer crashes. The core stays loaded once it has been loaded: QEMU's RCU, vCPU and nv2a threads, which upstream never joins, and its exit handlers ran on code that was no longer there once RetroArch unloaded the core.
- Redump ISOs load. A whole-disc image is attached from its game partition's offset (XGD1, XGD2 or XGD3), found by the XDVDFS volume descriptor; before, the guest was shown the disc's video partition.
- Disc images through the frontend's VFS: a `saf://` or `content://` path, as Android's Play Store RetroArch hands over, is read through RetroArch's VFS, Redump offset included.
- The core logs at start which commit of this repository it was built from.
- The core info file, matching the core, is in every build's zip.

## Test build 2 - 2026-10-07

- Merged up to upstream xemu 0.8.136-53 (478b4f4961), with its changes since February, among them the new DSP with a JIT for the audio processor; on Android, which upstream's prebuilt DSP library does not cover, the core uses the C interpreter. The core reports upstream's version.
- macOS cores, Apple Silicon and Intel. The renderer there is OpenGL, through contexts shared with RetroArch's: MoltenVK has no geometry shaders, which xemu's Vulkan renderer needs.
- The repository holds the core only: the standalone app's UI, packaging and CI are removed (`.upstream-excluded`), and the core is built without SDL. The Xbox Live Communicator headset is not emulated, as it needs SDL audio.
- Linux: the cores load again. The bundled libpcap needed RDMA and D-Bus libraries most systems lack; the core's networking is NAT or off, so the build is without libpcap and carries only libslirp.
- README for the core.

## Test build 1 - 2026-10-05

- The first builds of the core from CI: Windows x86_64, Linux x86_64 and aarch64 (glibc, with libslirp next to the core), Android arm64-v8a and x86_64 (Vulkan only, with build fixes from X-OG Mobile).
- The core needs `mcpx_1.0.bin`, `Complex_4627v1.03.bin` and `xbox_hdd.qcow2` in `system/xemu/`, and stops with a message naming the file that is missing.

## February 2026

- libretro support, by danprice142: the original port this fork builds on.

- Add a guarded DOA3 entry-only DVD archive startup recipe; integration and expanded-RAM working-set qualification remain separate.
