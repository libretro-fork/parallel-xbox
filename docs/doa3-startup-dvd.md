# DOA3 DVD-backed startup archive mount

This entry-only USA recipe removes the background HDD population of three
archives: `voice.afs`, `bgm.afs`, and `loadfile.afs`. It neither fits the whole
DVD into RAM nor changes archive contents or decoding. Extra-RAM allocation and
a bounded working-set cache are separate owners and are not implemented here.

Fast I/O also has a separately guarded 128 MiB path for supported small native file
completions during loading. It preserves their original reads and completion
routine; it does not extend this startup mount recipe or cache those assets.
See [native completion ownership and qualification](doa3-fast-io-native-completion.md).

The original `9D940` cache check still opens the DVD and existing utility file,
queries metadata and utility free space, and closes its handles. A five-byte
CALL at `9DAFE` replaces the final flag load. Its nine-byte immutable helper at
`3B392` stores zero to `5E56A0` and returns zero in EAX without changing flags,
nonvolatile registers, x87 state, or the original return boundary `9DB03`.
The original final TEST therefore skips deleting existing utility archives.
DVD size/time metadata (`5E56A4`, `5E5698/9C`) remains initialized normally.

The normal complete-cache branch mounts the three actual DVD names instead of
Z names by changing only the PUSH operands `9C925`, `9C949`, and `9C96C`.
Thus no nonexistent HDD archive is represented as available. Original archive
IDs, tables, buffer allocation, status waits and downstream reads remain intact.

`5E56A0 == 0` prevents the `843D6` startup branch from calling `9D920`, so
`9D6B0` never starts worker `9D440`. The same getter gates menu/movie pause,
resume and completion polling. `9D8F0` itself tests the flag, so the unconditional
movie-side call cannot remount Z. The separate `22308` consumer follows its
normal installed-cache route. All identified direct flag consumers, paths,
copy/checker/poll bodies and archive table are fingerprinted.

The original worker copies three table rows in order voice, BGM, loadfile.
It creates Z files, preallocates/rewinds them and writes unmodified 64 KiB CRI
buffer chunks plus the final remainder. No decompression appears in this worker.
This component leaves it untouched and unreachable on the enabled startup path.

Integration must call the pure plan/apply interface only before first title
entry with the guest stopped. An existing worker handle refuses. OFF on a fresh
executable writes nothing; runtime toggling is unsupported. A complete retained
helper may coexist with native callers, but mixed callers or unknown helper
bytes refuse. The writer must be an infallible ordinary-RAM commit after all
mapping/alias checks; the component does not retain host pointers or map memory.

Qualification: source-byte mutation and every reader-failure position refuse
before writes; native, OFF, owned, mixed, active-worker and retained-body cases
are checked. Actual freestanding i386 execution uses the tester's original
`9C840` and `9D940` bodies with explicit kernel/CRI stubs, for missing and existing
HDD archives: metadata is retained, three DVD mounts occur, and no copy worker
or deletion occurs. This is CPU source execution, not a measured boot-time or
full-game compatibility result. The public test runner requires `DOA3_XBE`.

Source fingerprints exclude five unconsumed RET-padding bodies owned by existing
Blink/Radial/period helpers; their consumed predecessor RET instructions remain
pinned. The new helper pins its full 16-byte predecessor and nine-byte body.
