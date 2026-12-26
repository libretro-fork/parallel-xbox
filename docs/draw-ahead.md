# Drawing ahead of a flip

At the end of a frame a game has the GPU wait (`FLIP_STALL`) until the vblank
shows it. Meanwhile it hands over its next frame, and then waits for the GPU to
draw that. On the console the GPU's part is short. Here it takes the GPU's
thread about as long as the game's takes the CPU, and the two took turns: in a
Dead or Alive 3 fight the thread was idle for the first half of a frame and
the emulated CPU for the second.

The thread goes on past the flip (`pfifo.c`, `pfifo_go_ahead`). The guest does
not see it:

- `DMA_GET` stays at the flip. Fence and semaphore values are kept, and told in
  order once the flip is done (`pfifo_ahead_tell`).
- D3D leaves a method of no effect after each fence. To wait for the fence it
  looks at `DMA_GET`, and if the GPU is not there yet it changes that method,
  in the pushbuffer, into one that interrupts. Such methods are looked at again
  when the guest is told; one that was changed interrupts then, and the rest
  waits until the guest is done with it.
- What cannot be held back stops the thread until the flip: a flip, an
  interrupt, a report, a blit, a change of object, or more than 256 such
  values.
- The buffer drawn into is on the screen until the flip. The frontend has to
  have its picture first, and is given no other of it (`pfifo_scanout_held`).
  Nothing runs ahead with the video overlay on, which is drawn over that
  buffer anew each time.

A game may write what a draw reads after it handed the draw over, since the
GPU cannot get to it before the vblank: Dead or Alive 3 does with the sea, hair
and a shadow. So the renderer records ahead and submits nothing, and when the
flip is done puts what the vertices are by then where the submission reads them
(`ahead_latch`; on Vulkan `pgraph_vk_ahead_latch`). A page written like that
for the first time can be a frame old, once. Textures written after their draw
are not looked at.

Only Vulkan has `ahead_latch`; on the other renderers the thread waits as
before. **Draw Ahead of the Flip** switches it. Auto is on for the games it was
tested with: Dead or Alive 3 (USA).
`test-draw-ahead` and `test-vk-ahead-latch` check both halves.
