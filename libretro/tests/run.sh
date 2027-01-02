#!/bin/sh
# The core's frame and audio tests: the headless harness runs the core with
# the test ROMs (rom/), no Microsoft files needed.
#
#   libretro/tests/run.sh <core.so | core.dll> [work dir]
#
# Needs nasm, a C compiler, and an OpenGL 4.5 core context: on Linux an EGL
# with a surfaceless display (Mesa's llvmpipe will do). The Vulkan test runs
# where there is a Vulkan device (Mesa's lavapipe will do) and is skipped
# where there is none; the Vulkan copy tests then also need the Vulkan
# loader's development files and the Khronos validation layer. The Windows core runs in a Windows build of the
# harness: in MSYS2's MINGW64 shell as it is, on Linux under Wine (with the
# MinGW-w64 compiler, HARNESS_CC, and an X display for Wine's OpenGL).
set -e
core=$(readlink -f "$1")
here=$(cd "$(dirname "$0")" && pwd)
# A work dir of its own (about 500 MB) is removed when the script ends, passed
# or failed; one given as the second argument is kept to look into.
if [ -n "$2" ]; then
    work=$2
else
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    trap 'exit 1' INT TERM HUP
fi
mkdir -p "$work/bin" "$work/sys/parallel-xbox" "$work/sysb/parallel-xbox" "$work/sysd/parallel-xbox" \
    "$work/syss/parallel-xbox" "$work/sysp/parallel-xbox" "$work/sysg/parallel-xbox" "$work/sysv/parallel-xbox" \
    "$work/sysr/parallel-xbox" "$work/sysf/parallel-xbox" "$work/syswork/parallel-xbox" "$work/sysa/parallel-xbox" "$work/syse/parallel-xbox" \
    "$work/sysh/parallel-xbox" "$work/sysc/parallel-xbox" "$work/sysw/parallel-xbox" "$work/syshc/parallel-xbox"

# The harness's paths, as the core's OS spells them
path() { echo "$1"; }
case $core in
*.dll)
    case $(uname -s) in
    MINGW*|MSYS*)
        cc=${CC:-gcc}
        ${cc} -O2 -std=gnu99 -Wall -I"$here/../../deps/vulkan-headers" -I"$here/../../libretro-common/include" \
            -o "$work/bin/harness.exe" "$here/harness.c" -lopengl32 -lgdi32 -ld3d11 -ld3d9 -static
        h="$work/bin/harness.exe"
        # Embedded VFS URIs bypass MSYS automatic argument conversion.
        path() { cygpath -m "$1"; }
        ;;
    *)
        cc=${CC:-cc}
        ${HARNESS_CC:-x86_64-w64-mingw32-gcc} -O2 -std=gnu99 -Wall \
            -I"$here/../../deps/vulkan-headers" -I"$here/../../libretro-common/include" \
            -o "$work/bin/harness.exe" "$here/harness.c" -lopengl32 -lgdi32 -ld3d11 -ld3d9 -static
        h="wine $work/bin/harness.exe"
        path() { winepath -w "$1"; }
        ;;
    esac
    ;;
*)
    cc=${CC:-cc}
    ${cc} -O2 -std=gnu99 -Wall -I"$here/../../deps/vulkan-headers" -I"$here/../../libretro-common/include" \
        -I"$here/metal/include" -o "$work/bin/harness" "$here/harness.c" -ldl -lEGL -lGL -lpthread
    h="$work/bin/harness"
    ;;
esac
case $core in
*.so) python3 "$here/test-libretro-jit.py" "$here/../.." "$cc" ;;
esac
# The direct CPU core's mirror of guest memory as Windows maps it (section
# views and placeholders; test-xd-host.py below is mmap's): natively, or
# under Wine where the core is.
case $core in
*.dll)
    case $(uname -s) in
    MINGW*|MSYS*)
        ${cc} -O1 -Wall -Werror -I"$here/../../target/i386/direct" \
            -o "$work/bin/xd-host-win.exe" "$here/test-xd-host-win.c" \
            "$here/../../target/i386/direct/xd-host.c" -static
        "$work/bin/xd-host-win.exe"
        ;;
    *)
        ${HARNESS_CC:-x86_64-w64-mingw32-gcc} -O1 -Wall -Werror \
            -I"$here/../../target/i386/direct" \
            -o "$work/bin/xd-host-win.exe" "$here/test-xd-host-win.c" \
            "$here/../../target/i386/direct/xd-host.c" -static
        wine "$work/bin/xd-host-win.exe"
        ;;
    esac
    ;;
esac
CC="$cc" python3 "$here/test-doa3-fps.py"
$cc -O2 -Wall -Wextra -Werror -I"$here/../.." \
    -o "$work/bin/doa3startupmapcheck" "$here/test-doa3-startup-runtime.c"
"$work/bin/doa3startupmapcheck"
python3 "$here/test-doa3-camera.py" "$here/../.." "$cc"
python3 "$here/test-xd-translate.py" "$here/../.." "$cc"
python3 "$here/test-xd-imul-flags.py" "$here/../.." "$cc"
python3 "$here/test-x87-trig.py" "$here/../.." "$cc"
python3 "$here/test-xd-fp-affinity.py" "$here/../.." "$cc"
python3 "$here/test-xd-learner-recovery.py" "$here/../.." "$cc"
python3 "$here/test-xd-fixed-callback.py" "$here/../.." "$cc"
python3 "$here/test-xd-crosspage-fetch.py" "$here/../.." "$cc"
python3 "$here/test-xd-crosspage-ownership.py" "$here/../.." "$cc"
python3 "$here/test-xd-crosspage-execution.py" "$here/../.." "$cc"
python3 "$here/test-xd-boundary-cache.py" "$here/../.." "$cc"
python3 "$here/test-xd-tcg-cache-invalidation.py" "$here/../.." "$cc"
python3 "$here/test-xd-host.py" "$here/../.." "$cc"
python3 "$here/test-breakpoint-direct.py" "$here/../.." "$cc"
python3 "$here/test-invalid-block-twice.py" "$here/../.." "$cc"
python3 "$here/test-ngb-fps.py" "$here/../.." "$cc"
NGB_HOST_CC="$cc" python3 "$here/test-ngb-fast-io.py"
NGB_HOST_CC="$cc" python3 "$here/test-ngb-movie-skip.py"
python3 "$here/test-ngb-fast-io-disc.py" "$here/../.." "$cc"
python3 "$here/test-ngb-expansion.py" --cc "$cc"
python3 "$here/test-ngb-empty-mm.py" --cc "$cc"
python3 "$here/test-doa3-cloth.py" "$here/../.." "$cc"
python3 "$here/test-guest-walk.py" "$here/../.." "$cc"
python3 "$here/test-title-cadence.py" "$here/../.." "$cc"
python3 "$here/test-title-cadence-state.py" "$here/../.." "$cc"
python3 "$here/test-state-load-early.py" "$cc"
python3 "$here/test-rcu-startup.py" "$here/../.." "$cc"
python3 "$here/test-rcu-owner.py" "$here/../.." "$cc"
python3 "$here/test-rcu-callbacks.py" "$here/../.." "$cc"
python3 "$here/test-qemu-file-memory.py" "$here/../.." "$cc"
python3 "$here/test-dsp-execution-migration.py" "$here/../.." "$cc"
python3 "$here/test-dsp-frame-timer.py" "$here/../.." "$cc"
python3 "$here/test-dsp-x-holes.py" "$here/../.." "$cc"
python3 "$here/test-dsp-late-gp-source.py" "$here/../.." "$cc"
python3 "$here/test-dsp-loop-end.py" "$here/../.." "$cc"
python3 "$here/test-chihiro-dimm-stream.py" "$here/../.." "$cc"
python3 "$here/test-init-publication.py" "$here/../.." "$cc"
case $core in
*.so) python3 "$here/test-win32-thread-exit.py" "$here/../.." "$cc" ;;
esac
python3 "$here/test-qemu-parking.py" "$here/../.." "$cc"
python3 "$here/test-vmstop-mailbox.py" "$here/../.." "$cc"
python3 "$here/test-win-poll.py" "$here/../.." "$cc"
python3 "$here/test-tls-publication.py" "$here/../.." "$cc"
python3 "$here/test-thread-local.py" "$here/../.." "$cc"
python3 "$here/test-pgraph-fence.py" "$here/../.." "$cc"
python3 "$here/test-ohci-pending.py" "$here/../.." "$cc"
python3 "$here/test-core-timers.py" "$here/../.." "$cc"
python3 "$here/test-timer-deadline-readers.py" "$here/../.." "$cc"
python3 "$here/test-icount-publication.py" "$here/../.." "$cc"
python3 "$here/test-owner-elapsed-clock.py" "$here/../.." "$cc"
python3 "$here/test-rtc-virtual-clock.py" "$here/../.." "$cc"
python3 "$here/test-no-guest-wall-clock.py" "$here/../.."
python3 "$here/test-frontend-service-clock.py" "$here/../.." "$cc"
python3 "$here/test-clockless-thread-waits.py" "$here/../.." "$cc"
python3 "$here/test-clockless-aio-scheduling.py" "$here/../.." "$cc"
python3 "$here/test-pfifo-notification-wait.py" "$here/../.." "$cc"
python3 "$here/test-pfifo-report-retirement.py" "$here/../.." "$cc"
python3 "$here/test-gl-work-quota.py" "$here/../.." "$cc"
python3 "$here/test-signed-g8b8-state.py" "$here/../.." "$cc"
python3 "$here/test-g8b8-sampler-views.py" "$here/../.." "$cc"
python3 "$here/test-vk-sampler-shape.py" "$here/../.." "$cc"
python3 "$here/test-g8b8-higher-lod.py" "$here/../.." "$cc"
python3 "$here/test-ide-cancel.py" "$here/../.." "$cc"
python3 "$here/test-ide-buffer-cache.py" "$here/../.." "$cc"
python3 "$here/test-atapi-pio-phase.py" "$here/../.." "$cc"
python3 "$here/test-pramin.py" "$here/../.." "$cc"
python3 "$here/test-dma-read-view.py" "$here/../.." "$cc"
python3 "$here/test-atapi-dma-replay.py" "$here/../.." "$cc"
python3 "$here/test-eventcount-lock-free-init.py" "$here/../.." "$cc"
python3 "$here/test-ide-restart.py" "$here/../.." "$cc"
python3 "$here/test-ide-trim.py" "$here/../.." "$cc"
python3 "$here/test-ide-write-generation.py" "$here/../.." "$cc"
python3 "$here/test-block-completion.py" "$here/../.." "$cc"
python3 "$here/test-block-discard.py" "$here/../.." "$cc"
python3 "$here/test-backport-compat.py" "$here/../.." "$cc"
python3 "$here/test-win32-raw-socket.py" "$here/../.." "$cc"
python3 "$here/test-aio-handler-lifetime.py" "$here/../.." "$cc"
python3 "$here/test-posix-aio-source.py" "$here/../.." "$cc"
python3 "$here/test-conexant-counter.py" "$here/../.." "$cc"
python3 "$here/test-gl-shader-version.py" "$here/../.." "$cc"
python3 "$here/test-frame-audio-pull.py" "$here/../.." "$cc"
python3 "$here/test-audio-queue.py" "$here/../.." "$cc"
python3 "$here/test-vk-recording-epoch.py" "$here/../.." "$cc"
python3 "$here/test-vk-staging-visibility.py" "$here/../.." "$cc"
python3 "$here/test-vk-frame-handoff.py" "$here/../.." "$cc"
python3 "$here/test-vk-display-slot.py" "$here/../.." "$cc"
python3 "$here/test-vk-display-retirement.py" "$here/../.." "$cc"
python3 "$here/test-vk-scanout-mode-retirement.py" "$here/../.." "$cc"
python3 "$here/test-vk-scanout-upload.py" "$here/../.." "$cc"
python3 "$here/test-vk-memory.py" "$here/../.." "$cc"
python3 "$here/test-vk-image-pressure.py" "$here/../.." "$cc"
python3 "$here/test-vk-buffer-growth.py" "$here/../.." "$cc"
python3 "$here/test-vk-texture-flush.py" "$here/../.." "$cc"
python3 "$here/test-vk-query-scope.py" "$here/../.." "$cc"
python3 "$here/test-vk-report-storage.py" "$here/../.." "$cc"
python3 "$here/test-vk-report-pool.py" "$here/../.." "$cc"
python3 "$here/test-vk-parked-readback-batch.py" "$here/../.." "$cc"
python3 "$here/test-vk-indexed-inputs.py" "$here/../.." "$cc"
python3 "$here/test-vk-ring-pressure.py" "$here/../.." "$cc"
python3 "$here/test-surface-blend.py" "$here/../.." "$cc"
python3 "$here/test-gl-line-width.py" "$here/../.." "$cc"
python3 "$here/test-vk-depth-reuse.py" "$here/../.." "$cc"
python3 "$here/test-lru-visit.py" "$here/../.." "$cc"
python3 "$here/test-lru-promote.py" "$here/../.." "$cc"
python3 "$here/test-spsc-pair.py" "$here/../.." "$cc"
python3 "$here/test-spsc-reserve.py" "$here/../.." "$cc"
python3 "$here/test-spsc-read-view.py" "$here/../.." "$cc"
python3 "$here/test-sibling-queue.py" "$here/../.." "$cc"
python3 "$here/test-binding-state-hash.py" "$here/../.." "$cc" --copy-baseline --real-canonical --check-only
python3 "$here/test-block-memory.py" "$here/../.." "$cc"
python3 "$here/test-xbox-disc-profile.py" "$here/../.." "$cc"
case $core in
*.dll)
    case $h in
    wine*)
        TLS_PUBLICATION_SOURCE=test-win32-tls.c TLS_PUBLICATION_BINARY="$work/bin/tlstest.exe" TLS_PUBLICATION_SKIP_RUN=1 \
            python3 "$here/test-tls-publication.py" "$here/../.." "${HARNESS_CC:-x86_64-w64-mingw32-gcc}"
        wine "$work/bin/tlstest.exe"
        WIN32_EXIT_BINARY="$work/bin/threadexit.exe" WIN32_EXIT_SKIP_RUN=1 \
            python3 "$here/test-win32-thread-exit.py" "$here/../.." \
            "${HARNESS_CC:-x86_64-w64-mingw32-gcc}"
        wine "$work/bin/threadexit.exe"
        python3 "$here/test-win32-exit-lock.py" "$here/../.." \
            "${HARNESS_CC:-x86_64-w64-mingw32-gcc}" wine
        python3 "$here/test-win32-raw-socket.py" "$here/../.." \
            "${HARNESS_CC:-x86_64-w64-mingw32-gcc}" --build-only "$work/bin/rawsocket.exe"
        wine "$work/bin/rawsocket.exe"
        ;;
    *)
        TLS_PUBLICATION_SOURCE=test-win32-tls.c \
            python3 "$here/test-tls-publication.py" "$here/../.." "$cc"
        python3 "$here/test-win32-thread-exit.py" "$here/../.." "$cc"
        ;;
    esac
    ;;
esac
python3 "$here/test-kernel-idle.py" "$here/../.." "$cc"
python3 "$here/test-memory-poll.py" "$here/../.." "$cc"
python3 "$here/test-early-memory-wait.py" "$here/../.." "$cc"
python3 "$here/test-idle-candidate-prefix.py" "$here/../.." "$cc"
python3 "$here/test-quiet-store-prefix.py" "$here/../.." "$cc"
python3 "$here/test-spv-prefix-view.py" "$here/../.." "$cc"
python3 "$here/test-inline-upload-writer.py" "$here/../.." "$cc"
python3 "$here/test-tcg-addr-check.py" "$here/../.." "$cc"
python3 "$here/test-tcg-vec-abs.py" "$here/../.." "$cc"
python3 "$here/test-tcg-budget-register.py" "$here/../.." "$cc"
python3 "$here/test-interrupt-shadow.py" "$here/../.." "$cc"
python3 "$here/test-tb-cache-flags.py" "$here/../.." "$cc"
python3 "$here/test-qht-inline.py" "$here/../.." "$cc"
python3 "$here/test-tb-secondary.py" "$here/../.." "$cc"
python3 "$here/test-generated-tb-lookup.py" "$here/../.." "$cc"
python3 "$here/test-owner-cpu-boundary.py" "$here/../.." "$cc"
python3 "$here/test-watchpoint-owner.py" "$here/../.." "$cc"
python3 "$here/test-aci-irq.py" "$here/../.." "$cc"
python3 "$here/test-aci-playback.py" "$here/../.." "$cc"
python3 "$here/test-dsp-dma-zero.py" "$here/../.." "$cc"
python3 "$here/test-dsp-dma-control.py" "$here/../.." "$cc"
python3 "$here/test-dsp-dma-stride.py" "$here/../.." "$cc"
python3 "$here/test-dsp-dma-descriptor.py" "$here/../.." "$cc"
python3 "$here/test-dsp-dma-fragment.py" "$here/../.." "$cc"
python3 "$here/test-dsp-fifo.py" "$here/../.." "$cc"
python3 "$here/test-dsp-fifo-backends.py" "$here/../.." "$cc"
python3 "$here/test-dsp-core-map.py" "$here/../.." "$cc"
python3 "$here/test-dsp-yrom.py" "$here/../.."
python3 "$here/test-gp-mixbuffer.py" "$here/../.." "$cc"
python3 "$here/test-ep-fifo-frame.py" "$here/../.." "$cc"
python3 "$here/test-ep-ramp.py" "$here/../.." "$cc"
python3 "$here/test-fixed-x86-entry.py" "$here/../.." "$cc"
python3 "$here/test-fixed-tb-sync.py" "$here/../.." "$cc"
python3 "$here/test-single-target.py" "$here/../.."
python3 "$here/test-byte-carry.py" "$here/../.." "$cc"
python3 "$here/test-shift-class.py" "$here/../.." "$cc"
python3 "$here/test-idle-interrupts.py" "$here/../.." "$cc"
python3 "$here/test-nv2a-guest-wakes.py" "$here/../.." "$cc"
python3 "$here/test-depth-host-pack.py" "$here/../.." "$cc"
python3 "$here/test-packed-swizzle.py" "$here/../.." "$cc"
python3 "$here/test-fused-depth.py" "$here/../.." "$cc"
python3 "$here/test-linear-texture-staging.py" "$here/../.." "$cc"
python3 "$here/test-pvideo-image-pool.py" "$here/../.." "$cc"
python3 "$here/test-pvideo-retirement.py" "$here/../.." "$cc"
python3 "$here/test-pvideo-dirty.py" "$here/../.." "$cc"
python3 "$here/test-yuv422.py" "$here/../.." "$cc"
python3 "$here/test-gpu-wait-deadline.py" "$here/../.." "$cc"
python3 "$here/test-two-page-exit.py" "$here/../.." "$cc"
python3 "$here/test-sse-broadcast.py" "$here/../.." "$cc"
python3 "$here/test-sse-ordered-compare.py" "$here/../.." "$cc"
python3 "$here/test-sse-directed.py" "$here/../.." "$cc"
python3 "$here/test-sse-native-sqrt.py" "$here/../.." "$cc"
python3 "$here/test-sse-native-gate.py" "$here/../.." "$cc"
python3 "$here/test-x87-load-precision.py" "$here/../.." "$cc"
python3 "$here/test-fp-flags.py" "$here/../.." "$cc"
python3 "$here/test-gl-flip-retirement.py" "$here/../.." "$cc"
python3 "$here/test-vk-flip-retirement.py" "$here/../.." "$cc"
python3 "$here/test-vk-eager-retirement.py" "$here/../.." "$cc"
python3 "$here/test-gl-display-mailbox.py" "$here/../.." "$cc"
python3 "$here/test-frame-completion.py" "$here/../.." "$cc"
${cc} -O2 -std=c11 -Wall -Wextra -Werror -I"$here/../.." \
    -o "$work/bin/xberuntimecheck" "$here/test-xbe-runtime.c"
"$work/bin/xberuntimecheck"
${cc} -O2 -std=gnu11 -Wall -Wextra -Werror -I"$here/../.." \
    -o "$work/bin/doa3reservationcheck" "$here/test-doa3-expansion-reservation.c"
"$work/bin/doa3reservationcheck"
${cc} -O2 -std=c11 -Wall -Wextra -Werror -I"$here/../.." \
    -o "$work/bin/doa3expansionstatecheck" "$here/test-doa3-expansion-state.c"
"$work/bin/doa3expansionstatecheck"
python3 "$here/test-doa3-kernel-boot.py"
${cc} -O2 -std=gnu11 -Wall -Wextra -Werror -I"$here/../.." \
    -o "$work/bin/doa3kernelruntimecheck" "$here/test-doa3-kernel-runtime.c"
"$work/bin/doa3kernelruntimecheck"
${cc} -O2 -std=c89 -pedantic -Wall -Wextra -Werror -I"$here/../.." \
    -o "$work/bin/d3d8statecheck" "$here/test-d3d8-state.c"
"$work/bin/d3d8statecheck"
${cc} -O2 -std=c11 -Wall -Wextra -Werror -I"$here/../.." -I"$here/../../libretro-common/include" \
    -fsanitize=undefined -fsanitize-undefined-trap-on-error \
    -o "$work/bin/vfsreadcheck" "$here/test-vfs-read.c"
"$work/bin/vfsreadcheck"
python3 "$here/test-vk-cow-tail.py" "$here/../.." "$cc"
python3 "$here/test-vk-arena-flush.py" "$here/../.." "$cc"
python3 "$here/test-inline-index-bounds.py" "$here/../.." "$cc"
${cc} -O2 -std=c11 -Wall -o "$work/bin/scanoutcheck" "$here/test-scanout.c"
${cc} -O2 -std=c11 -Wall -I"$here/../.." -o "$work/bin/mcpxcheck" "$here/test-mcpx-boot.c"
"$work/bin/mcpxcheck"
"$work/bin/scanoutcheck"
${cc} -O2 -std=c11 -Wall -o "$work/bin/scanoutbgcheck" "$here/test-scanout-background.c"
"$work/bin/scanoutbgcheck"
${cc} -O2 -std=c11 -Wall -o "$work/bin/scanoutregions" "$here/test-scanout-regions.c"
"$work/bin/scanoutregions"
${cc} -O2 -std=c11 -Wall -o "$work/bin/scanoutbytes" "$here/test-scanout-bytes.c"
"$work/bin/scanoutbytes"
# The audio pull's margin without waiting for the DSPs' thread (monitor.h)
${cc} -O2 -std=c99 -Wall -o "$work/bin/audiomargin" "$here/test-audio-margin.c"
"$work/bin/audiomargin"
${cc} -O2 -std=c99 -Wall -fsanitize=undefined -fsanitize-undefined-trap-on-error \
    -I"$here/../.." -o "$work/bin/audiovolume" "$here/test-audio-volume.c" -lm
"$work/bin/audiovolume"
${cc} -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
    -fsanitize-undefined-trap-on-error -I"$here/../.." \
    -o "$work/bin/svfcheck" "$here/test-svf.c"
"$work/bin/svfcheck"
${cc} -O2 -std=c11 -Wall -Wextra -Werror -fsanitize=undefined \
    -fsanitize-undefined-trap-on-error -I"$here/../.." \
    -o "$work/bin/hrtfcheck" "$here/test-hrtf.c"
"$work/bin/hrtfcheck"
${cc} -O2 -std=c11 -Wall -Wextra -Werror -Wno-sign-compare \
    -fsanitize=undefined -fsanitize-undefined-trap-on-error -I"$here/../.." \
    -o "$work/bin/adpcmwindow" "$here/test-adpcm-window.c"
"$work/bin/adpcmwindow"
${cc} -O2 -std=c99 -Wall -I"$here/../.." -o "$work/bin/surfaceclear" "$here/test-surface-clear.c"
"$work/bin/surfaceclear"
${cc} -O2 -std=c99 -Wall -I"$here/../.." -o "$work/bin/vramranges" "$here/test-vram-ranges.c"
"$work/bin/vramranges"
python3 "$here/test-texture-dirty.py" "$here/../.." "$cc"
python3 "$here/test-texture-aux-retirement.py" "$here/../.." "$cc"
python3 "$here/test-dirty-page-runs.py" "$here/../.." "$cc"
python3 "$here/test-apu-stream-dirty.py" "$here/../.." "$cc"
python3 "$here/test-gl-vertex-sparse.py" "$here/../.." "$cc"
python3 "$here/test-inline-vertex-storage.py" "$here/../.." "$cc"
python3 "$here/test-gl-report-storage.py" "$here/../.." "$cc"
python3 "$here/test-vk-depth-source.py" "$here/../.." "$cc"
python3 "$here/test-seed-batch-read.py" "$here/../.." "$cc"
python3 "$here/test-vulkan-surface-age.py" "$here/../.." "$cc"
python3 "$here/test-gl-readpixels-flip.py" "$here/../.." "$cc"
python3 "$here/test-gl-readback-fused.py" "$here/../.." "$cc"
python3 "$here/test-memory-callback-rcu.py" "$here/../.." "$cc"
python3 "$here/test-memory-callback-overlap.py" "$here/../.." "$cc"
python3 "$here/test-dma-map.py" "$here/../.." "$cc"
python3 "$here/test-dma-retry.py" "$here/../.." "$cc"
python3 "$here/test-aiocb-owner.py" "$here/../.." "$cc"
python3 "$here/test-dma-transfer.py" "$here/../.." "$cc"
python3 "$here/test-qcow2-cursor.py" "$here/../.." "$cc"
python3 "$here/test-eeprom-sha1.py" "$here/../.." "$cc"
python3 "$here/test-nvnet-tx-borrow.py" "$here/../.." "$cc"
python3 "$here/test-nvnet-rx-snapshot.py" "$here/../.." "$cc"
python3 "$here/test-nvnet-mac-filter.py" "$here/../.." "$cc"
python3 "$here/test-io-recompile.py" "$here/../.." "$cc"
python3 "$here/test-tb-lookup-state.py" "$here/../.." "$cc"
python3 "$here/test-rdpmc.py" "$here/../.." "$cc"
python3 "$here/test-packed-uniforms.py" "$here/../.." "$cc"
python3 "$here/test-page-collection.py" "$here/../.." "$cc"
python3 "$here/test-region-tbs.py" "$here/../.." "$cc"
python3 "$here/test-retail-seed-name.py" "$here/../.." "$cc"
python3 "$here/test-vsh-state-cache.py" "$here/../.." "$cc"
python3 "$here/test-shader-layout.py" "$here/../.." "$cc"
python3 "$here/test-spv-geom.py" "$here/../.." "$cc"
python3 "$here/test-spv-clear.py" "$here/../.." "$cc"
python3 "$here/test-spv-depth.py" "$here/../.." "$cc"
python3 "$here/test-spv-swizzle.py" "$here/../.." "$cc"
python3 "$here/test-fixed-shader-ownership.py" "$here/../.." "$cc"
python3 "$here/test-tb-code-hash.py" "$here/../.." "$cc"
python3 "$here/test-texture-layout.py" "$here/../.." "$cc"
python3 "$here/test-texture-reinterpret.py" "$here/../.." "$cc"
python3 "$here/test-texture-cow-ordering.py" "$here/../.." "$cc"
python3 "$here/test-degenerate-texture-vram.py" "$here/../.." "$cc"
python3 "$here/test-depth-transfer-capacity.py" "$here/../.." "$cc"
python3 "$here/test-vk-d16-borrow.py" "$here/../.." "$cc"
python3 "$here/test-high-resolution-depth.py" "$here/../.." "$cc"
python3 "$here/test-depth-upload-footprint.py" "$here/../.." "$cc"
python3 "$here/test-depth-readback-capacity.py" "$here/../.." "$cc"
python3 "$here/test-tlb-dirty.py" "$here/../.." "$cc"
python3 "$here/test-uniform-stage-uploads.py" "$here/../.." "$cc"
python3 "$here/test-uniform-inputs.py" "$here/../.." "$cc"
python3 "$here/test-uniform-rows.py" "$here/../.." "$cc"
$cc -O2 -Wall -I"$here/../.." -o "$work/bin/test-spv-reads" \
    "$here/test-spv-reads.c" "$here/../../hw/xbox/nv2a/pgraph/spv/reads.c" \
    "$here/../../hw/xbox/nv2a/pgraph/spv/glslc.c" \
    "$here/../../hw/xbox/nv2a/pgraph/spv/glslc_lex.c" -lm
"$work/bin/test-spv-reads" "$here/data/spv-dxbc/"*.spv
python3 "$here/test-vertex-fetch-span.py" "$here/../.." "$cc"
python3 "$here/test-vertex-snapshot-cache.py" "$here/../.." "$cc"
python3 "$here/test-vk-vertex-copies.py" "$here/../.." "$cc"
python3 "$here/test-vk-vertex-formats.py" "$here/../.." "$cc"
python3 "$here/test-vk-worker-modules.py" "$here/../.." "$cc"
python3 "$here/test-worker-direct.py" "$here/../.." "$cc"
python3 "$here/test-worker-drain.py" "$here/../.." "$cc"
python3 "$here/test-seed-completion.py" "$here/../.." "$cc"
python3 "$here/test-seed-dispatch.py" "$here/../.." "$cc"
python3 "$here/test-worker-key-hash.py" "$here/../.." "$cc" --clear-baseline --check-only
python3 "$here/test-pre-module-keys.py" "$here/../.." "$cc" --fragment-clear-baseline --check-only
python3 "$here/test-pre-module-keys.py" "$here/../.." "$cc" --geometry-clear-baseline --check-only
python3 "$here/test-prepare-xiso.py"
# Production GL transfers against Mesa's GL on a surfaceless EGL display
case $core in
*.so)
    python3 "$here/test-gl-texture-recycle.py" "$here/../.."
    python3 "$here/test-gl-texture-reinterpret.py" "$here/../.." "$cc"
    python3 "$here/test-gl-upload-alignment.py" "$here/../.." "$cc"
    python3 "$here/test-rgb655-unswizzle.py" "$here/../.." "$cc"
    python3 "$here/test-palette-unswizzle.py" "$here/../.." "$cc"
    python3 "$here/test-gl-texture-scratch.py" "$here/../.." "$cc"
    python3 "$here/test-gl-scale-scratch.py" "$here/../.." "$cc"
    python3 "$here/test-gl-pitched-surface.py" "$here/../.." "$cc"
    python3 "$here/test-gl-high-resolution-depth.py" "$here/../.." --cc "$cc"
    python3 "$here/test-gl-volume-compression.py" "$here/../.." "$cc"
    python3 "$here/test-packed-overlay.py" "$here/../.." "$cc"
    python3 "$here/test-surface-blend.py" "$here/../.." "$cc" --gl
    python3 "$here/test-barycentric-overflow.py" "$here/../.." "$cc"
    # The MCPX HLE boot with synthetic flash images, in the Linux harness
    rm -rf "$work/mcpxhle"
    python3 "$here/test-mcpx-hle.py" "$core" "$h" "$work/mcpxhle"
    ;;
esac
# The voice processor's own functions, lifted from vp.c: decoding, the
# resampler, filters, gains, voice ends and the frame's voice list
TAIL_TEST_CFLAGS="-fno-wrapv -fsanitize=undefined -fsanitize-undefined-trap-on-error" \
    python3 "$here/test-voice-tail.py" "$here/../.." "$cc"
# The voice processor's frame on four threads the same as on one
python3 "$here/test-vp-threads.py" "$here/../.." "$cc"
# The VP's integer pitch, cutoff and envelope curves and kernel table
# against the double-precision code they replaced, sampled ("full": all)
${cc} -O2 -std=c99 -Wall -I"$here/../.." -o "$work/bin/vpmath" "$here/test-vpmath.c" -lm
"$work/bin/vpmath"
${cc} -O2 -std=c99 -Wall -o "$work/bin/sinecheck" "$here/sinecheck.c"
${cc} -O2 -std=c99 -Wall -o "$work/bin/rampcheck" "$here/rampcheck.c"
${cc} -O2 -std=c99 -Wall -o "$work/bin/mkdisc" "$here/mkdisc.c"
"$work/bin/mkdisc" "$work/disc.iso"
# The HDD's qcow2 images (block/qcow2-raw.c, block/libretro-qcow2.c), on
# their own: the bundled image written out raw; then, where there is a
# qemu-img to make the images and judge them (the Linux CI installs it),
# random writes, zeroed ranges and reads on qcow2 images of every kind
# xemu has (versions 2 and 3, 64 KB and 4 KB clusters, compressed, with a
# snapshot, the bundled HDD), each checked against a raw copy. qemu-img
# check must find no errors and no leaks, qemu-img compare no difference,
# the snapshot must read as it was taken; and an image whose writer is
# killed partway must still have no errors (leaks at most).
lrc="$here/../../libretro-common"
# The core's GLib (libretro/glib) on its own: containers, strings, paths,
# files, checksums and the main context as QEMU drives it. With the
# Windows core under Wine, its Windows build as well.
glibsrc="$here/test-glib.c $here/../glib/gcontainers.c $here/../glib/gcore.c \
    $here/../glib/gfile.c $here/../glib/gmain.c $here/../glib/gunix.c \
    $lrc/compat/compat_strl.c $lrc/compat/compat_posix_string.c \
    $lrc/compat/fopen_utf8.c $lrc/encodings/encoding_utf.c \
    $lrc/encodings/encoding_base64.c $lrc/hash/lrc_hash.c \
    $lrc/features/features_cpu.c $lrc/file/file_path.c \
    $lrc/file/file_path_io.c $lrc/file/retro_dirent.c \
    $lrc/streams/file_stream.c $lrc/string/stdstring.c \
    $lrc/string/rstrtod.c $lrc/time/rtime.c $lrc/vfs/vfs_implementation.c"
glibflags="-O2 -std=gnu11 -w -I$here/../glib -I$lrc/include -Dpath_is_absolute=lrc_path_is_absolute"
mkdir -p "$work/glib"
# shellcheck disable=SC2086
${cc} $glibflags -o "$work/bin/glibtest" $glibsrc -lpthread
"$work/bin/glibtest" "$work/glib"
${cc} -O2 -std=gnu11 -Wall -DHAVE_THREADS -I"$lrc/include" \
    -o "$work/bin/mpsctest" "$here/test-mpsc.c" "$lrc/rthreads/rthreads.c" -lpthread
"$work/bin/mpsctest"
python3 "$here/test-cpu-work.py" "$here/../.." "$cc"
python3 "$here/test-glslgen-queue.py" "$here/../.." "$cc"
python3 "$here/test-shader-cache-handoff.py" "$here/../.." "$cc"
python3 "$here/test-vk-ready-order.py" "$here/../.." "$cc"
python3 "$here/test-seed-merge-view.py" "$here/../.." "$cc"
python3 "$here/test-vk-pcache-worker.py" "$here/../.." "$cc"
python3 "$here/test-pipeline-cache-export.py" "$here/../.." "$cc"
python3 "$here/test-pipeline-job-view.py" "$here/../.." "$cc"
python3 "$here/test-pipeline-ahead-key.py" "$here/../.." "$cc"
python3 "$here/test-vk-texture-pipeline.py" "$here/../.." "$cc"
python3 "$here/test-vk-draw-binds.py" "$here/../.." "$cc"
python3 "$here/test-gpl-lookup-cache.py" "$here/../.." "$cc"
python3 "$here/test-wgl-context-versions.py" "$here/../.." "$cc"

python3 "$here/test-gl-module-export.py" "$here/../.." "$cc"
python3 "$here/test-gl-module-load.py" "$here/../.." "$cc"
python3 "$here/test-gl-prewarm-traversal.py" "$here/../.." "$cc"
python3 "$here/test-gl-disk-writer.py" "$here/../.." "$cc"
case $h in
wine*)
    # shellcheck disable=SC2086
    ${HARNESS_CC:-x86_64-w64-mingw32-gcc} $glibflags -o "$work/bin/glibtest.exe" \
        $glibsrc -static
    wine "$work/bin/glibtest.exe" "$(path "$work/glib")"
    ${HARNESS_CC:-x86_64-w64-mingw32-gcc} -O2 -std=gnu99 -DHAVE_THREADS \
        -I"$lrc/include" "$here/test-eventcount-spin.c" \
        "$lrc/rthreads/rthreads.c" "$lrc/features/features_cpu.c" "$lrc/time/rtime.c" \
        -static -o "$work/bin/eventcountspin.exe"
    for tier in alert keyed event; do
        RETRO_EVENTCOUNT_WIN32=$tier wine "$work/bin/eventcountspin.exe"
    done
    ;;
esac
${cc} -O2 -std=gnu11 -Wall -DLR_FILE_FILESTREAM=0 -I"$lrc/include" -o "$work/bin/qcow2test" "$here/test-qcow2.c" \
    "$here/../../block/qcow2-raw.c" "$here/../../block/libretro-qcow2.c" \
    "$here/../../block/libretro-file.c" \
    "$lrc/encodings/encoding_deflate.c" "$lrc/encodings/encoding_crc32.c" \
    "$lrc/features/features_cpu.c" "$lrc/time/rtime.c" "$lrc/compat/compat_strl.c" -lpthread
"$work/bin/qcow2test" "$here/../../data/xbox_hdd.qcow2" "$work"
${cc} -O2 -std=gnu99 -Wall -DLR_FILE_FILESTREAM=0 -I"$here/../.." -I"$lrc/include" \
    -Dlr_file_pwrite=counted_convert_write -c "$here/../../block/qcow2-raw.c" \
    -o "$work/bin/qcow2-tail.o"
${cc} -O2 -std=gnu99 -Wall -DLR_FILE_FILESTREAM=0 -I"$here/../.." -I"$lrc/include" \
    "$here/test-qcow2-tail.c" "$work/bin/qcow2-tail.o" "$here/../../block/libretro-file.c" \
    "$lrc/encodings/encoding_deflate.c" "$lrc/encodings/encoding_crc32.c" \
    "$lrc/features/features_cpu.c" "$lrc/time/rtime.c" "$lrc/compat/compat_strl.c" \
    -lpthread -o "$work/bin/qcow2tailtest"
"$work/bin/qcow2tailtest" "$work/qcow2-tail.img"
# File-vector validation applies before native or mapped I/O.
FILE_VECTOR_CFLAGS='' FILE_VECTOR_BINARY="$work/bin/filevectorstest" \
    python3 "$here/test-file-vectors.py" "$here/../.." "$cc" "$work/file-vectors.img"
# The POSIX backend retries interrupted syncs, including during close.
case $(uname -s) in
MINGW*|MSYS*) ;;
*)
    ${cc} -O2 -std=gnu99 -Wall -DLR_FILE_FILESTREAM=0 -I"$here/../.." \
        -Dfdatasync=test_sync -Dfsync=test_sync \
        -c "$here/../../block/libretro-file.c" -o "$work/bin/file-sync.o"
    ${cc} -O2 -std=gnu99 -Wall -DLR_FILE_FILESTREAM=0 -I"$here/../.." \
        "$here/test-file-sync.c" "$work/bin/file-sync.o" -o "$work/bin/filesynctest"
    "$work/bin/filesynctest" "$work/file-sync.img"
    ;;
esac
# GNU linker wrapping intercepts optimized POSIX calls without header renaming.
case $(uname -s) in
Linux*)
    ${cc} -O2 -std=gnu99 -Wall -Wextra -Werror -DLR_FILE_FILESTREAM=0 \
        -I"$here/../.." "$here/test-file-short.c" \
        "$here/../../block/libretro-file.c" \
        -Wl,--wrap=pread,--wrap=pwrite,--wrap=preadv,--wrap=pwritev \
        -o "$work/bin/fileshorttest"
    "$work/bin/fileshorttest" "$work/file-short.img"
    ;;
esac
if command -v qemu-img >/dev/null 2>&1; then
    python3 "$here/test-qcow2-workspace.py" "$here/../.." "$cc"
    python3 "$here/test-qcow2-input-view.py" "$here/../.." "$cc"
    python3 "$here/test-qcow2-read-views.py" "$here/../.." "$cc"
    python3 "$here/test-file-retained-view.py" "$here/../.." "$cc"
    python3 "$here/test-qcow2-zero-init.py" "$here/../.." "$cc"
fi

# Count the production qcow2 layer's file calls without replacing its backend.
# The production retained decode buffer uses C11 max_align_t/_Alignas.
${cc} -O2 -std=gnu11 -Wall -DLR_FILE_FILESTREAM=0 -I"$here/../.." -I"$lrc/include" \
    -Dlr_file_sync=counted_sync -Dlr_file_zero=counted_zero -Dlr_file_pwrite=counted_pwrite \
    -Dlr_file_pread=counted_pread -Dlr_file_preadv=counted_preadv -Dlr_file_pwritev=counted_pwritev \
    -c "$here/../../block/libretro-qcow2.c" -o "$work/bin/qcow2-spans.o"
${cc} -O2 -std=gnu99 -Wall -DLR_FILE_FILESTREAM=0 -I"$here/../.." -I"$lrc/include" \
    -o "$work/bin/qcow2spans" "$here/test-qcow2-spans.c" "$work/bin/qcow2-spans.o" \
    "$here/../../block/libretro-file.c" "$lrc/encodings/encoding_deflate.c" \
    "$lrc/encodings/encoding_crc32.c" \
    "$lrc/features/features_cpu.c" "$lrc/time/rtime.c" "$lrc/compat/compat_strl.c" -lpthread
cp "$here/../../data/xbox_hdd.qcow2" "$work/qcow2-spans.qcow2"
"$work/bin/qcow2spans" "$work/qcow2-spans.qcow2"
cp "$here/../../data/xbox_hdd.qcow2" "$work/qcow2-autoclear.qcow2"
"$work/bin/qcow2spans" "$work/qcow2-autoclear.qcow2" --autoclear
cp "$here/../../data/xbox_hdd.qcow2" "$work/qcow2-l2pub.qcow2"
"$work/bin/qcow2spans" "$work/qcow2-l2pub.qcow2" --l2pub
echo "== mapped read-only file I/O"
case $core in
*.dll)
    case $(uname -s) in
    MINGW*|MSYS*)
        make -s -C "$here/../.." platform=win fileiotest
        "$here/fileiotest.exe" "$(path "$work/fileio-sparse.img")"
        ;;
    *)
        make -s -C "$here/../.." platform=win \
            CROSS_PREFIX="${HARNESS_CROSS_PREFIX:-x86_64-w64-mingw32-}" fileiotest
        wine "$here/fileiotest.exe" "$(path "$work/fileio-sparse.img")"
        ;;
    esac
    ;;
*)
    make -s -C "$here/../.." fileiotest
    "$here/fileiotest" "$work/fileio-sparse.img"
    ;;
esac
if command -v qemu-img >/dev/null 2>&1; then
    qemu-img check "$work/qcow2-spans.qcow2"
    "$work/bin/qcow2spans" "$work/replacement.raw" --make-raw
    for kind in compressed v2 snapshot v2-snapshot; do
        image="$work/replacement-$kind.qcow2"
        case $kind in
        compressed) qemu-img convert -f raw -O qcow2 -c "$work/replacement.raw" "$image" ;;
        v2*) qemu-img convert -f raw -O qcow2 -o compat=0.10 "$work/replacement.raw" "$image" ;;
        snapshot) qemu-img convert -f raw -O qcow2 "$work/replacement.raw" "$image" ;;
        esac
        if [ "$kind" = snapshot ] || [ "$kind" = v2-snapshot ]; then
            qemu-img snapshot -c original "$image"
        fi
        cp "$image" "$work/zero-$kind.qcow2"
        cp "$image" "$work/l2-$kind.qcow2"
        "$work/bin/qcow2spans" "$image" --replace
        "$work/bin/qcow2spans" "$work/zero-$kind.qcow2" --zero
        "$work/bin/qcow2spans" "$work/l2-$kind.qcow2" --l2pub
        qemu-img check "$image"
        qemu-img check "$work/zero-$kind.qcow2"
        qemu-img check "$work/l2-$kind.qcow2"
        if [ "$kind" = snapshot ] || [ "$kind" = v2-snapshot ]; then
            qemu-img convert -l snapshot.name=original -O raw "$image" "$work/replacement-snapshot.raw"
            cmp "$work/replacement.raw" "$work/replacement-snapshot.raw"
            qemu-img convert -l snapshot.name=original -O raw "$work/zero-$kind.qcow2" "$work/zero-snapshot.raw"
            cmp "$work/replacement.raw" "$work/zero-snapshot.raw"
            qemu-img convert -l snapshot.name=original -O raw "$work/l2-$kind.qcow2" "$work/l2-snapshot.raw"
            cmp "$work/replacement.raw" "$work/l2-snapshot.raw"
        fi
    done
    qemu-img create -f qcow2 -o cluster_size=2097152 "$work/zero-large.qcow2" 8M
    "$work/bin/qcow2spans" "$work/zero-large.qcow2" --zero
    qemu-img check "$work/zero-large.qcow2"
    q="$work/qcow2"
    mkdir -p "$q"
    head -c 40000000 /dev/urandom > "$q/base.raw"
    truncate -s 128M "$q/base.raw"
    seed=1
    for kind in v3 v2 v3-4k compressed snapshot bundled; do
        rm -f "$q/img.qcow2"
        case $kind in
        v3) qemu-img convert -O qcow2 -o compat=1.1 "$q/base.raw" "$q/img.qcow2" ;;
        v2) qemu-img convert -O qcow2 -o compat=0.10 "$q/base.raw" "$q/img.qcow2" ;;
        v3-4k) qemu-img convert -O qcow2 -o cluster_size=4096 "$q/base.raw" "$q/img.qcow2" ;;
        compressed) qemu-img convert -c -O qcow2 "$q/base.raw" "$q/img.qcow2" ;;
        snapshot) qemu-img convert -O qcow2 "$q/base.raw" "$q/img.qcow2"
                  qemu-img snapshot -c s1 "$q/img.qcow2" ;;
        bundled) cp "$here/../../data/xbox_hdd.qcow2" "$q/img.qcow2" ;;
        esac
        rm -f "$q/ref.raw"
        qemu-img convert -O raw "$q/img.qcow2" "$q/ref.raw"
        "$work/bin/qcow2test" --workload "$q/img.qcow2" "$q/ref.raw" $seed 600
        seed=$((seed + 1))
        qemu-img check "$q/img.qcow2" >"$q/check.txt" 2>&1 || {
            cat "$q/check.txt"; echo "FAIL: qemu-img check, $kind image"; exit 1; }
        qemu-img compare "$q/img.qcow2" "$q/ref.raw" >/dev/null || {
            echo "FAIL: the $kind image differs from its reference"; exit 1; }
        if [ $kind = snapshot ]; then
            rm -f "$q/s1.raw"
            qemu-img convert -l snapshot.name=s1 -O raw "$q/img.qcow2" "$q/s1.raw"
            cmp "$q/s1.raw" "$q/base.raw" || {
                echo "FAIL: the snapshot changed under the writes"; exit 1; }
        fi
        echo "qcow2, $kind: qemu-img check clean, the same as its reference"
    done
    case $(uname -s) in
    Linux)
        for i in 1 2 3 4 5 6; do
            set +e
            timeout -s KILL 0.0$i "$work/bin/qcow2test" --workload "$q/img.qcow2" \
              "$q/ref.raw" $((100 + i)) 1000000 >/dev/null 2>&1
            qemu-img check "$q/img.qcow2" >"$q/check.txt" 2>&1
            rc=$?
            set -e
            # 0: clean, 3: leaked clusters only; 2 would be corruption
            [ $rc -eq 0 ] || [ $rc -eq 3 ] || {
                cat "$q/check.txt"; echo "FAIL: a killed writer left the image corrupt"; exit 1; }
        done
        echo "qcow2: a writer killed six times left no errors"
        ;;
    esac
else
    echo "qcow2 writes: skipped, no qemu-img to make and check the images"
fi
nasm -f bin -o "$work/sys/parallel-xbox/mcpx_1.0.bin" "$here/rom/bootrom.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysr/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysr/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/rep.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysc/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysc/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/cf.asm"
mkdir -p "$work/syscs/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syscs/parallel-xbox/"
nasm -f bin -DSTI_BOUNDARY -I"$here/rom/" -o "$work/syscs/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/cf.asm"
mkdir -p "$work/sysrf/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysrf/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysrf/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/interrupt-rf.asm"
mkdir -p "$work/systwo/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/systwo/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/systwo/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/two-page.asm"
mkdir -p "$work/sysshuf/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysshuf/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysshuf/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/sse-shuffle.asm"
mkdir -p "$work/sysft0/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysft0/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysft0/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/x87-scratch.asm"
mkdir -p "$work/sysmmx/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysmmx/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysmmx/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/mmx-tags.asm"
mkdir -p "$work/sysmmxscalar/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysmmxscalar/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysmmxscalar/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/mmx-scalar.asm"
mkdir -p "$work/sysfsw/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysfsw/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysfsw/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/x87-status.asm"
mkdir -p "$work/sysdvdprofile/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysdvdprofile/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysdvdprofile/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/dvd-profile.asm"
mkdir -p "$work/sysdvdpio/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysdvdpio/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysdvdpio/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/dvd-pio-phase.asm"

mkdir -p "$work/sysxd/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysxd/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysxd/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/direct-core.asm"
mkdir -p "$work/sysd3d8/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysd3d8/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysd3d8/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/d3d8-state.asm"
# (the code Ninja Gaiden Black's Unlocked FPS puts into the game, as it is)
mkdir -p "$work/sysngb/parallel-xbox" "$work/ngb"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysngb/parallel-xbox/"
nasm -f bin -o "$work/ngb/ngb-fps-code.bin" "$here/../../patches/ngb/xemu-ngb-fps-code.asm"
nasm -f bin -I"$here/rom/" -I"$work/ngb/" -o "$work/sysngb/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/ngb-fps.asm"
mkdir -p "$work/sysxdbp/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysxdbp/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysxdbp/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/direct-breakpoint.asm"
mkdir -p "$work/sysxdfp/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysxdfp/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysxdfp/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/direct-fp.asm"
mkdir -p "$work/sysfcmov80/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysfcmov80/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysfcmov80/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/fcmov-80.asm"
mkdir -p "$work/sysfpload/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysfpload/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysfpload/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/x87-load-precision.asm"
mkdir -p "$work/sysgpio/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysgpio/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysgpio/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/gpio-fixed.asm"
mkdir -p "$work/syspf/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syspf/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/syspf/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/logic-parity.asm"
mkdir -p "$work/sysap/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysap/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysap/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/arithmetic-parity.asm"
mkdir -p "$work/sysapd/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysapd/parallel-xbox/"
nasm -f bin -DDEFINED_FLAGS -I"$here/rom/" -o "$work/sysapd/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/arithmetic-parity.asm"
mkdir -p "$work/syssb/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syssb/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/syssb/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/sub-byte-carry.asm"
mkdir -p "$work/sysec/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysec/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysec/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/entry-compare.asm"
mkdir -p "$work/sysei/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysei/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysei/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/entry-invalidate.asm"
mkdir -p "$work/sysaddzero/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysaddzero/parallel-xbox/"
nasm -f bin -I "$here/rom/" -o "$work/sysaddzero/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/add-zero.asm"
mkdir -p "$work/sysdl/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysdl/parallel-xbox/"
nasm -f bin -I "$here/rom/" -o "$work/sysdl/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/delay-loop.asm"
mkdir -p "$work/syssubzero/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syssubzero/parallel-xbox/"
nasm -f bin -I "$here/rom/" -o "$work/syssubzero/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/sub-zero.asm"
mkdir -p "$work/sysselfsub/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysselfsub/parallel-xbox/"
nasm -f bin -I "$here/rom/" -o "$work/sysselfsub/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/self-sub.asm"
mkdir -p "$work/syscrypto/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syscrypto/parallel-xbox/"
nasm -f bin -o "$work/syscrypto/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/crypto-ud.asm"
mkdir -p "$work/sysahf/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysahf/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysahf/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/sahf.asm"

cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysf/parallel-xbox/"
nasm -f bin -I"$here/rom/" -o "$work/sysf/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/rep-stos.asm"
nasm -f bin -I"$here/rom/" -o "$work/sys/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
for source_address in zero normal; do
  mkdir -p "$work/stream-$source_address/parallel-xbox"
  cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/stream-$source_address/parallel-xbox/"
  case $source_address in zero) pcm_define=-DPCM=0;; normal) pcm_define=;; esac
  nasm -f bin -DSTREAM $pcm_define -I"$here/rom/" \
    -o "$work/stream-$source_address/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
done
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysb/parallel-xbox/"
nasm -f bin -DBUSY -I"$here/rom/" -o "$work/sysb/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syss/parallel-xbox/"
nasm -f bin -DSPIN -I"$here/rom/" -o "$work/syss/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
mkdir -p "$work/syswait/parallel-xbox"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syswait/parallel-xbox/"
nasm -f bin -DPROVEN_WAIT -I"$here/rom/" -o "$work/syswait/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysp/parallel-xbox/"
nasm -f bin -DPAD -I"$here/rom/" -o "$work/sysp/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysg/parallel-xbox/"
nasm -f bin -DGPU -I"$here/rom/" -o "$work/sysg/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysv/parallel-xbox/"
nasm -f bin -DDVD -I"$here/rom/" -o "$work/sysv/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysh/parallel-xbox/"
nasm -f bin -DHDD -I"$here/rom/" -o "$work/sysh/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syshc/parallel-xbox/"
nasm -f bin -DHDDCACHE -I"$here/rom/" -o "$work/syshc/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysa/parallel-xbox/"
nasm -f bin -DACI -I"$here/rom/" -o "$work/sysa/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syse/parallel-xbox/"
nasm -f bin -DEP -I"$here/rom/" -o "$work/syse/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysd/parallel-xbox/"
nasm -f bin -DDSP -DGP_PASSES=16 -I"$here/rom/" -o "$work/sysd/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/sysw/parallel-xbox/"
nasm -f bin -DDSP -DGP_PASSES=16 -DGPWRITE -I"$here/rom/" -o "$work/sysw/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"

cp "$work/sys/parallel-xbox/mcpx_1.0.bin" "$work/syswork/parallel-xbox/"
nasm -f bin -DEXITWORK -I"$here/rom/" -o "$work/syswork/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"

t() { echo "== $1"; shift; timeout 300 "$@"; }

# The plain test ROMs play their tone on the voice processor alone and never
# start the DSPs: their tests run without APU DSP Emulation, which is on by
# default where the core has the JIT (a game's DSP programs make its sound).
vp="--opt xemu_use_dsp=disabled"

# The core's folder in the system directory is made at load, also where the
# BIOS is missing and the load ends there: a user has the folder to put
# the files in.
rm -rf "$work/sysnone"
mkdir -p "$work/sysnone"
$h "$(path "$core")" "$(path "$work/sysnone")" --frames 1 >"$work/sysnone.txt" 2>&1 || true
grep -q "Xbox BIOS not found" "$work/sysnone.txt" || {
  echo "FAIL: a load with no BIOS did not end at the BIOS"; exit 1; }
[ -d "$work/sysnone/parallel-xbox" ] || {
  echo "FAIL: system/parallel-xbox was not made at load"; exit 1; }

# SSL offsets are physical addresses; zero must play the same source bytes.
for source_address in normal zero; do
  t "SSL source address $source_address" $h "$(path "$core")" "$(path "$work/stream-$source_address")" \
    $vp --frames 60 --strict --wav "$(path "$work/stream-$source_address.wav")" \
    >"$work/stream-$source_address.txt"
done
python3 "$here/check-stream-address.py" "$work/stream-normal.wav" "$work/stream-zero.wav"

python3 "$here/test-pfifo-no-progress.py" "$here/../.."
python3 "$here/test-pfifo-pusher.py" "$here/../.." "$cc"
python3 "$here/test-marked-writes.py" "$here/../.." "$cc"
python3 "$here/test-texture-words.py" "$here/../.." "$cc"
python3 "$here/test-vsh-lit-reads.py" "$here/../.." "$cc"
python3 "$here/test-blit-copy.py" "$here/../.."
python3 "$here/test-gl-cache-strings.py" "$here/../.."
python3 "$here/test-tb-store-overlap.py" "$here/../.."
python3 "$here/test-tb-code-map.py" "$here/../.." "$cc" --faults

# REP MOVS/STOS: per-element memory semantics, debug/RF behavior, pending IRQ
# after STI, a fault/restart and self-modifying/two-page code. The same
# architectural results must hold with and without CPU Boost chaining.
for op in movs stos; do
  case $op in movs) repsys="$work/sysr";; stos) repsys="$work/sysf";; esac
  for boost in enabled disabled; do
    t "REP $op, CPU Boost $boost" $h "$(path "$core")" "$(path "$repsys")" \
      $vp --opt "xemu_cpu_boost=$boost" --frames 20 --strict \
      --peek 0x300000 --peek 0x300004 --peek 0x300008 --peek 0x30000c \
      --peek 0x300014 --peek 0x300018 --peek 0x30001c \
      --peek 0x300024 >"$work/rep-$op-$boost.txt"
    for want in "peek_0x300000=0x5245504f" "peek_0x300004=0x00000000" \
                "peek_0x300008=0x00000005" "peek_0x30000c=0x00000001" \
                "peek_0x300014=0x000fffff" "peek_0x300018=0x00000001" \
                "peek_0x30001c=0x00000008" \
                "peek_0x300024=0x00000005"; do
        if ! grep -q "$want" "$work/rep-$op-$boost.txt"; then
            cat "$work/rep-$op-$boost.txt"
            echo "FAIL: REP $op ($boost): expected $want"
            exit 1
        fi
    done
  done
done

# CF across block boundaries: every flag-setting instruction, then a jump,
# then a block that reads CF before setting the flags (rom/cf.asm). With CPU
# Boost the next block knows the class of CC_OP it starts with (its TB
# flags) and computes CF inline; without, helper_cc_compute_c does. Both
# must see the CF the instruction left.
for boost in enabled disabled; do
  t "CF across blocks, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysc")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 30 --strict \
    --peek 0x300000 --peek 0x300004 >"$work/cf-$boost.txt"
  if ! grep -q "peek_0x300000=0x4b4f4643" "$work/cf-$boost.txt"; then
    cat "$work/cf-$boost.txt"
    echo "FAIL: CF across blocks ($boost): case $(grep -o 'peek_0x300004=.*' "$work/cf-$boost.txt")"
    exit 1
  fi
done

# Carry in the instruction covered by STI's interrupt shadow. PICs masked.
for boost in enabled disabled; do
  t "CF after STI, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/syscs")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 30 --strict \
    --peek 0x300000 --peek 0x300004 >"$work/cf-sti-$boost.txt"
  if ! grep -q "peek_0x300000=0x4b4f4643" "$work/cf-sti-$boost.txt"; then
    cat "$work/cf-sti-$boost.txt"
    echo "FAIL: CF after STI ($boost)"; exit 1
  fi
done

# RF in the EFLAGS image of an interrupt, a fault and INT n. A hardware
# interrupt that sets it costs a one-off block each time it returns.
for boost in enabled disabled; do
  for cpu in recompiler direct; do
    t "RF pushed by events, CPU Core $cpu, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysrf")" \
      $vp --opt "xemu_cpu_boost=$boost" --opt "xemu_cpu_core=$cpu" --frames 30 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/rf-$boost-$cpu.txt"
    if ! grep -q "peek_0x300000=0x4b4f4652" "$work/rf-$boost-$cpu.txt"; then
      cat "$work/rf-$boost-$cpu.txt"
      echo "FAIL: RF pushed by events ($cpu, $boost): case $(grep -o 'peek_0x300004=.*' "$work/rf-$boost-$cpu.txt")"
      exit 1
    fi
  done
done

# Cached two-page entries must honor both page invalidations and remapping.
for boost in enabled disabled; do
  t "two-page remap/SMC/fault, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/systwo")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 --peek 0x300028 >"$work/two-page-$boost.txt"
  for want in "peek_0x300000=0x4b4f5054" "peek_0x300004=0x00000000" "peek_0x300028=0x00000001"; do
    grep -q "^$want$" "$work/two-page-$boost.txt" || {
      cat "$work/two-page-$boost.txt"
      echo "FAIL: two-page invalidation ($boost)"; exit 1;
    }
  done
done

# Video > Skip Redundant Render State (rom/d3d8-state.asm): the
# ROM's XBE image has the Direct3D library's four function heads; with the
# option on they are rewritten at the image's entry point, and a call with
# the value the device already has sets no dirty bit (R+0x30: one bit a
# call that did - all ten with the option off, none with it on), while
# everything a call with a new value does is the same either way. Under
# each CPU core a host has.
d3d8_cores=recompiler
case $(uname -m) in x86_64|amd64) d3d8_cores="recompiler direct" ;; esac
for cpu in $d3d8_cores; do
  for state in disabled enabled; do
    t "d3d8-state.asm, CPU Core $cpu, Skip Redundant Render State $state" \
      $h "$(path "$core")" "$(path "$work/sysd3d8")" \
      $vp --opt "xemu_cpu_core=$cpu" --opt "xemu_skip_redundant_state=$state" \
      --frames 60 --strict --peek 0x300000 --peek 0x300004 --peek 0x300030 \
      >"$work/d3d8-$cpu-$state.txt" 2>&1
    want=0x000003ff
    [ "$state" = enabled ] && want=0x00000000
    for line in "peek_0x300000=0x4b4f3844" "peek_0x300030=$want"; do
      grep -q "^$line$" "$work/d3d8-$cpu-$state.txt" || {
        grep -E '^peek_|Skip Redundant' "$work/d3d8-$cpu-$state.txt"
        echo "FAIL: d3d8-state.asm (CPU Core $cpu, option $state): wanted $line"
        exit 1
      }
    done
    if [ "$state" = enabled ] &&
       ! grep -q "2 SetMaterial-like and 2 SetTransform heads" "$work/d3d8-$cpu-$state.txt"; then
      echo "FAIL: d3d8-state.asm: the four heads were not rewritten (CPU Core $cpu)"
      exit 1
    fi
  done
done

# The direct CPU core (CPU Core: Direct x86, x86-64 hosts). What it must get
# right about guest memory with paging on (rom/direct-core.asm: aliases,
# remapping, TLB flushes, #PF, rewritten code, wrapping addresses), about
# x87, MMX, SSE, the string instructions and DIV, which it runs as the
# host's own (rom/direct-fp.asm: the floating-point state across blocks,
# calls, faults and device accesses; #PF, #DE, #GP and #NM at their
# instructions), then the CPU test
# ROMs: under it, each gives what it gives under the recompiler, to the
# byte of RAM and the sample of sound, with CPU Boost on and off. And blocks
# did run directly: a Linux core says how many (XEMU_XD_STATS); a core whose
# host cannot (it says so and uses the recompiler) still has to match.
#
# The direct core's floating point is the processor's (test-xd-translate.py
# holds it to that, instruction by instruction). The recompiler's is that
# with Hard FPU off; with it on (the default) it computes the x87 in
# doubles. Every ROM is compared with the default, and the ROMs with
# floating point once more with Hard FPU off, the exact reference: the
# same RAM and sound under both cores, all four ways. (direct-fp.asm's
# cases 6 and 15 to 18 are what Hard FPU got wrong until its registers in
# doubles were kept where an exit from the middle of a block finds them.)
xd_compare() { # rom, boost, Hard FPU option or nothing, frames
  xd_rom=$1; xd_boost=$2; xd_fpu=$3
  for cpu in recompiler direct; do
    XEMU_XD_STATS=1 t "$xd_rom, CPU Core $cpu, CPU Boost $xd_boost${xd_fpu:+, Hard FPU $xd_fpu}" \
      $h "$(path "$core")" "$(path "$work/$xd_rom")" \
      $vp --opt "xemu_cpu_boost=$xd_boost" --opt "xemu_cpu_core=$cpu" \
      ${xd_fpu:+--opt "xemu_hard_fpu=$xd_fpu"} \
      --frames 60 --strict --peek 0x300000 --peek 0x300004 \
      --peek 0x300008 --peek 0x30000c --peek 0x300028 \
      >"$work/xd-$xd_rom-$xd_boost-$cpu.txt" 2>&1
    grep -E '^(audio_hash|ram_size|peek_)' \
      "$work/xd-$xd_rom-$xd_boost-$cpu.txt" >"$work/xd-$cpu.txt"
  done
  if ! cmp -s "$work/xd-recompiler.txt" "$work/xd-direct.txt"; then
    diff "$work/xd-recompiler.txt" "$work/xd-direct.txt" || true
    echo "FAIL: CPU Core Direct x86 differs from the recompiler ($xd_rom, CPU Boost $xd_boost${xd_fpu:+, Hard FPU $xd_fpu})"
    exit 1
  fi
}
case $(uname -m) in
x86_64|amd64)
  for rom in sysxd sysxdfp sysxdbp sysngb sysr sysf sysrf sysc syscs systwo sysshuf sysft0 sysmmx \
             sysmmxscalar sysfsw sysfcmov80 sysfpload syspf sysapd syssb \
             sysec sysei sysaddzero syssubzero sysselfsub sysahf sysdl; do
    for boost in enabled disabled; do
      xd_compare "$rom" "$boost" ""
      case $core in
      *.so)
        if ! grep -q "Direct x86: [1-9][0-9]* blocks" \
             "$work/xd-$rom-$boost-direct.txt"; then
          cat "$work/xd-$rom-$boost-direct.txt"
          echo "FAIL: CPU Core Direct x86 ran no block directly ($rom, CPU Boost $boost)"
          exit 1
        fi
        ;;
      esac
    done
    if [ "$rom" = sysxd ] &&
       ! grep -q "peek_0x300000=0x4b4f4458" "$work/xd-direct.txt"; then
      cat "$work/xd-direct.txt"
      echo "FAIL: direct-core.asm: case $(grep -o 'peek_0x300004=.*' "$work/xd-direct.txt")"
      exit 1
    fi
    # ... a breakpoint set on an address returned to or jumped to through a
    # register, after many such returns and jumps, is met at the next
    if [ "$rom" = sysxdbp ] &&
       ! grep -q "peek_0x300000=0x4b4f5042" "$work/xd-direct.txt"; then
      cat "$work/xd-direct.txt"
      echo "FAIL: direct-breakpoint.asm: case $(grep -o 'peek_0x300004=.*' "$work/xd-direct.txt")"
      exit 1
    fi
    # ... the counters Ninja Gaiden Black's Unlocked FPS holds to 60 a second
    if [ "$rom" = sysngb ] &&
       ! grep -q "peek_0x300000=0x4b4f474e" "$work/xd-direct.txt"; then
      cat "$work/xd-direct.txt"
      echo "FAIL: ngb-fps.asm: case $(grep -o 'peek_0x300004=.*' "$work/xd-direct.txt")"
      exit 1
    fi
    if [ "$rom" = sysxdfp ]; then
      if ! grep -q "peek_0x300000=0x4b4f5046" "$work/xd-direct.txt"; then
        cat "$work/xd-direct.txt"
        echo "FAIL: direct-fp.asm: case $(grep -o 'peek_0x300004=.*' "$work/xd-direct.txt")"
        exit 1
      fi
      # ... by its floating-point instructions as the host's own, their
      # state loaded and stored; the transcendental ones by the
      # recompiler's helpers from inside the blocks, or with one value
      # for the whole state where that will do; the two #DEs and
      # the #GP from the host's own faults.
      case $core in
      *.so)
        if ! grep -q "Direct x86: [1-9][0-9]* blocks with x87, MMX or SSE; the floating-point state loaded [1-9][0-9]* times and refused [1-9][0-9]* times, [1-9][0-9]* helpers called in blocks and [1-9][0-9]* done lightly; [0-9]* instructions left to the recompiler when reached, 3 for a fault that is not the mirror's" \
             "$work/xd-sysxdfp-disabled-direct.txt"; then
          grep "Direct x86" "$work/xd-sysxdfp-disabled-direct.txt"
          echo "FAIL: direct-fp.asm did not run its floating point, its helpers or its faults directly"
          exit 1
        fi
        ;;
      esac
    fi
    # ... and a guest that flushes its TLB over and over (case 15: 2000
    # times, 64 pages in use) has its pages mapped once, not every time:
    # the first Direct x86 core mapped 128000 here, a fault each.
    case $rom:$core in
    sysxd:*.so)
      mapped=$(sed -n 's/.*; \([0-9]*\) pages mapped.*/\1/p' \
               "$work/xd-sysxd-disabled-direct.txt")
      if [ -z "$mapped" ] || [ "$mapped" -gt 2000 ]; then
        echo "FAIL: CPU Core Direct x86 mapped ${mapped:-no} pages in direct-core.asm (TLB flushes take them all?)"
        exit 1
      fi
      ;;
    esac
  done
  for rom in sysxdfp sysfcmov80 sysshuf sysft0 sysmmx sysmmxscalar sysfsw \
             sysfpload sysapd syssb sysec sysei sysahf; do
    for boost in enabled disabled; do
      xd_compare "$rom" "$boost" disabled
    done
  done
  ;;
esac

# Bitwise SHUFPS cases, including the native lane-broadcast lowering.
for boost in enabled disabled; do
  t "SSE shuffle/broadcast, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysshuf")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 >"$work/sse-shuffle-$boost.txt"
  if ! grep -q "peek_0x300000=0x4b4f4853" "$work/sse-shuffle-$boost.txt"; then
    cat "$work/sse-shuffle-$boost.txt"
    echo "FAIL: SSE shuffle ($boost)"; exit 1
  fi
done

# Instruction-local x87 scratch must still reach helpers within its instruction.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "x87 scratch, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysft0")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/x87-scratch-$hard-$boost.txt" || {
        cat "$work/x87-scratch-$hard-$boost.txt"; exit 1;
      }
    for want in "peek_0x300000=0x4b4f5058" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/x87-scratch-$hard-$boost.txt" || {
        cat "$work/x87-scratch-$hard-$boost.txt"
        echo "FAIL: x87 scratch ($hard/$boost)"; exit 1;
      }
    done
  done
done

# Boot-time GPIO decode must not depend on PM BAR enable or relocation.
t "fixed LPC GPIO" $h "$(path "$core")" "$(path "$work/sysgpio")" $vp \
  --frames 60 --strict --peek 0x300000 --peek 0x300004 >"$work/gpio-fixed.txt" || {
    cat "$work/gpio-fixed.txt"; exit 1;
  }
for want in "peek_0x300000=0x4b4f5047" "peek_0x300004=0x00000000"; do
  grep -q "^$want$" "$work/gpio-fixed.txt" || {
    cat "$work/gpio-fixed.txt"; echo "FAIL: fixed LPC GPIO"; exit 1;
  }
done

# Arithmetic PF consumers must preserve the rest of the lazy flag state.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "arithmetic parity, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysap")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/arithmetic-parity-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f5041" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/arithmetic-parity-$hard-$boost.txt" || {
        cat "$work/arithmetic-parity-$hard-$boost.txt"
        echo "FAIL: arithmetic parity ($hard/$boost)"; exit 1;
      }
    done
  done
done

# SAHF overflow and shared classes.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "SAHF overflow and shared classes, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysahf")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/sahf-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f4853" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/sahf-$hard-$boost.txt" || {
        cat "$work/sahf-$hard-$boost.txt"
        echo "FAIL: SAHF overflow and shared classes ($hard/$boost)"; exit 1;
      }
    done
  done
done

# entry relational predicates.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "entry relational predicates, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysec")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 180 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/entry-compare-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f4345" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/entry-compare-$hard-$boost.txt" || {
        cat "$work/entry-compare-$hard-$boost.txt"
        echo "FAIL: entry relational predicates ($hard/$boost)"; exit 1;
      }
    done
  done
done

# A dynamic flag update invalidates a previously specialized entry class.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "dynamic entry invalidation, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysei")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/entry-invalidate-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f4945" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/entry-invalidate-$hard-$boost.txt" || {
        cat "$work/entry-invalidate-$hard-$boost.txt"
        echo "FAIL: dynamic entry invalidation ($hard/$boost)"; exit 1;
      }
    done
  done
done

# Direct3D's delay loop (rom/delay-loop.asm), which CPU Boost runs many
# iterations of at once: the registers and flags it leaves, and with CPU
# Boost on the same RAM as with it off - the ROM stores the time each loop
# took, so an iteration skipped without its instructions being counted
# shows.
for boost in enabled disabled; do
  t "the delay loop, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysdl")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 --peek 0x30005c >"$work/delay-loop-$boost.txt"
  grep -q "^peek_0x300000=0x4b4f4c44$" "$work/delay-loop-$boost.txt" || {
    cat "$work/delay-loop-$boost.txt"; echo "FAIL: delay-loop.asm, CPU Boost $boost"; exit 1; }
  grep -E '^(ram_size|peek_)' "$work/delay-loop-$boost.txt" >"$work/delay-loop-$boost.cmp"
done
if ! cmp -s "$work/delay-loop-enabled.cmp" "$work/delay-loop-disabled.cmp"; then
  diff "$work/delay-loop-enabled.cmp" "$work/delay-loop-disabled.cmp" || true
  echo "FAIL: the delay loop takes another time, or leaves other RAM, with CPU Boost on"
  exit 1
fi

# Zero-immediate ADD: widths/input flags, ADC carry and exception controls.
for boost in enabled disabled; do
  t "zero-immediate ADD, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysaddzero")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 --peek 0x300008 --peek 0x30000c --peek 0x300018 >"$work/add-zero-$boost.txt"
  for want in "peek_0x300000=0x53535542" "peek_0x300004=0x00000000" "peek_0x300008=0x00000800" "peek_0x30000c=0x00000001" "peek_0x300018=0x00000002"; do
    grep -q "^$want$" "$work/add-zero-$boost.txt" || { cat "$work/add-zero-$boost.txt"; exit 1; }
  done
done

# Zero-immediate SUB/CMP: all widths, input flags, SBB and exception controls.
for boost in enabled disabled; do
  t "zero-immediate SUB/CMP, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/syssubzero")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 --peek 0x300008 --peek 0x30000c --peek 0x300018 >"$work/sub-zero-$boost.txt"
  for want in "peek_0x300000=0x53535542" "peek_0x300004=0x00000000" "peek_0x300008=0x00000800" "peek_0x30000c=0x00000001" "peek_0x300018=0x00000002"; do
    grep -q "^$want$" "$work/sub-zero-$boost.txt" || { cat "$work/sub-zero-$boost.txt"; exit 1; }
  done
done

# Identical-register SUB/CMP: flags, partial writes and exceptions.
for boost in enabled disabled; do
  t "self SUB/CMP, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysselfsub")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 --peek 0x300008 --peek 0x30000c --peek 0x300018 >"$work/self-sub-$boost.txt"
  for want in "peek_0x300000=0x53535542" "peek_0x300004=0x00000000" "peek_0x300008=0x00000800" "peek_0x30000c=0x00000001" "peek_0x300018=0x00000002"; do
    grep -q "^$want$" "$work/self-sub-$boost.txt" || { cat "$work/self-sub-$boost.txt"; exit 1; }
  done
done

# Unsupported Xbox crypto instructions: #UD before operand access, fetch #PF.
for boost in enabled disabled; do
  t "unsupported crypto, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/syscrypto")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 --peek 0x300008 --peek 0x30000c >"$work/crypto-ud-$boost.txt"
  for want in "peek_0x300000=0x43525950" "peek_0x300004=0x00000000" "peek_0x300008=0x00000049" "peek_0x30000c=0x00000005"; do
    grep -q "^$want$" "$work/crypto-ud-$boost.txt" || { cat "$work/crypto-ud-$boost.txt"; exit 1; }
  done
done

# Byte borrow must survive carry-sensitive entries and dirty upper bits.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "byte subtraction carry, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/syssb")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/sub-byte-carry-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f4253" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/sub-byte-carry-$hard-$boost.txt" || {
        cat "$work/sub-byte-carry-$hard-$boost.txt"
        echo "FAIL: byte subtraction carry ($hard/$boost)"; exit 1;
      }
    done
  done
done

# MMX entry/EMMS preserve payloads, TOP, control and EFLAGS across tag changes.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "MMX tags, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysmmx")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/mmx-tags-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f4d4d" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/mmx-tags-$hard-$boost.txt" || {
        cat "$work/mmx-tags-$hard-$boost.txt"
        echo "FAIL: MMX tags ($hard/$boost)"; exit 1;
      }
    done
  done
done

# Inline MMX arithmetic must preserve helper values and architectural flags.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "MMX scalar arithmetic, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysmmxscalar")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/mmx-scalar-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f534d" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/mmx-scalar-$hard-$boost.txt" || {
        cat "$work/mmx-scalar-$hard-$boost.txt"
        echo "FAIL: MMX scalar arithmetic ($hard/$boost)"; exit 1;
      }
    done
  done
done

# FCMOV preserves raw 80-bit images and every condition/flag bit, with Hard
# FPU on as with it off (it moved the register as a double: 53 bits of 64).
for hard in enabled disabled; do
for boost in enabled disabled; do
  t "FCMOV 80-bit images, Hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysfcmov80")" \
    $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 >"$work/fcmov80-$hard-$boost.txt"
  for want in "peek_0x300000=0x4b4f4346" "peek_0x300004=0x00000000"; do
    grep -q "^$want$" "$work/fcmov80-$hard-$boost.txt" || {
      cat "$work/fcmov80-$hard-$boost.txt"
      echo "FAIL: FCMOV 80-bit images (Hard FPU $hard, CPU Boost $boost)"; exit 1;
    }
  done
done
done

# Loads/moves preserve precision while arithmetic observes PC and RC.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "x87 load precision, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysfpload")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/x87-load-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f4c50" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/x87-load-$hard-$boost.txt" || {
        cat "$work/x87-load-$hard-$boost.txt"
        echo "FAIL: x87 load precision ($hard/$boost)"; exit 1;
      }
    done
  done
done

# Status/control getters preserve TOP, register widths and the live x87 stack.
for hard in enabled disabled; do
  for boost in enabled disabled; do
    t "x87 status/control, hard FPU $hard, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/sysfsw")" \
      $vp --opt "xemu_hard_fpu=$hard" --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
      --peek 0x300000 --peek 0x300004 >"$work/x87-status-$hard-$boost.txt"
    for want in "peek_0x300000=0x4b4f5753" "peek_0x300004=0x00000000"; do
      grep -q "^$want$" "$work/x87-status-$hard-$boost.txt" || {
        cat "$work/x87-status-$hard-$boost.txt"
        echo "FAIL: x87 status/control ($hard/$boost)"; exit 1;
      }
    done
  done
done

# Parity-only consumers retain every other flag through shared branch targets.
for boost in enabled disabled; do
  t "logical parity, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/syspf")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 60 --strict \
    --peek 0x300000 --peek 0x300004 >"$work/logic-parity-$boost.txt"
  for want in "peek_0x300000=0x4b4f4650" "peek_0x300004=0x00000000"; do
    grep -q "^$want$" "$work/logic-parity-$boost.txt" || {
      cat "$work/logic-parity-$boost.txt"
      echo "FAIL: logical parity ($boost)"; exit 1;
    }
  done
done

# Active register-only work crossing STI/CLI exits must not be parked.
for boost in enabled disabled; do
  t "active STI/CLI work, CPU Boost $boost" $h "$(path "$core")" "$(path "$work/syswork")" \
    $vp --opt "xemu_cpu_boost=$boost" --frames 20 --strict \
    --peek 0x300000 --peek 0x300004 >"$work/exitwork-$boost.txt"
  for want in "peek_0x300000=0x574f524b" "peek_0x300004=0x00010000"; do
    if ! grep -q "$want" "$work/exitwork-$boost.txt"; then
      cat "$work/exitwork-$boost.txt"
      echo "FAIL: active STI/CLI work ($boost): expected $want"; exit 1
    fi
  done
done

# The guest idles: unpaced, the frontend's fast-forward. One frame's worth
# of audio and a video call per run, the tone unbroken, far faster than
# real time.
t "idle guest, unpaced" $h "$(path "$core")" "$(path "$work/sys")" $vp --frames 3000 --strict \
  --min-speed 4 --wav "$(path "$work/idle.wav")"
"$work/bin/sinecheck" "$work/idle.wav" --frames 2402400

# The guest's CPU never rests: still exactly a frame's worth a run.
t "busy guest, unpaced" $h "$(path "$core")" "$(path "$work/sysb")" $vp --frames 600 --strict \
  --wav "$(path "$work/busy.wav")"
"$work/bin/sinecheck" "$work/busy.wav" --frames 480480

# An arbitrary RAM poll does not establish idleness. It must keep correct
# audio cadence while executing normally; no host-speed requirement applies.
t "unproven RAM poll, unpaced" $h "$(path "$core")" "$(path "$work/syss")" $vp --frames 300 --strict \
  --wav "$(path "$work/spin.wav")"
"$work/bin/sinecheck" "$work/spin.wav" --frames 240240

# The accepted live RAM-counter proof must skip its genuine wait. Retain
# the existing 4x threshold, alongside the separate always-busy work test.
t "proven RAM wait, unpaced" $h "$(path "$core")" "$(path "$work/syswait")" $vp --frames 3000 --strict \
  --min-speed 4 --wav "$(path "$work/wait.wav")"
"$work/bin/sinecheck" "$work/wait.wav" --frames 2402400

# The same idle guest on a Vulkan context, as RetroArch's vulkan driver
# gives one (the device made by the core's negotiation interface, the frame
# an image handed over, read back under the queue lock): a frame's worth
# of audio and a video call a run, the machine stopped cleanly after. Once
# through version 2 of the negotiation interface, once as a frontend that
# knows only version 1.
for v in "" -v1; do
echo "== idle guest, Vulkan context$v"
set +e
timeout 300 $h "$(path "$core")" "$(path "$work/sys")" $vp --vulkan$v \
  --opt xemu_renderer=vulkan --frames 300 --strict --hash-video
r=$?
set -e
case $r in
0) ;;
3) echo "no Vulkan device: skipped"; novk=1 ;;
*) echo "FAIL: the Vulkan run exited $r"; exit 1 ;;
esac
done
# Direct geometry comparison works with the bundled loader on Windows too.
if [ -z "$novk" ]; then
    python3 "$here/test-spv-geom.py" "$here/../.." "$cc" --gpu
    python3 "$here/test-spv-clear.py" "$here/../.." "$cc" --gpu
    python3 "$here/test-spv-depth.py" "$here/../.." "$cc" --gpu
    python3 "$here/test-spv-swizzle.py" "$here/../.." "$cc" --gpu
    python3 "$here/test-vk-crosshair.py" "$here/../.." "$cc"
fi
# Production Vulkan copies on that device, under the validation layer
case $core in
*.so)
    if [ -z "$novk" ]; then
        python3 "$here/test-signed-g8b8.py" "$here/../.." "$core" "$h" "$work/signed-g8b8"
        python3 "$here/test-vulkan-cube-crop.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-linear-span.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-depth-clear.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-masked-clear.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-vertex-formats.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-query-scope.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-rgb-snorm.py" "$here/../.." "$cc"
        python3 "$here/test-packed-overlay-vulkan.py" "$here/../.." "$cc"
        python3 "$here/test-volume-block-copies.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-volume-blocks.py" "$here/../.." "$cc"
        python3 "$here/test-vulkan-s3tc-decode.py" "$here/../.." "$cc"
    fi
    ;;
esac

# The display (rom/gpu.c): the NV2A programmed from bare metal, a surface
# cleared red and shown, then left alone - another surface drawn and a
# flip counted every frame - and at frame 30 written green by the CPU, and
# from frame 50 triangles drawn and cleared elsewhere. The picture is red
# at frames 10 and 25 and green at 45 and 85, on both renderers. At frame
# 20 the CPU reads the surface's first and last pixels: the renderer
# downloads it to RAM for that, and both are red (0xffff0000). From frame
# 100 the guest waits on the GPU, a semaphore after a run of no-ops, up to
# 4 times a frame. Host GPU wait duration must not change this count.
# test-gpu-wait-deadline.py covers host-independent guest-clock ownership.
# A guest waiting on the GPU had its time skip on to its next deadline while the GPU worked,
# and managed 1 (Ninja Gaiden Black in slow motion). The ROM waits for each
# vblank polling the GPU's interrupt register: a wait, so the OpenGL run
# goes at least 0.2x real time (it went 0.03x when each poll was a device
# access, rewinding its block). Each turn of that poll also stores the value
# to the stack, as compiled game code does; taken for activity, that ran
# the ROM at 0.08x.
# At frame 60 a swizzled 32x16 surface is cleared red on its left half and
# blue on its right, its pitch set to half a row, and at 61 the CPU checks
# every texel where the NV2A puts it: hardware ignores a swizzled surface's
# pitch (nxdk_pgraph_tests surface_pitch). Taken as the row, it folded the
# rows onto each other in the read-back (0x300024: wrong texels, 0). At 62
# the depth and stencil are cleared, and at 63 the CPU reads their first
# and last words back: the clear value, 0x12345678. At 70 the CPU writes
# the depth buffer and at 71 only the stencil is cleared: at 72 the CPU
# reads the CPU's depth with the new stencil, 0xaabbcc55 (0x300034; on
# Vulkan through the unpack and pack shaders). A second swizzled surface,
# drawn at frame 5 and left alone, is evicted at 60 frames while dirty and
# read back without waiting (OpenGL: a PBO the binding parks with); at 75
# the CPU checks all its texels, which takes that read-back (0x300038: 0).
# At 64 the depth and stencil are cleared with their write masks off: the
# NV2A clears regardless (nxdk_pgraph_tests Clear on hardware), so the CPU
# reads the clear value at 65 (0x30003c: 0x33333344, not the old value).
# On Vulkan the front buffer was dropped as an old surface and a CPU write
# to it was not a new picture: the display stopped after the first frame
# (Jet Set Radio Future black after the Xbox logo).
# From frame 105 surface D is shown, each frame a black clear, a triangle
# (black), a clear of a corner's red, green and blue (drawn by the clear's
# own pipeline) and the same triangle: its centre stays black at 115. On
# Vulkan the second triangle reused the clear's pipeline and painted the
# triangle in the clear colour (white on lavapipe; Jet Set Radio Future
# crashed on it).
gpu_check() {
    for want in "pixel_10=0xff0000" "pixel_25=0xff0000" "pixel_45=0x00ff00" \
                "pixel_85=0x00ff00" "peek_0x300014=0xffff0000" \
                "peek_0x300018=0xffff0000" "peek_0x30001c=0x00000004" \
                "peek_0x300024=0x00000000" "peek_0x30002c=0x12345678" \
                "peek_0x300030=0x12345678" "peek_0x300034=0xaabbcc55" \
                "peek_0x300038=0x00000000" "peek_0x30003c=0x33333344" \
                "pixel_115=0x000000" "peek_0x300040=0x0000007f" \
                "pixel_130_4_20=0x0000ff" "pixel_130_320_100=0xff0000" \
                "pixel_130_320_350=0x00ff00" "pixel_130_4_100=0x0000ff" \
                "pixel_145_4_20=0xffff00" "pixel_165_320_120=0x00ffff" \
                "pixel_180=0x00ff00" "pixel_240_320_120=0x00ffff" "pixel_270_320_100=0xff0000" "pixel_270_4_20=0x0000ff" "pixel_300_320_100=0xff0000" "pixel_300_4_20=0x0000ff" "pixel_325_320_100=0xff0000" "pixel_345_320_100=0xff0000" "pixel_375_320_120=0x00ffff" "pixel_390_320_316=0x00ff00" "pixel_420_320_324=0xff0000" "pixel_436_320_120=0x800080" "pixel_460_320_120=0xff0000" "pixel_460_4_20=0x800080" "pixel_150_4_20=0xffffff" "pixel_150_639_479=0x00ffff"; do
        # $3 nostencil: a renderer whose stencil stays on the GPU
        case "${3:-}:$want" in
        nostencil:peek_0x30002c=*|nostencil:peek_0x300030=*|nostencil:peek_0x300034=*|nostencil:peek_0x30003c=*)
            want="${want%??}00" ;;
        esac
        grep -E "^$want$" "$1" >/dev/null || {
            echo "FAIL: $2: $want expected, $(grep "^${want%%=*}=" "$1")"; exit 1; }
    done
}
# The video overlay (PVIDEO), the same on every renderer. From frame 465 a
# white one over a red tile and the CPU's purple: keyed, unkeyed, its picture
# rewritten with no register written, its input resized, stopped. From 5300
# one white in its top left quarter at twice its size, at (68, 300) from the
# picture's top left: keyed over a red square, unkeyed, and gone from a
# picture nothing draws to once stopped.
# Then flat shading: at 5400 a quad of three red vertices and a green last
# one, green in both its halves (a quad has its last vertex's colour); at
# 5420 a triangle with a green last vertex, green; at 5440 the same with
# the first vertex provoking, its red. The Direct3D 11 and 12 renderers
# drew no quad at all: their translators refused the geometry stage's out
# parameters. $noflat: Wine's Direct3D 9 shades shader model 3 colours
# smooth whatever the shade mode, so the colours are not checked there
# (all); vkd3d has no primitive with adjacency, which a quad is drawn as
# on Direct3D 12 (quad).
# Then vertex programs: a red triangle through one that passes its colour
# on at 5500, and at 5520 through one not met before that swaps red and
# green.
# The frames are the ROM's own count of its vertical blanks (0x30000c):
# on a slow host (lavapipe on two cores) the guest waits on the GPU past a
# vertical blank now and then and is up to twenty frames behind the
# frontend's by frame 5300, which showed the picture of an earlier frame
# at 5305 in one run of five.
overlay_check() {
    ov_what=$1; shift
    echo "== the video overlay and flat shading, $ov_what"
    timeout 900 $h "$(path "$core")" "$(path "$work/sysg")" $gpu "$@" \
      --guest-frames 0x30000c --frames 5880 --strict \
      --pixel 5410:200:150 --pixel 5410:440:350 --pixel 5430:320:200 \
      --pixel 5450:320:200 --pixel 5505:320:250 --pixel 5525:320:250 \
      --pixel 5525:20:20 --pixel 5615:320:250 --pixel 5700:320:250 \
      --pixel 470:32:120 --pixel 470:10:120 --pixel 480:10:120 \
      --pixel 484:10:120 --pixel 505:10:120 --pixel 5305:90:310 \
      --pixel 5305:120:310 --pixel 5305:72:310 --pixel 5305:90:340 \
      --pixel 5305:90:290 --pixel 5305:60:310 --pixel 5305:72:350 \
      --pixel 5305:90:150 --pixel 5315:72:310 --pixel 5315:72:350 \
      --pixel 5315:140:310 --pixel 5315:60:310 --pixel 5315:90:150 \
      --pixel 5325:72:310 --pixel 5325:90:310 \
      --pixel 5810:320:250 --pixel 5810:20:20 --pixel 5830:320:250 \
      --pixel 5850:320:250 --pixel 5870:320:250 \
      >"$work/gpu_overlay.txt" 2>&1 || {
        tail -5 "$work/gpu_overlay.txt"; echo "FAIL: $ov_what overlay run"; exit 1; }
    for want in \
      "pixel_470_32_120=0xffffff" "pixel_470_10_120=0x800080" \
      "pixel_480_10_120=0x000000" "pixel_484_10_120=0xffffff" \
      "pixel_505_10_120=0x800080" "pixel_5305_90_310=0xffffff" \
      "pixel_5305_120_310=0x000000" "pixel_5305_72_310=0x0000ff" \
      "pixel_5305_90_340=0x000000" "pixel_5305_90_290=0xff0000" \
      "pixel_5305_60_310=0x0000ff" "pixel_5305_72_350=0x0000ff" \
      "pixel_5305_90_150=0x0000ff" "pixel_5315_72_310=0xffffff" \
      "pixel_5315_72_350=0x000000" "pixel_5315_140_310=0xff0000" \
      "pixel_5315_60_310=0x0000ff" "pixel_5315_90_150=0x0000ff" \
      "pixel_5325_72_310=0x0000ff" "pixel_5325_90_310=0xff0000"; do
        grep -q "^$want$" "$work/gpu_overlay.txt" || {
            echo "FAIL: $ov_what overlay: $want expected, $(grep "^${want%%=*}=" "$work/gpu_overlay.txt")"; exit 1; }
    done
    for want in \
      "pixel_5505_320_250=0xff0000" "pixel_5525_320_250=0x00ff00" \
      "pixel_5525_20_20=0x0000ff"; do
        grep -q "^$want$" "$work/gpu_overlay.txt" || {
            echo "FAIL: $ov_what vertex programs: $want expected, $(grep "^${want%%=*}=" "$work/gpu_overlay.txt")"; exit 1; }
    done
    # A surface cleared while bound linear and drawn to while bound swizzled
    # (frames 5560 to 5599) keeps its picture: the CPU reads the last
    # clear's colour beside the triangle at 5600. On Direct3D it
    # stays on the GPU meanwhile: each trip to RAM there was a wait for
    # the GPU, some 1500 of them in Dead or Alive 3's first five thousand
    # frames, where the depth buffer of a cube map's faces is bound so.
    grep -q "^pixel_5615_320_250=0x00ff00$" "$work/gpu_overlay.txt" || {
        echo "FAIL: $ov_what: a surface bound swizzled and not by turns lost its picture: $(grep "^pixel_5615_320_250=" "$work/gpu_overlay.txt")"; exit 1; }
    # The red triangle every frame over 24 others whose constants change
    # (frames 5640 to 5759).
    grep -q "^pixel_5700_320_250=0xff0000$" "$work/gpu_overlay.txt" || {
        echo "FAIL: $ov_what: the triangle drawn every frame: $(grep "^pixel_5700_320_250=" "$work/gpu_overlay.txt")"; exit 1; }
    # The signed blend equations and the colour space conversion (frames
    # 5800 to 5879): the colour's bytes are signed ones added to or taken
    # from the surface's whatever the factors (Dead or Alive 2 Ultimate's
    # palace floor), and Y, Cb and Cr come out RGB (WWF Raw's videos).
    for want in \
      "pixel_5810_320_250=0x7860ff" "pixel_5810_20_20=0x6480c0" \
      "pixel_5830_320_250=0x50a05c" "pixel_5850_320_250=0xa3794a" \
      "pixel_5870_320_250=0xa3794a"; do
        grep -q "^$want$" "$work/gpu_overlay.txt" || {
            echo "FAIL: $ov_what signed blend and YUV: $want expected, $(grep "^${want%%=*}=" "$work/gpu_overlay.txt")"; exit 1; }
    done
    case "$ov_what" in
    Direct3D*|Metal)
        n=$(sed -n 's/.*: \([0-9]*\) surfaces read back to RAM as another took their place.*/\1/p' "$work/gpu_overlay.txt" | tail -1)
        [ -n "$n" ] && [ "$n" -lt 20 ] || {
            echo "FAIL: $ov_what: ${n:-no count of} surfaces read back to RAM as another took their place, fewer than 20 expected"; exit 1; }
        ;;
    esac
    [ "${noflat:-}" = all ] && return 0
    for want in \
      "pixel_5410_200_150=0x00ff00" "pixel_5410_440_350=0x00ff00" \
      "pixel_5430_320_200=0x00ff00" "pixel_5450_320_200=0xff0000"; do
        case "${noflat:-}:$want" in quad:pixel_5410_*) continue ;; esac
        grep -q "^$want$" "$work/gpu_overlay.txt" || {
            echo "FAIL: $ov_what flat shading: $want expected, $(grep "^${want%%=*}=" "$work/gpu_overlay.txt")"; exit 1; }
    done
}
echo "== the display, OpenGL"
# Every oracle below addresses guest work by a fixed frontend frame.
# Host GPU wait time must not move that work into a different frame.
gpu="$vp"
timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu --frames 485 --strict \
  --min-speed 0.2 --pixel 10 --pixel 25 --pixel 45 --pixel 85 --pixel 115 --pixel 130:4:20 --pixel 130:320:100 --pixel 130:320:350 \
  --pixel 130:4:100 --pixel 145:4:20 --pixel 165:320:120 --pixel 180 \
  --pixel 240:320:120 --pixel 270:320:100 --pixel 270:4:20 --pixel 300:320:100 --pixel 300:4:20 --pixel 325:320:100 --pixel 345:320:100 --pixel 375:320:120 --pixel 390:320:316 --pixel 420:320:324 --pixel 436:320:120 --pixel 460:320:120 --pixel 460:4:20 --pixel 470:32:120 --pixel 470:10:120 --pixel 480:10:120 --pixel 484:10:120 --pixel 150:4:20 --pixel 150:639:479 --peek 0x300040 --peek 0x300014 --peek 0x300018 \
  --peek 0x30001c --peek 0x300024 --peek 0x300028 --peek 0x30002c \
  --peek 0x300030 --peek 0x300034 --peek 0x300038 --peek 0x30003c \
  >"$work/gpu_gl.txt"
grep -E "pixel_|peek_" "$work/gpu_gl.txt"
gpu_check "$work/gpu_gl.txt" "OpenGL"
overlay_check "OpenGL"
echo "== the display, Vulkan"
set +e
timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu --vulkan \
  --opt xemu_renderer=vulkan --frames 485 --strict \
  --pixel 10 --pixel 25 --pixel 45 --pixel 85 --pixel 115 --pixel 130:4:20 --pixel 130:320:100 --pixel 130:320:350 \
  --pixel 130:4:100 --pixel 145:4:20 --pixel 165:320:120 --pixel 180 \
  --pixel 240:320:120 --pixel 270:320:100 --pixel 270:4:20 --pixel 300:320:100 --pixel 300:4:20 --pixel 325:320:100 --pixel 345:320:100 --pixel 375:320:120 --pixel 390:320:316 --pixel 420:320:324 --pixel 436:320:120 --pixel 460:320:120 --pixel 460:4:20 --pixel 470:32:120 --pixel 470:10:120 --pixel 480:10:120 --pixel 484:10:120 --pixel 150:4:20 --pixel 150:639:479 --peek 0x300040 --peek 0x300014 --peek 0x300018 \
  --peek 0x30001c --peek 0x300024 --peek 0x300028 --peek 0x30002c \
  --peek 0x300030 --peek 0x300034 --peek 0x300038 --peek 0x30003c \
  >"$work/gpu_vk.txt"
r=$?
set -e
case $r in
0) grep -E "pixel_|peek_" "$work/gpu_vk.txt"; gpu_check "$work/gpu_vk.txt" "Vulkan"
   for want in "pixel_470_32_120=0xffffff" "pixel_470_10_120=0x800080" \
               "pixel_480_10_120=0x000000" "pixel_484_10_120=0xffffff"; do
     grep -q "^$want$" "$work/gpu_vk.txt" || { echo "FAIL: Vulkan overlay: $want"; exit 1; }
   done
   overlay_check "Vulkan" --vulkan --opt xemu_renderer=vulkan
   # For the frontend's temporal upscaler: a triangle a constant of the
   # vertex stage moves two pixels to the right a frame has the way back
   # from there, -2 (what the upscalers take, libretro.h), and what is
   # cleared none, from 5150 with shaders the worker built; from 5210 it is
   # drawn depth tested over a cleared depth buffer, and the depth handed
   # over is nearer in it than around it (before, drawn without a depth
   # buffer, the far plane's everywhere); from 5250 two still squares are
   # blended over it: where one is nearly opaque there is no motion, as for
   # a HUD, and under the faint one the triangle's stays
   vk_up="--vulkan --opt xemu_renderer=vulkan --opt xemu_memory=64"
   vk_want() {
     vk_log=$1; vk_what=$2; shift 2
     for want in "$@"; do
       grep -q "^$want$" "$vk_log" || {
         echo "FAIL: Vulkan $vk_what: $want expected, $(grep "^${want%%=*}=" "$vk_log")"; exit 1; }
     done
   }
   echo "== motion vectors and depth for a temporal upscaler, Vulkan"
   timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $vk_up \
     --upscaler --guest-frames 0x30000c --frames 5270 --strict \
     --pixel 5130:400:250 --pixel 5130:10:10 --mv 5130:400:250 \
     --mv 5130:10:10 --mv 5153:440:250 --mv 5185:480:250 \
     --mv 5240:400:250 --mv 5240:10:10 --pixel 5240:400:250 \
     --mv 5262:400:250 --mv 5262:460:250 \
     >"$work/gpu_vk_mv.txt"
   vk_want "$work/gpu_vk_mv.txt" "motion vectors" \
     "pixel_5130_400_250=0x00ff00" "pixel_5130_10_10=0x0000ff" \
     "mv_5130_400_250=-2.0,0.0" "mv_5130_10_10=0.0,0.0" \
     "mv_5153_440_250=-2.0,0.0" "mv_5185_480_250=-2.0,0.0" \
     "depth_5130_400_250=far" "pixel_5240_400_250=0x00ff00" \
     "mv_5240_400_250=-2.0,0.0" "depth_5240_400_250=nearer" \
     "mv_5240_10_10=0.0,0.0" "depth_5240_10_10=far" \
     "mv_5262_400_250=0.0,0.0" "mv_5262_460_250=-2.0,0.0"
   # ...at the whole scale nearest the render size an upscaler asks for,
   # twice the Xbox's for one and a half times: the frame is that size, the
   # vectors in its pixels, and what the earlier scenarios read back from
   # surfaces is the same (the guest's frames: on one busy core it is fifty
   # behind the frontend's here, and the scene ten old)
   echo "== the upscaler's render size, Vulkan"
   timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $vk_up \
     --upscaler-size 960x720 --guest-frames 0x30000c --frames 5160 --strict \
     --pixel 5130:800:500 --pixel 5130:20:20 --mv 5130:800:500 \
     --mv 5130:20:20 --peek 0x300014 --peek 0x300018 --peek 0x300044 \
     --peek 0x3000a0 >"$work/gpu_vk_size.txt"
   grep -q "last=1280x960" "$work/gpu_vk_size.txt" || {
     echo "FAIL: Vulkan frames are not at the scale nearest the size the upscaler asked for"; exit 1; }
   vk_want "$work/gpu_vk_size.txt" "render size" \
     "pixel_5130_800_500=0x00ff00" "pixel_5130_20_20=0x0000ff" \
     "mv_5130_800_500=-4.0,0.0" "mv_5130_20_20=0.0,0.0" \
     "peek_0x300014=0xff0000ff" "peek_0x300018=0xffff0000" \
     "peek_0x300044=0xff0000ff" "peek_0x3000a0=0xff0000ff"
   # ...and turned on and then off while the content runs: the renderer
   # starts over each time, the first frame it hands over says that
   # nothing before it applies, and the picture stays. The frames around 5150
   # are the ones in which the triangle's state goes from its sibling's
   # shaders to its own: its motion is matched through that.
   echo "== the upscaler turned on and off, Vulkan"
   timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $vk_up \
     --upscaler-from 5120 --upscaler-until 5170 \
     --guest-frames 0x30000c --frames 5195 --strict \
     --pixel 5110:300:250 --pixel 5185:480:250 --pixel 5185:10:10 \
     --mv 5130:400:250 --mv 5151:440:250 --mv 5152:440:250 \
     --mv 5153:440:250 --mv 5175:480:250 >"$work/gpu_vk_toggle.txt"
   vk_want "$work/gpu_vk_toggle.txt" "upscaler on and off" \
     "pixel_5110_300_250=0x00ff00" "mv_5130_400_250=-2.0,0.0" \
     "mv_5151_440_250=-2.0,0.0" "mv_5152_440_250=-2.0,0.0" \
     "mv_5153_440_250=-2.0,0.0" "mv_5175_480_250=none" \
     "upscaler_resets=1" "pixel_5185_480_250=0x00ff00" \
     "pixel_5185_10_10=0x0000ff"
   echo "== GPU byte reinterpretation, Vulkan"
   timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu --vulkan \
     --opt xemu_renderer=vulkan --frames 655 --strict \
     --pixel 510:32:120 --pixel 510:320:120 --pixel 530:100:210 \
     --pixel 550:32:210 --pixel 550:33:210 --pixel 570:32:210 --pixel 570:33:210 \
     --pixel 590:100:210 --pixel 610:100:210 --pixel 630:100:210 \
     --pixel 650:200:150 --pixel 650:100:151 --pixel 650:400:151 >"$work/gpu_bytes.txt"
   for want in "pixel_510_32_120=0x39a5c7" "pixel_510_320_120=0xda630b" \
               "pixel_530_100_210=0xa539a5" "pixel_550_32_210=0x393429" \
               "pixel_550_33_210=0x7b8200" "pixel_570_32_210=0x736b29" \
               "pixel_570_33_210=0xff0000" "pixel_590_100_210=0xc6ae39" \
               "pixel_610_100_210=0xa5c7a5" "pixel_630_100_210=0x5a5a5a" \
               "pixel_650_200_150=0xa539a5" "pixel_650_100_151=0xa539a5" \
               "pixel_650_400_151=0xff0000"; do
     grep -q "^$want$" "$work/gpu_bytes.txt" || { echo "FAIL: byte reinterpretation: $want"; exit 1; }
   done ;;
3) echo "no Vulkan device: skipped" ;;
*) echo "FAIL: the Vulkan run exited $r"; exit 1 ;;
esac

# The Windows core's Direct3D 11 renderer, on a device of the harness's as
# RetroArch's d3d11 driver gives one (Wine's will do; where it cannot open
# the renderer's shared textures the frames come through memory): the
# scenarios the other two renderers are held to, at the same frames. The
# Direct3D 12 renderer, the same front over another device, runs them too,
# and so does the Direct3D 9 one.
d11_want() {
    d11_log=$1; d11_what=$2; shift 2
    for want in "$@"; do
        case "${nost:-}:$want" in
        nostencil:peek_0x30002c=*|nostencil:peek_0x300034=*)
            want="${want%??}00" ;;
        esac
        grep -q "^$want$" "$d11_log" || {
            echo "FAIL: $dname $d11_what: $want expected, $(grep "^${want%%=*}=" "$d11_log")"; exit 1; }
    done
}
# Neither a shader nor a pipeline state is made on Direct3D 12's draw thread
d12_none_at_a_draw() { # <log>
  grep -Eq "shader seed: .*, 0 built at a draw" "$1" &&
    grep -q "pipeline states: 0 made at a draw" "$1" || {
    echo "FAIL: Direct3D 12 compiled at a draw: $(grep -E 'shader seed: |made at a draw' "$1")"; exit 1; }
}
d3d_run() {
  dn=$1; dapi=d3d$dn; dname="Direct3D $dn"
  [ "$dn" = metal ] && { dapi=metal; dname=Metal; }
  d11="--$dapi --opt xemu_renderer=$dapi"
  # The game goes on while draws wait for a pipeline state; the harness's
  # frames take no time, so those checked by number have it wait
  export XEMU_D3D12_HOLD_GUEST=1
  echo "== the display, $dname"
  set +e
  timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
    --frames 485 --strict \
    --pixel 10 --pixel 25 --pixel 45 --pixel 85 --pixel 115 --pixel 130:4:20 --pixel 130:320:100 --pixel 130:320:350 \
    --pixel 130:4:100 --pixel 145:4:20 --pixel 165:320:120 --pixel 180 \
    --pixel 240:320:120 --pixel 270:320:100 --pixel 270:4:20 --pixel 300:320:100 --pixel 300:4:20 --pixel 325:320:100 --pixel 345:320:100 --pixel 375:320:120 --pixel 390:320:316 --pixel 420:320:324 --pixel 436:320:120 --pixel 460:320:120 --pixel 460:4:20 --pixel 150:4:20 --pixel 150:639:479 --peek 0x300040 --peek 0x300014 --peek 0x300018 \
    --peek 0x30001c --peek 0x300024 --peek 0x300028 --peek 0x30002c \
    --peek 0x300030 --peek 0x300034 --peek 0x300038 --peek 0x30003c \
    >"$work/gpu_d${dn}.txt" 2>&1
  r=$?
  set -e
  case $r in
  0) grep -E "pixel_|peek_" "$work/gpu_d${dn}.txt"; nost=
     # Direct3D 9 reads a depth buffer's depth back, never its stencil
     [ "$dn" = 9 ] && nost=nostencil
     gpu_check "$work/gpu_d${dn}.txt" "$dname" $nost
     # Graphics API on Auto, its default: the renderer of the frontend's driver
     echo "== Graphics API Auto on a $dname frontend"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu --$dapi \
       --frames 60 --strict --pixel 25 >"$work/gpu_d${dn}_auto.txt" 2>&1
     grep -q "Using $dname HW rendering" "$work/gpu_d${dn}_auto.txt" || {
       echo "FAIL: Auto did not pick $dname on a $dname frontend"; exit 1; }
     d11_want "$work/gpu_d${dn}_auto.txt" "Auto" "pixel_25=0xff0000"
     echo "== the display at 2x, $dname"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --opt xemu_surface_scale=2 --frames 485 --strict \
       --pixel 130:8:40 --pixel 130:640:200 --pixel 130:640:700 \
       --pixel 165:640:240 --pixel 240:640:240 --pixel 270:640:200 --pixel 270:8:40 --pixel 300:640:200 --pixel 300:8:40 --pixel 325:640:200 --pixel 345:640:200 --pixel 375:640:240 --pixel 390:640:632 --pixel 420:640:648 --pixel 436:640:240 --pixel 460:640:240 --pixel 460:8:40 --pixel 150:8:40 --pixel 150:1278:958 --peek 0x300014 \
       --peek 0x300018 --peek 0x300024 --peek 0x30002c --peek 0x300034 \
       --peek 0x300038 >"$work/gpu_d${dn}_2x.txt"
     d11_want "$work/gpu_d${dn}_2x.txt" "at 2x" \
       "pixel_130_8_40=0x0000ff" "pixel_130_640_200=0xff0000" \
       "pixel_130_640_700=0x00ff00" "pixel_165_640_240=0x00ffff" \
       "pixel_240_640_240=0x00ffff" "pixel_270_640_200=0xff0000" "pixel_270_8_40=0x0000ff" "pixel_300_640_200=0xff0000" "pixel_300_8_40=0x0000ff" "pixel_325_640_200=0xff0000" "pixel_345_640_200=0xff0000" "pixel_375_640_240=0x00ffff" "pixel_390_640_632=0x00ff00" "pixel_420_640_648=0xff0000" "pixel_436_640_240=0x800080" "pixel_460_640_240=0xff0000" "pixel_460_8_40=0x800080" "pixel_150_8_40=0xffffff" "pixel_150_1278_958=0x00ffff" \
       "peek_0x300014=0xffff0000" "peek_0x300018=0xffff0000" \
       "peek_0x300024=0x00000000" "peek_0x30002c=0x12345678" \
       "peek_0x300034=0xaabbcc55" "peek_0x300038=0x00000000"
     # Surfaces as textures in matching and other byte layouts, palettes the
     # GPU drew, a source sampled after it was a target again
     for scale in 1 2; do
       echo "== texture views of surfaces at ${scale}x, $dname"
       timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
         --opt xemu_memory=64 --opt xemu_surface_scale=$scale --frames 1480 --strict \
         --pixel 690 --pixel 710 --pixel 730 --pixel 750 \
         --pixel 770 --pixel 790 --pixel 810 \
         --pixel 830 --pixel 850 --pixel 870 --pixel 890 --pixel 910 \
         --pixel 930 --pixel 950 --pixel 970 --pixel 990 --pixel 1005 --pixel 1030 --pixel 1050 --pixel 1070 \
         --pixel 1090 --pixel 1110 --pixel 1130 --pixel 1150 --pixel 1170 --pixel 1190 \
         --pixel 1210 --pixel 1230 --pixel 1250 --pixel 1270 --pixel 1290 --pixel 1310 --pixel 1330 --pixel 1350 --pixel 1370 --pixel 1410 --pixel 1430 --pixel 1470 \
         --peek 0x300008 --peek 0x300014 >"$work/gpu_d${dn}_alias.txt"
       d11_want "$work/gpu_d${dn}_alias.txt" "texture alias ${scale}x" \
         "pixel_690=0xff0000" "pixel_710=0x000000" \
         "pixel_730=0xffffff" "pixel_750=0xffffff" \
         "pixel_770=0x001cff" "pixel_790=0xffe300" \
         "pixel_810=0xffffff" "pixel_830=0xffffff" \
         "pixel_850=0x000000" "pixel_870=0x000000" \
         "pixel_890=0xffffff" "pixel_910=0x000000" \
         "pixel_930=0xff0000" "pixel_950=0x0000ff" \
         "pixel_970=0x0000ff" "pixel_990=0x0000ff" \
         "pixel_1005=0x0000ff" "pixel_1030=0x00ff00" \
         "pixel_1050=0xffffff" "pixel_1070=0xffffff" \
         "pixel_1090=0x000000" "pixel_1110=0xffffff" \
         "pixel_1130=0xff0000" "pixel_1150=0x00ff00" \
         "pixel_1170=0xffffff" "pixel_1190=0xffffff" \
         "pixel_1210=0x828282" "pixel_1230=0xff1b82" \
         "pixel_1250=0x828282" "pixel_1270=0xff1b82" \
         "pixel_1290=0xffffff" "pixel_1310=0x00ff00" "pixel_1330=0xffffff" \
         "pixel_1350=0x0000ff" "pixel_1370=0x0000ff" "pixel_1410=0x0000ff" \
         "pixel_1430=0x0000ff" "pixel_1470=0x0000ff" \
         "peek_0x300014=0xff0000ff" "peek_0x300008=0x00000000"
     done
     echo "== copied, cube and depth sources, $dname"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --opt xemu_memory=64 --opt xemu_surface_scale=2 --frames 2900 --strict \
       --pixel 1670 --pixel 1710 --pixel 1770 --peek 0x300044 \
       --pixel 1810 --pixel 1830 --pixel 1842 --pixel 1850 --pixel 1870 --pixel 1910 \
       --peek 0x300048 --peek 0x30004c --peek 0x300050 --peek 0x300054 --peek 0x300058 --peek 0x30005c \
       --pixel 1970 --pixel 2010 --pixel 2070 --pixel 2130 --pixel 2170 --pixel 2230 \
       --peek 0x300060 --peek 0x300064 \
       --pixel 2290 --pixel 2330 --pixel 2350 --pixel 2370 --pixel 2410 \
       --peek 0x300068 --peek 0x30006c \
       --pixel 2490 --pixel 2530 --pixel 2550 --pixel 2570 --pixel 2590 --pixel 2610 --pixel 2650 \
       --peek 0x300070 --peek 0x300074 --peek 0x300078 \
       --pixel 2730 --pixel 2742 --pixel 2750 --pixel 2770 --pixel 2790 --pixel 2830 \
       --peek 0x30007c --peek 0x300080 --peek 0x300084 \
       --peek 0x300088 --peek 0x30008c --peek 0x300090 --peek 0x300094 \
       >"$work/gpu_d${dn}_sources.txt"
     d11_want "$work/gpu_d${dn}_sources.txt" "sources" \
       "pixel_1670=0x001cff" "pixel_1710=0x001cff" "pixel_1770=0x001cff" \
       "peek_0x300044=0xff0000ff" \
       "pixel_1810=0xff0000" "pixel_1830=0x00ffff" "pixel_1842=0x0000ff" \
       "pixel_1850=0x00ffff" "pixel_1870=0xff0000" "pixel_1910=0xff0000" \
       "peek_0x300048=0xffff0000" "peek_0x30004c=0xff0000ff" \
       "peek_0x300050=0xff0000ff" "peek_0x300054=0xff0000ff" \
       "peek_0x300058=0xff0000ff" "peek_0x30005c=0xff0000ff" \
       "pixel_1970=0xffffff" "pixel_2010=0xffffff" "pixel_2070=0xffffff" \
       "pixel_2130=0xffffff" "pixel_2170=0xffffff" "pixel_2230=0xffffff" \
       "peek_0x300060=0x80008000" "peek_0x300064=0x80000000" \
       "pixel_2290=0xffffff" "pixel_2330=0x000000" "pixel_2350=0x000000" \
       "pixel_2370=0xffffff" "pixel_2410=0xffffff" \
       "peek_0x300068=0x80008000" "peek_0x30006c=0x00000000" \
       "pixel_2490=0xff0000" "pixel_2530=0x00ff00" "pixel_2550=0x00ff00" \
       "pixel_2570=0x0000ff" "pixel_2590=0xffff00" "pixel_2610=0x00ff00" \
       "pixel_2650=0x00ff00" "peek_0x300070=0xff00ff00" \
       "peek_0x300074=0xffffff00" "peek_0x300078=0xff0000ff" \
       "pixel_2730=0xff00ff" "pixel_2742=0x00ff00" "pixel_2750=0xffff00" \
       "pixel_2770=0x00ffff" "pixel_2790=0xffff00" "pixel_2830=0xffff00" \
       "peek_0x30007c=0xff00ffff" "peek_0x300080=0xffffff00" \
       "peek_0x300084=0xff0000ff" \
       "peek_0x300088=0x00000000" "peek_0x30008c=0xffff00ff" \
       "peek_0x300090=0xffff00ff" "peek_0x300094=0xff0000ff"
     echo "== partial clears, $dname"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 3080 --strict \
       --pixel 2990 --pixel 3070 --peek 0x300098 --peek 0x30009c --peek 0x3000a0 \
       --peek 0x3000a4 --peek 0x3000a8 --peek 0x3000ac >"$work/gpu_d${dn}_clear.txt"
     d11_want "$work/gpu_d${dn}_clear.txt" "partial clear" \
       "pixel_2990=0x0000ff" "pixel_3070=0x0000ff" \
       "peek_0x300098=0x00000000" "peek_0x30009c=0xffff00ff" \
       "peek_0x3000a0=0xff0000ff" "peek_0x3000a4=0x00000000" \
       "peek_0x3000a8=0xffff00ff" "peek_0x3000ac=0xff0000ff"
     # Palette indices in Morton order: read as rows the centre is red
     echo "== swizzled palettized texture, $dname"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --opt xemu_memory=64 --guest-frames 0x30000c --frames 4830 --strict --pixel 4820 \
       >"$work/gpu_d${dn}_p8.txt"
     d11_want "$work/gpu_d${dn}_p8.txt" "swizzled palette" "pixel_4820=0x00ff00"
     # A 32-pixel point, then the same as a sprite of the texture
     echo "== wide points and point sprites, $dname"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --opt xemu_memory=64 --guest-frames 0x30000c --frames 5030 --strict \
       --pixel 4920:328:240 --pixel 4920:345:240 --pixel 5020:320:240 \
       --pixel 5020:328:240 --pixel 5020:345:240 >"$work/gpu_d${dn}_points.txt"
     d11_want "$work/gpu_d${dn}_points.txt" "points" \
       "pixel_4920_328_240=0x00ff00" "pixel_4920_345_240=0x0000ff" \
       "pixel_5020_320_240=0x00ff00" "pixel_5020_328_240=0xff0000" \
       "pixel_5020_345_240=0x0000ff"
     # The Graphics API option names another API than the video driver
     # draws with, and the driver does not switch: the content starts on
     # the driver's own. It was refused ("Failed to load content"), also
     # at Auto: RetroArch with driver switching disabled writes its
     # driver's context for GET_PREFERRED_HW_RENDER and returns false, as
     # the harness does, and the core took that for no answer.
     echo "== an option for another API than the driver's, $dname"
     for other in auto d3d9 d3d11 d3d12 vulkan opengl; do
       [ "$other" = "$dapi" ] && continue
       timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu \
         --$dapi --opt xemu_renderer=$other --frames 140 --strict \
         --pixel 130:320:100 >"$work/gpu_d${dn}_other.txt" 2>&1 || {
           tail -5 "$work/gpu_d${dn}_other.txt"
           echo "FAIL: $dname: the content did not start with the option at $other"; exit 1; }
       grep -q "Using $dname HW rendering" "$work/gpu_d${dn}_other.txt" || {
         echo "FAIL: $dname: not the driver's API with the option at $other"; exit 1; }
       d11_want "$work/gpu_d${dn}_other.txt" "option at $other" \
         "pixel_130_320_100=0xff0000"
     done
     noflat=; [ "$dn" = 9 ] && noflat=all
     case "$dn:${HARNESS_D3D12:-}" in 12:*vkd3d*) noflat=quad ;; esac
     overlay_check "$dname" $d11
     noflat=
     if [ "$dn" != 9 ]; then
       # A vertex program met for the first time is drawn through the stage
       # that runs any program while its own is built (XEMU_D3D_VSH_ANY=1:
       # every draw with a program is): the same pixels.
       echo "== vertex programs through the stage that runs any, $dname"
       XEMU_D3D_VSH_ANY=1 timeout 900 $h "$(path "$core")" \
         "$(path "$work/sysg")" $gpu $d11 \
         --guest-frames 0x30000c --frames 5540 --strict \
         --pixel 5505:320:250 --pixel 5525:320:250 --pixel 5525:20:20 \
         >"$work/gpu_d${dn}_any.txt" 2>&1
       d11_want "$work/gpu_d${dn}_any.txt" "any-program stage" \
         "pixel_5505_320_250=0xff0000" "pixel_5525_320_250=0x00ff00" \
         "pixel_5525_20_20=0x0000ff"
       grep -Eq "[1-9][0-9]* first drawn through the stage for any program" \
         "$work/gpu_d${dn}_any.txt" || {
         echo "FAIL: $dname: no draw went through the stage that runs any program: $(grep 'shader seed' "$work/gpu_d${dn}_any.txt")"; exit 1; }
     fi
     if [ "$dn" = 12 ]; then
     # Constants live in pages the renderer starts over once the GPU has
     # read them. A draw whose constants are not written again (a menu's,
     # the same every frame) read whatever the page held by then: Dead or
     # Alive 3's character select was drawn at another size and place.
     # XEMU_D3D12_CB_PAGE makes the pages small enough to come round within
     # the ROM's frames 5640 to 5759.
     echo "== constants kept across the pages they are put in, $dname"
     XEMU_D3D12_CB_PAGE=65536 timeout 900 $h "$(path "$core")" \
       "$(path "$work/sysg")" $gpu $d11 \
       --guest-frames 0x30000c --frames 5770 --strict \
       --pixel 5660:320:250 --pixel 5700:320:250 --pixel 5750:320:250 \
       --pixel 5750:20:20 >"$work/gpu_d${dn}_cb.txt" 2>&1
     d11_want "$work/gpu_d${dn}_cb.txt" "constants" \
       "pixel_5660_320_250=0xff0000" "pixel_5700_320_250=0xff0000" \
       "pixel_5750_320_250=0xff0000" "pixel_5750_20_20=0x0000ff"
     # No draw waits for a ring to come round. The ROM is too light to
     # fill one; that a game is held at its flips before it does is
     # test-d3d12-draw-thread.py's.
     grep -q "waits for the GPU (retired 0, recorder 0, upload pages 0, " \
       "$work/gpu_d${dn}_cb.txt" || {
       echo "FAIL: $dname: a draw waited for a ring: $(grep 'waits for the GPU (' "$work/gpu_d${dn}_cb.txt")"; exit 1; }
     # On a driver that takes long to compile (XEMU_D3D12_SLOW_PSO, ms) a
     # draw goes with another pipeline state or is left out until its own
     # is there: from pictures drawn anew each frame, never for good.
     # Those of any other are kept until it is, and nothing is made at a
     # draw: not in the first run either, of a ROM nothing knows.
     echo "== a driver that compiles slowly, $dname"
     XEMU_D3D12_SLOW_PSO=100 XEMU_D3D12_PSO_WORKERS=2 timeout 600 $h \
       "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --opt xemu_memory=64 --frames 1480 --strict \
       --pixel 25 --pixel 130:320:100 --pixel 130:320:350 \
       --pixel 345:320:100 --pixel 460:320:120 --pixel 690 --pixel 770 \
       --pixel 1090 --pixel 1250 --pixel 1410 --pixel 1470 \
       --peek 0x300014 >"$work/gpu_d${dn}_slow.txt" 2>&1
     d11_want "$work/gpu_d${dn}_slow.txt" "slow driver" \
       "pixel_25=0xff0000" "pixel_130_320_100=0xff0000" \
       "pixel_130_320_350=0x00ff00" "pixel_345_320_100=0xff0000" \
       "pixel_460_320_120=0xff0000" "pixel_690=0xff0000" \
       "pixel_770=0x001cff" "pixel_1090=0x000000" "pixel_1250=0x828282" \
       "pixel_1410=0x0000ff" "pixel_1470=0x0000ff" "peek_0x300014=0xff0000ff"
     for log in "" _cb _slow; do
       d12_none_at_a_draw "$work/gpu_d${dn}$log.txt"
     done
     grep -Eq "d3d12: [1-9][0-9]* draws kept until" "$work/gpu_d${dn}_slow.txt" || {
       echo "FAIL: $dname: no draw waited for a slow driver's pipeline state"; exit 1; }
     # The lists are the recorder thread's. Without it (the host gave no
     # thread) the draw thread makes them, to the same pictures.
     grep -Eq "recorder thread made the lists: [1-9][0-9]* ms" "$work/gpu_d${dn}_cb.txt" || {
       echo "FAIL: $dname: no thread but the draw thread made command lists"; exit 1; }
     echo "== without the recorder thread, $dname"
     XEMU_D3D12_RECORDER=0 XEMU_D3D12_SLOW_PSO=20 timeout 600 $h \
       "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --opt xemu_memory=64 --frames 1480 --strict \
       --pixel 130:320:100 --pixel 345:320:100 --pixel 460:320:120 \
       --pixel 770 --pixel 1250 --pixel 1470 \
       --peek 0x300014 >"$work/gpu_d${dn}_alone.txt" 2>&1
     d11_want "$work/gpu_d${dn}_alone.txt" "no recorder" \
       "pixel_130_320_100=0xff0000" "pixel_345_320_100=0xff0000" \
       "pixel_460_320_120=0xff0000" "pixel_770=0x001cff" \
       "pixel_1250=0x828282" "pixel_1470=0x0000ff" \
       "peek_0x300014=0xff0000ff"
     grep -q "recorder thread made the lists: 0 ms" "$work/gpu_d${dn}_alone.txt" || {
       echo "FAIL: $dname: the recorder thread ran though it was turned off"; exit 1; }
     # A frame is handed over as the renderer's own texture: one the
     # frontend still has must not be drawn into. The harness reads each
     # again when it is done with it, and fails the run when it changed.
     # Three sync indices (threaded video) is what every other run has.
     echo "== frames left alone while the frontend has them, $dname"
     for mode in "" -one-index -v1; do
       timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu \
         --d3d12$mode --opt xemu_renderer=d3d12 --frames 485 --strict \
         --pixel 345:320:100 --pixel 460:320:120 \
         >"$work/gpu_d12_kept$mode.txt" 2>&1 || {
         echo "FAIL: Direct3D 12$mode: $(grep d3d12_interface "$work/gpu_d12_kept$mode.txt")"; exit 1; }
       d11_want "$work/gpu_d12_kept$mode.txt" "handover$mode" \
         "pixel_345_320_100=0xff0000" "pixel_460_320_120=0xff0000"
       v=2; [ "$mode" = -v1 ] && v=1
       grep -Eq "^d3d12_interface=$v frames_kept=[1-9][0-9]+ changed=0" \
         "$work/gpu_d12_kept$mode.txt" || {
         echo "FAIL: Direct3D 12$mode: $(grep d3d12_interface "$work/gpu_d12_kept$mode.txt")"; exit 1; }
     done
       # A triangle a constant of the vertex stage moves two pixels a frame
       echo "== motion vectors for a temporal upscaler, Direct3D 12"
       timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
         --opt xemu_memory=64 --upscaler --guest-frames 0x30000c --frames 5270 --strict \
         --pixel 5130:400:250 --pixel 5130:10:10 --mv 5130:400:250 \
         --mv 5130:10:10 --mv 5153:440:250 --mv 5185:480:250 \
         --mv 5262:400:250 --mv 5262:460:250 \
         >"$work/gpu_d12_mv.txt"
       # (from 5150 with shaders the worker built: the sibling's, then
       # the state's own)
       d11_want "$work/gpu_d12_mv.txt" "motion vectors" \
         "pixel_5130_400_250=0x00ff00" "pixel_5130_10_10=0x0000ff" \
         "mv_5130_400_250=-2.0,0.0" "mv_5130_10_10=0.0,0.0" \
         "mv_5153_440_250=-2.0,0.0" "mv_5185_480_250=-2.0,0.0" \
         "mv_5262_400_250=0.0,0.0" "mv_5262_460_250=-2.0,0.0"
       # ...and at the render size an upscaler asks for, one and a half
       # times the Xbox's: the frame is that size, the vectors in its pixels,
       # and what the earlier scenarios read back from surfaces is the same
       echo "== the upscaler's render size, Direct3D 12"
       timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
         --opt xemu_memory=64 --upscaler-size 960x720 --guest-frames 0x30000c --frames 5160 --strict \
         --pixel 5130:600:375 --pixel 5130:15:15 --mv 5130:600:375 \
         --mv 5130:15:15 --peek 0x300014 --peek 0x300018 --peek 0x300044 \
         --peek 0x3000a0 >"$work/gpu_d12_size.txt"
       grep -q "last=960x720" "$work/gpu_d12_size.txt" || {
         echo "FAIL: Direct3D 12 frames are not the size the upscaler asked for"; exit 1; }
       d11_want "$work/gpu_d12_size.txt" "render size" \
         "pixel_5130_600_375=0x00ff00" "pixel_5130_15_15=0x0000ff" \
         "mv_5130_600_375=-3.0,0.0" "mv_5130_15_15=0.0,0.0" \
         "peek_0x300014=0xff0000ff" "peek_0x300018=0xffff0000" \
         "peek_0x300044=0xff0000ff" "peek_0x3000a0=0xff0000ff"
     fi
     # The states a game drew with are kept in its seed file and built
     # on the worker when it is played again: a disc gives the test ROM a
     # name, and its second run builds nothing at a draw.
     echo "== shader states built ahead from the game's seed, $dname"
     { head -c 65536 /dev/zero; printf 'MICROSOFT*XBOX*MEDIA'
       head -c 2008 /dev/zero; printf 'MICROSOFT*XBOX*MEDIA'
       head -c 2048 /dev/zero; } >"$work/seedtest.iso"
     rm -f "$work/sysg/parallel-xbox/shader_seeds/seedtest_iso.seed"
     for pass in first second; do
       timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" \
         "$(path "$work/seedtest.iso")" $gpu $d11 --frames 485 --strict \
         --pixel 460:320:120 >"$work/gpu_d${dn}_seed_$pass.txt" 2>&1
       d11_want "$work/gpu_d${dn}_seed_$pass.txt" "seed, $pass run" \
         "pixel_460_320_120=0xff0000"
     done
     # (Direct3D 12 and Metal build none at a draw)
     atdraw='[1-9][0-9]*'
     case $dn in 12|metal) atdraw=0 ;; esac
     grep -Eq "shader seed: [1-9][0-9]* states \([1-9][0-9]* new\), 0 built ahead, $atdraw built at a draw" \
       "$work/gpu_d${dn}_seed_first.txt" || {
       echo "FAIL: $dname: the first run wrote no shader seed"; exit 1; }
     grep -Eq "shader seed: .* [1-9][0-9]* built ahead, 0 built at a draw" \
       "$work/gpu_d${dn}_seed_second.txt" || {
       echo "FAIL: $dname: seeded states were built at a draw: $(grep 'shader seed' "$work/gpu_d${dn}_seed_second.txt")"; exit 1; }
     if [ "$dn" = 12 ]; then
       # ...and so are its pipeline states
       d12_none_at_a_draw "$work/gpu_d12_seed_first.txt"
       d12_none_at_a_draw "$work/gpu_d12_seed_second.txt"
       grep -Eq "pipeline states: .* [1-9][0-9]* more from the game's seed" \
         "$work/gpu_d12_seed_second.txt" || {
         echo "FAIL: Direct3D 12: the seed's pipeline states were not made: $(grep 'pipeline states:' "$work/gpu_d12_seed_second.txt")"; exit 1; }
       # ...and the textures it samples lie in blocks
       grep -Eq "textures: .* [1-9][0-9]* placed in [1-9]" \
         "$work/gpu_d12_seed_second.txt" || {
         echo "FAIL: Direct3D 12: no texture was placed in a block: $(grep 'textures:' "$work/gpu_d12_seed_second.txt")"; exit 1; }
     fi
     # The dictionary the core carries has the states of the arcade games,
     # as the generators have them whichever renderer met them: the test
     # ROM played for the first time under one of their names has them
     # built ahead, and none is refused.
     echo "== shader states built ahead from the dictionary, $dname"
     cp "$work/seedtest.iso" "$work/gundamos"
     rm -f "$work/sysg/parallel-xbox/shader_seeds/gundamos.seed"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" \
       "$(path "$work/gundamos")" $gpu $d11 --frames 485 --strict \
       --pixel 460:320:120 >"$work/gpu_d${dn}_dict.txt" 2>&1
     d11_want "$work/gpu_d${dn}_dict.txt" "dictionary" \
       "pixel_460_320_120=0xff0000"
     grep -Eq "shader seed: .* [1-9][0-9]* built ahead" \
       "$work/gpu_d${dn}_dict.txt" || {
       echo "FAIL: $dname: nothing was built ahead from the dictionary: $(grep 'shader seed' "$work/gpu_d${dn}_dict.txt")"; exit 1; }
     # ...and a stage two of them have in common is compiled once
     grep -Eq "[1-9][0-9]* stages compiled, [1-9][0-9]* shared" \
       "$work/gpu_d${dn}_dict.txt" || {
       echo "FAIL: $dname: no stage was shared between states: $(grep 'shader seed' "$work/gpu_d${dn}_dict.txt")"; exit 1; }
     if grep -Eq "shader not translated|shader source refused" \
          "$work/gpu_d${dn}_dict.txt"; then
       echo "FAIL: $dname: a dictionary state was refused: $(grep -Em1 'shader not translated|shader source refused' "$work/gpu_d${dn}_dict.txt")"; exit 1
     fi
     if [ "$dn" = 9 ]; then
       # A lost device: the renderer starts over on a new one, and the
       # frames drawn after are the frames a run that lost nothing has.
       # The loss is counted in frames the renderer hands over, which are
       # fewer than the frontend's on a slow host: early enough to come
       # in every run.
       echo "== a lost device, Direct3D 9"
       XEMU_D3D9_LOSE_AT=200 timeout 300 $h "$(path "$core")" \
         "$(path "$work/sysg")" $gpu $d11 --frames 485 --strict \
         --pixel 270:320:100 --pixel 345:320:100 --pixel 460:320:120 \
         >"$work/gpu_d9_lost.txt" 2>&1
       grep -q "the device was lost, the renderer starts over" \
         "$work/gpu_d9_lost.txt" || {
         echo "FAIL: Direct3D 9: the renderer did not start over on a lost device"; exit 1; }
       d11_want "$work/gpu_d9_lost.txt" "after a lost device" \
         "pixel_270_320_100=0xff0000" "pixel_345_320_100=0xff0000" \
         "pixel_460_320_120=0xff0000"
     fi
     echo "== a state saved and loaded, $dname"
     timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $d11 \
       --frames 820 --strict --save 705 --load 785 --verify-load \
       --pixel 710 --pixel 770 --pixel 790 --pixel 810 >"$work/gpu_d${dn}_state.txt"
     d11_want "$work/gpu_d${dn}_state.txt" "state" \
       "pixel_710=0x000000" "pixel_770=0x001cff" \
       "pixel_790=0x000000" "pixel_810=0xffffff" ;;
  3) echo "no $dname device: skipped" ;;
  *) echo "FAIL: the $dname run exited $r"; exit 1 ;;
  esac
}
# What only the Metal renderer has to be asked
metal_more() {
  mt="--metal --opt xemu_renderer=metal"
  # Constants live in pages started over once the GPU has read them: small
  # ones come round within the ROM's frames 5640 to 5759
  echo "== constants kept across the pages they are put in, Metal"
  XEMU_METAL_CB_PAGE=65536 timeout 900 $h "$core" "$work/sysg" $gpu $mt \
    --guest-frames 0x30000c --frames 5770 --strict \
    --pixel 5660:320:250 --pixel 5700:320:250 --pixel 5750:320:250 \
    --pixel 5750:20:20 >"$work/gpu_mt_cb.txt" 2>&1
  d11_want "$work/gpu_mt_cb.txt" "constants" \
    "pixel_5660_320_250=0xff0000" "pixel_5700_320_250=0xff0000" \
    "pixel_5750_320_250=0xff0000" "pixel_5750_20_20=0x0000ff"
  # A compiler that takes long (XEMU_METAL_SLOW_PSO, ms), a GPU that does
  # (MTLSIM_LAG): every draw is kept until it can be made, and none is made
  # with another state or left out
  echo "== a driver that compiles slowly, a slow GPU, Metal"
  XEMU_METAL_SLOW_PSO=100 XEMU_METAL_PSO_WORKERS=2 MTLSIM_LAG=3 \
    timeout 600 $h "$core" "$work/sysg" $gpu $mt \
    --opt xemu_memory=64 --frames 1480 --strict \
    --pixel 25 --pixel 130:320:100 --pixel 130:320:350 \
    --pixel 345:320:100 --pixel 460:320:120 --pixel 690 --pixel 770 \
    --pixel 1090 --pixel 1250 --pixel 1410 --pixel 1470 \
    --peek 0x300014 >"$work/gpu_mt_slow.txt" 2>&1
  d11_want "$work/gpu_mt_slow.txt" "slow driver" \
    "pixel_25=0xff0000" "pixel_130_320_100=0xff0000" \
    "pixel_130_320_350=0x00ff00" "pixel_345_320_100=0xff0000" \
    "pixel_460_320_120=0xff0000" "pixel_690=0xff0000" \
    "pixel_770=0x001cff" "pixel_1090=0x000000" "pixel_1250=0x828282" \
    "pixel_1410=0x0000ff" "pixel_1470=0x0000ff" "peek_0x300014=0xff0000ff"
  grep -Eq "metal: [1-9][0-9]* draws kept until their pipeline state came" \
    "$work/gpu_mt_slow.txt" || {
    echo "FAIL: Metal: no draw waited for a slow driver's pipeline state"; exit 1; }
  # Other GPUs: an older Mac's, which says nothing of itself; and one with
  # neither the compressed formats nor a filter for 32 bit floats. A
  # frontend without threaded video; and one whose video comes back with
  # another command queue, on which the renderer starts over.
  for how in mac phone one-index new-queue; do
    echo "== Metal, $how"
    gpu_kind=; flags=$mt
    case $how in
    mac|phone) gpu_kind=$how ;;
    one-index) flags="--metal-one-index --opt xemu_renderer=metal" ;;
    new-queue) flags="$mt --metal-new-queue 400" ;;
    esac
    MTLSIM_GPU=$gpu_kind timeout 300 $h "$core" "$work/sysg" $gpu $flags \
      --opt xemu_memory=64 --frames 800 --strict --pixel 345:320:100 \
      --pixel 460:320:120 --pixel 690 --pixel 770 --pixel 790 \
      >"$work/gpu_mt_$how.txt" 2>&1 || {
        tail -5 "$work/gpu_mt_$how.txt"; echo "FAIL: Metal, $how"; exit 1; }
    d11_want "$work/gpu_mt_$how.txt" "$how" \
      "pixel_345_320_100=0xff0000" "pixel_460_320_120=0xff0000" \
      "pixel_690=0xff0000" "pixel_770=0x001cff" "pixel_790=0xffe300"
  done
  grep -q "the renderer starts over" "$work/gpu_mt_new-queue.txt" || {
    echo "FAIL: Metal: another queue and the renderer did not start over"; exit 1; }
  # Run-Ahead saves and loads a state every frame; a reset starts the ROM
  # over: its frames are the first ones again
  echo "== run-ahead and a reset, Metal"
  timeout 600 $h "$core" "$work/sysg" $gpu $mt --runahead 1 --frames 485 \
    --strict --pixel 130:320:100 --pixel 345:320:100 --pixel 460:320:120 \
    >"$work/gpu_mt_ahead.txt" 2>&1
  timeout 600 $h "$core" "$work/sysg" $gpu --vulkan \
    --opt xemu_renderer=vulkan --runahead 1 --frames 485 --strict \
    --pixel 130:320:100 --pixel 345:320:100 --pixel 460:320:120 \
    >"$work/gpu_vk_ahead.txt" 2>&1 && {
    [ "$(grep ^pixel_ "$work/gpu_mt_ahead.txt")" = \
      "$(grep ^pixel_ "$work/gpu_vk_ahead.txt")" ] || {
      echo "FAIL: Metal with run-ahead: $(grep ^pixel_ "$work/gpu_mt_ahead.txt"), Vulkan $(grep ^pixel_ "$work/gpu_vk_ahead.txt")"; exit 1; }; }
  timeout 300 $h "$core" "$work/sysg" $gpu $mt --reset 300 --frames 480 \
    --strict --pixel 270:320:100 --pixel 430:320:100 \
    >"$work/gpu_mt_reset.txt" 2>&1
  d11_want "$work/gpu_mt_reset.txt" "after a reset" \
    "pixel_270_320_100=0xff0000" "pixel_430_320_100=0xff0000"
  # not one pipeline state by the thread that draws, in all of these
  if grep -h "^metal: frames_kept" "$work"/gpu_mt_*.txt \
       "$work"/gpu_dmetal*.txt | grep -v " at_draw=0 "; then
    echo "FAIL: Metal: pipeline states made at a draw"; exit 1
  fi
}
case $core in
*.dll)
  d3d_run 11
  # Direct3D 9, the same front once more, for hardware with no Direct3D 11
  d3d_run 9
  # Direct3D 12 where HARNESS_D3D12 names the DLL with D3D12CreateDevice:
  # d3d12.dll on Windows, libvkd3d-utils-1.dll for vkd3d under Wine
  if [ -n "${HARNESS_D3D12:-}" ]; then d3d_run 12; fi ;;
*)
  # Metal, the same front again, where the core is built for the stand-in
  # for it (HAVE_METAL=1; metal/mtlsim.c), which holds the renderer to
  # Metal's rules: an error of its own fails a run
  if nm -D "$core" | grep -q " U objc_msgSend"; then
    export HARNESS_METAL="$here/metal/libmtlsim.so"
    export MTLSIM_NATIVE="$here/metal/air_native.py"
    export MTLSIM_CACHE="${MTLSIM_CACHE:-$work/mtlsim-cache}"
    d3d_run metal
    metal_more
  else
    echo "a core without the Metal renderer (HAVE_METAL=1): not tested"
  fi ;;
esac

# The display test's read-backs at twice the internal resolution, where
# each is shrunk to the Xbox's size on the way back (OpenGL: a swizzled
# surface is shrunk and put in its swizzled order in one GPU pass).
for r in OpenGL Vulkan; do
    o=; [ $r = Vulkan ] && o="--vulkan --opt xemu_renderer=vulkan"
    echo "== the display at 2x, $r"
    set +e
    timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $o \
      --opt xemu_surface_scale=2 --frames 485 --strict \
      --pixel 130:8:40 --pixel 130:640:200 --pixel 130:640:700 \
      --pixel 165:640:240 --pixel 240:640:240 --pixel 270:640:200 --pixel 270:8:40 --pixel 300:640:200 --pixel 300:8:40 --pixel 325:640:200 --pixel 345:640:200 --pixel 375:640:240 --pixel 390:640:632 --pixel 420:640:648 --pixel 436:640:240 --pixel 460:640:240 --pixel 460:8:40 --pixel 470:64:240 --pixel 470:20:240 --pixel 480:20:240 --pixel 484:20:240 --pixel 150:8:40 --pixel 150:1278:958 --peek 0x300014 \
      --peek 0x300018 --peek 0x300024 --peek 0x30002c --peek 0x300034 \
      --peek 0x300038 >"$work/gpu_2x.txt"
    a=$?
    set -e
    if [ $a = 3 ]; then echo "no Vulkan device: skipped"; continue; fi
    [ $a = 0 ] || { echo "FAIL: $r at 2x: the run exited $a"; exit 1; }
    if [ $a = 0 ]; then
      for want in "pixel_130_8_40=0x0000ff" "pixel_130_640_200=0xff0000" \
                  "pixel_130_640_700=0x00ff00" "pixel_165_640_240=0x00ffff" \
                  "pixel_240_640_240=0x00ffff" "pixel_270_640_200=0xff0000" "pixel_270_8_40=0x0000ff" "pixel_300_640_200=0xff0000" "pixel_300_8_40=0x0000ff" "pixel_325_640_200=0xff0000" "pixel_345_640_200=0xff0000" "pixel_375_640_240=0x00ffff" "pixel_390_640_632=0x00ff00" "pixel_420_640_648=0xff0000" "pixel_436_640_240=0x800080" "pixel_460_640_240=0xff0000" "pixel_460_8_40=0x800080" "pixel_150_8_40=0xffffff" "pixel_150_1278_958=0x00ffff"; do
        grep -q "^$want$" "$work/gpu_2x.txt" || {
          cat "$work/gpu_2x.txt"; echo "FAIL: scaled scanout: $want"; exit 1; }
      done
    fi
    if [ "$r" = Vulkan ]; then
      for want in "pixel_470_64_240=0xffffff" "pixel_470_20_240=0x800080" \
                  "pixel_480_20_240=0x000000" "pixel_484_20_240=0xffffff"; do
        grep -q "^$want$" "$work/gpu_2x.txt" || { echo "FAIL: Vulkan 2x overlay: $want"; exit 1; }
      done
    fi
    grep -E "peek_" "$work/gpu_2x.txt"
    for want in "peek_0x300014=0xffff0000" "peek_0x300018=0xffff0000" \
                "peek_0x300024=0x00000000" "peek_0x30002c=0x12345678" \
                "peek_0x300034=0xaabbcc55" "peek_0x300038=0x00000000"; do
        grep -E "^$want$" "$work/gpu_2x.txt" >/dev/null || {
            echo "FAIL: $r at 2x: $want expected, $(grep "^${want%%=*}=" "$work/gpu_2x.txt")"; exit 1; }
    done
done

# Compatible surface reuse and incompatible byte-layout texture aliases.
for api in OpenGL Vulkan; do
  o=; [ "$api" = Vulkan ] && o="--vulkan --opt xemu_renderer=vulkan"
  for scale in 1 2 4; do
    set +e
    timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $o \
      --opt xemu_memory=64 --opt xemu_surface_scale=$scale --frames 1480 --strict \
      --pixel 690 --pixel 710 --pixel 730 --pixel 750 \
      --pixel 770 --pixel 790 --pixel 810 \
      --pixel 830 --pixel 850 --pixel 870 --pixel 890 --pixel 910 \
      --pixel 930 --pixel 950 --pixel 970 --pixel 990 --pixel 1005 --pixel 1030 --pixel 1050 --pixel 1070 \
      --pixel 1090 --pixel 1110 --pixel 1130 --pixel 1150 --pixel 1170 --pixel 1190 \
      --pixel 1210 --pixel 1230 --pixel 1250 --pixel 1270 --pixel 1290 --pixel 1310 --pixel 1330 --pixel 1350 --pixel 1370 --pixel 1410 --pixel 1430 --pixel 1470 \
      --peek 0x300008 --peek 0x300014 >"$work/gpu_texture_alias.txt"
    r=$?
    set -e
    [ "$r" = 3 ] && [ "$api" = Vulkan ] && continue
    [ "$r" = 0 ] || { echo "FAIL: $api texture alias ${scale}x exited $r"; exit 1; }
    for want in "pixel_690=0xff0000" "pixel_710=0x000000" \
                "pixel_730=0xffffff" "pixel_750=0xffffff" \
                "pixel_770=0x001cff" "pixel_790=0xffe300" \
                  "pixel_810=0xffffff" "pixel_830=0xffffff" \
                "pixel_850=0x000000" "pixel_870=0x000000" \
                "pixel_890=0xffffff" "pixel_910=0x000000" \
                "pixel_930=0xff0000" "pixel_950=0x0000ff" \
                "pixel_970=0x0000ff" "pixel_990=0x0000ff" \
                "pixel_1005=0x0000ff" "pixel_1030=0x00ff00" \
                "pixel_1050=0xffffff" "pixel_1070=0xffffff" \
                "pixel_1090=0x000000" "pixel_1110=0xffffff" \
                "pixel_1130=0xff0000" "pixel_1150=0x00ff00" \
                "pixel_1170=0xffffff" "pixel_1190=0xffffff" \
                "pixel_1210=0x828282" "pixel_1230=0xff1b82" \
                "pixel_1250=0x828282" "pixel_1270=0xff1b82" \
                "pixel_1290=0xffffff" "pixel_1310=0x00ff00" "pixel_1330=0xffffff" \
                "pixel_1350=0x0000ff" "pixel_1370=0x0000ff" "pixel_1410=0x0000ff" \
                "pixel_1430=0x0000ff" "pixel_1470=0x0000ff" \
                "peek_0x300014=0xff0000ff" \
                "peek_0x300008=0x00000000"; do
      grep -q "^$want$" "$work/gpu_texture_alias.txt" || {
        echo "FAIL: $api texture alias ${scale}x: $want"; exit 1; }
    done
  done
done

# A retired GPU-only source must survive a snapshot before its CPU reader.
set +e
timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu \
  --vulkan --opt xemu_renderer=vulkan --opt xemu_memory=64 \
  --opt xemu_surface_scale=1 --frames 1540 --strict --save 1447 --load 1470 \
  --verify-load --pixel 1530 --peek 0x300014 >"$work/gpu_expired_state.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  grep -q '^pixel_1530=0x0000ff$' "$work/gpu_expired_state.txt"
  grep -q '^peek_0x300014=0xff0000ff$' "$work/gpu_expired_state.txt"
elif [ "$r" != 3 ]; then
  echo "FAIL: retired Vulkan surface snapshot exited $r"; exit 1
fi

# Restore an earlier alias snapshot after a different GPU source redraw.
for api in OpenGL Vulkan; do
  o=; [ "$api" = Vulkan ] && o="--vulkan --opt xemu_renderer=vulkan"
set +e
timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $o \
  --frames 820 --strict --save 705 --load 785 \
  --verify-load --pixel 710 --pixel 770 --pixel 790 --pixel 810 \
  >"$work/gpu_texture_alias_state.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "pixel_710=0x000000" "pixel_770=0x001cff" \
              "pixel_790=0x000000" "pixel_810=0xffffff"; do
    grep -q "^$want$" "$work/gpu_texture_alias_state.txt" || {
      echo "FAIL: $api texture alias state: $want"; exit 1; }
  done
elif [ "$r" != 3 ] || [ "$api" != Vulkan ]; then
  echo "FAIL: $api texture alias state exited $r"; exit 1
fi
done

# A 4x capture exceeds the old fixed 1920x1080 readback allocation. A
# timing-only run at the same size must not allocate capture buffers at all.
set +e
timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu --vulkan \
  --opt xemu_renderer=vulkan --opt xemu_surface_scale=4 --frames 150 --strict \
  --pixel 130:1280:400 >"$work/gpu_4x_capture.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  grep -q '^pixel_130_1280_400=0xff0000$' "$work/gpu_4x_capture.txt"
  grep -q '^vulkan_readback_allocations=3 max_bytes=19660800$' "$work/gpu_4x_capture.txt"
  timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu --vulkan \
    --opt xemu_renderer=vulkan --opt xemu_surface_scale=4 --frames 40 --strict \
    --stutter >"$work/gpu_4x_timing.txt"
  grep -q '^vulkan_readback_allocations=0 max_bytes=0$' "$work/gpu_4x_timing.txt"
elif [ "$r" != 3 ]; then
  echo "FAIL: Vulkan 4x capture exited $r"; exit 1
fi

# A copied RGB565 texture outlives five-frame source expiry, then changes sampler.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --vulkan --opt xemu_renderer=vulkan \
  --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 1780 --strict \
  --pixel 1670 --pixel 1710 --pixel 1770 --peek 0x300044 >"$work/gpu_copied_source.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "pixel_1670=0x001cff" "pixel_1710=0x001cff" \
              "pixel_1770=0x001cff" "peek_0x300044=0xff0000ff"; do
    grep -q "^$want$" "$work/gpu_copied_source.txt" || {
      echo "FAIL: copied source: $want"; exit 1;
    }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: copied source exited $r"; exit 1
fi

# GPU cube updates preserve unchanged faces across redraws and sampler changes.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --vulkan --opt xemu_renderer=vulkan \
  --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 1920 --strict \
  --pixel 1810 --pixel 1830 --pixel 1842 --pixel 1850 --pixel 1870 --pixel 1910 \
  --peek 0x300048 --peek 0x30004c \
  --peek 0x300050 --peek 0x300054 --peek 0x300058 --peek 0x30005c \
  >"$work/gpu_cube_source.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "pixel_1810=0xff0000" "pixel_1830=0x00ffff" \
              "pixel_1842=0x0000ff" "pixel_1850=0x00ffff" "pixel_1870=0xff0000" \
              "pixel_1910=0xff0000" "peek_0x300048=0xffff0000" \
              "peek_0x30004c=0xff0000ff" "peek_0x300050=0xff0000ff" \
              "peek_0x300054=0xff0000ff" "peek_0x300058=0xff0000ff" \
              "peek_0x30005c=0xff0000ff"; do
    grep -q "^$want$" "$work/gpu_cube_source.txt" || {
      echo "FAIL: cube source: $want"; exit 1;
    }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: cube source exited $r"; exit 1
fi

# D16 and D24 GPU depth copies survive filter changes and later CPU reads.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --vulkan --opt xemu_renderer=vulkan \
  --opt xemu_memory=64 --opt xemu_surface_scale=2 --frames 2240 --strict \
  --pixel 1970 --pixel 2010 --pixel 2070 --pixel 2130 --pixel 2170 --pixel 2230 \
  --peek 0x300060 --peek 0x300064 >"$work/gpu_depth_source.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "pixel_1970=0xffffff" "pixel_2010=0xffffff" \
              "pixel_2070=0xffffff" "pixel_2130=0xffffff" \
              "pixel_2170=0xffffff" "pixel_2230=0xffffff" \
              "peek_0x300060=0x80008000" "peek_0x300064=0x80000000"; do
    grep -q "^$want$" "$work/gpu_depth_source.txt" || {
      echo "FAIL: depth source: $want"; exit 1;
    }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: depth source exited $r"; exit 1
fi

# A retired GPU depth snapshot becomes RAM data, then CPU/GPU rewrite it.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --vulkan --opt xemu_renderer=vulkan \
  --opt xemu_memory=64 --opt xemu_surface_scale=2 --frames 2420 --strict \
  --pixel 2290 --pixel 2330 --pixel 2350 --pixel 2370 --pixel 2410 \
  --peek 0x300068 --peek 0x30006c >"$work/gpu_depth_transition.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "pixel_2290=0xffffff" "pixel_2330=0x000000" \
              "pixel_2350=0x000000" "pixel_2370=0xffffff" \
              "pixel_2410=0xffffff" "peek_0x300068=0x80008000" \
              "peek_0x30006c=0x00000000"; do
    grep -q "^$want$" "$work/gpu_depth_transition.txt" || {
      echo "FAIL: depth transition: $want"; exit 1;
    }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: depth transition exited $r"; exit 1
fi

# Retired GPU cube -> RAM: independent CPU face edits with unchanged bindings.
for cube_api in gl vk; do
  cube_api_args="--opt xemu_renderer=opengl"
  if [ "$cube_api" = vk ]; then
    cube_api_args="--vulkan --opt xemu_renderer=vulkan"
  fi
  set +e
  timeout 300 $h "$core" "$work/sysg" $gpu $cube_api_args \
    --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 2660 --strict \
    --pixel 2490 --pixel 2530 --pixel 2550 --pixel 2570 --pixel 2590 \
    --pixel 2610 --pixel 2650 --peek 0x300070 --peek 0x300074 --peek 0x300078 \
    >"$work/gpu_cube_transition_$cube_api.txt"
  r=$?
  set -e
  if [ "$r" = 0 ]; then
    for want in "pixel_2490=0xff0000" "pixel_2530=0x00ff00" \
                "pixel_2550=0x00ff00" "pixel_2570=0x0000ff" \
                "pixel_2590=0xffff00" "pixel_2610=0x00ff00" \
                "pixel_2650=0x00ff00" "peek_0x300070=0xff00ff00" \
                "peek_0x300074=0xffffff00" "peek_0x300078=0xff0000ff"; do
      grep -q "^$want$" "$work/gpu_cube_transition_$cube_api.txt" || {
        echo "FAIL: $cube_api cube transition: $want"; exit 1;
      }
    done
  elif [ "$r" != 3 ]; then
    echo "FAIL: $cube_api cube transition exited $r"; exit 1
  fi
done

# One GPU cube face combined with RAM faces; subsequent CPU and GPU edits.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --vulkan --opt xemu_renderer=vulkan \
  --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 2840 --strict \
  --pixel 2730 --pixel 2742 --pixel 2750 --pixel 2770 --pixel 2790 --pixel 2830 \
  --peek 0x30007c --peek 0x300080 --peek 0x300084 >"$work/gpu_mixed_cube.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "pixel_2730=0xff00ff" "pixel_2742=0x00ff00" \
              "pixel_2750=0xffff00" "pixel_2770=0x00ffff" \
              "pixel_2790=0xffff00" "pixel_2830=0xffff00" \
              "peek_0x30007c=0xff00ffff" "peek_0x300080=0xffffff00" \
              "peek_0x300084=0xff0000ff"; do
    grep -q "^$want$" "$work/gpu_mixed_cube.txt" || {
      echo "FAIL: mixed cube: $want"; exit 1;
    }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: mixed cube exited $r"; exit 1
fi

# Force LOD0 preserves a sub-native edge in a mixed GPU/RAM cube. The two
# coordinates address the same native texel; only the scaled path separates them.
# The frames here and below are the ROM's own count (0x30000c), as for the
# overlay: at four times the size a busy host's software Vulkan leaves the guest
# some tens of them behind the frontend's.
for quality_api in vk gl; do
  quality_args="--vulkan --opt xemu_renderer=vulkan"
  quality_scales="1 2 4"
  if [ "$quality_api" = gl ]; then
    quality_args="--opt xemu_renderer=opengl"
    quality_scales="2"
  fi
  for quality_option in disabled enabled; do
    for quality_scale in $quality_scales; do
      quality_log="$work/gpu-quality-$quality_api-$quality_option-$quality_scale.txt"
      set +e
      timeout 300 $h "$core" "$work/sysg" $gpu $quality_args \
        --opt xemu_memory=64 --opt xemu_surface_scale=$quality_scale \
        --opt xemu_force_texture_lod0=$quality_option \
        --opt xemu_force_quality_filtering=$quality_option \
        --guest-frames 0x30000c --frames 4440 --strict \
        --pixel 2730 --pixel 2750 --pixel 2770 \
        --pixel 3820 --pixel 3860 --pixel 3900 --pixel 3940 \
        --pixel 4040 --pixel 4080 --pixel 4120 \
        --pixel 4200 --pixel 4240 --pixel 4280 --pixel 4320 --pixel 4360 --pixel 4400 \
        --peek 0x300088 --peek 0x30008c >"$quality_log"
      r=$?
      set -e
      if [ "$r" = 3 ]; then continue; fi
      [ "$r" = 0 ] || { echo "FAIL: texture quality exited $r"; exit 1; }
      quality_color=0xff0000
      if [ "$quality_api" = vk ] && [ "$quality_option" = enabled ] && \
         [ "$quality_scale" != 1 ]; then quality_color=0x00ff00; fi
      for want in "pixel_2730=0xff00ff" "pixel_2750=0xffff00" \
                  "pixel_3820=$quality_color" "pixel_3860=0xff0000" \
                  "pixel_3900=$quality_color" "peek_0x300088=0xffff0000" \
                  "peek_0x30008c=0xffff0000" \
                  "pixel_4200=0xff0000" "pixel_4280=0xff0000" \
                  "pixel_4360=0xff0000" "pixel_4400=0xff0000"; do
        grep -q "^$want$" "$quality_log" || {
          echo "FAIL: $quality_api/$quality_option/${quality_scale}x: $want"; exit 1; }
      done
      # Allow one channel step for driver-specific UNORM interpolation.
      grep -Eq '^pixel_4240=0x(3f|40)0000$' "$quality_log" &&
      grep -Eq '^pixel_4320=0x(3f|40)(bf|c0)00$' "$quality_log" || {
        echo "FAIL: quality filtering changed edge/border sampling"; exit 1; }
      if [ "$quality_api" = vk ]; then
        grep -q '^pixel_2770=0x00ffff$' "$quality_log" || {
          echo "FAIL: scaled mixed cube GPU redraw"; exit 1; }
      fi
      if [ "$quality_api" = vk ] || [ "$quality_option" = enabled ]; then
        for quality_frame in 4040 4080 4120; do
          grep -q "^pixel_$quality_frame=0xff0000$" "$quality_log" || {
            echo "FAIL: point/AF sampler isolation at $quality_frame"; exit 1; }
        done
      fi
    done
  done
done

# The options are independent: quality filtering leaves guest mip clamps,
# and LOD0 still preserves scaled detail when quality filtering is disabled.
for independent_api in vk gl; do
  independent_args="--vulkan --opt xemu_renderer=vulkan"
  [ "$independent_api" = vk ] || independent_args="--opt xemu_renderer=opengl"
  for independent_lod in disabled enabled; do
    independent_af=enabled
    [ "$independent_lod" = disabled ] || independent_af=disabled
    independent_log="$work/gpu-quality-independent-$independent_api-$independent_lod.txt"
    set +e
    timeout 300 $h "$core" "$work/sysg" $gpu $independent_args \
      --opt xemu_memory=64 --opt xemu_surface_scale=2 \
      --guest-frames 0x30000c --frames 4160 --strict \
      --opt xemu_force_texture_lod0=$independent_lod \
      --opt xemu_force_quality_filtering=$independent_af \
      --pixel 3450 --pixel 3510 --pixel 3570 --pixel 3820 --pixel 4040 --pixel 4080 \
      >"$independent_log"
    r=$?
    set -e
    if [ "$r" = 3 ]; then continue; fi
    [ "$r" = 0 ] || { echo "FAIL: independent texture options exited $r"; exit 1; }
    if [ "$independent_lod" = enabled ]; then
      independent_mips="pixel_3450=0xff0000 pixel_3510=0xffff00 pixel_3570=0xffff00"
    else
      independent_mips="pixel_3450=0x00ff00 pixel_3510=0x00ff00 pixel_3570=0x0000ff"
    fi
    independent_edge=0xff0000
    if [ "$independent_api" = vk ] && [ "$independent_lod" = enabled ]; then
      independent_edge=0x00ff00
    fi
    for want in $independent_mips "pixel_3820=$independent_edge" "pixel_4080=0xff0000"; do
      grep -q "^$want$" "$independent_log" || {
        echo "FAIL: independent texture options: $want"; exit 1; }
    done
    if [ "$independent_af" = enabled ]; then
      grep -q '^pixel_4040=0xff0000$' "$independent_log" || {
        echo "FAIL: quality filtering alone changed point sampling"; exit 1; }
    fi
  done
done

# States serialize native guest RAM. Loading drops extra sub-native detail
# until the game redraws; no stale high-resolution binding may survive it.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --vulkan --opt xemu_renderer=vulkan \
  --opt xemu_memory=64 --opt xemu_surface_scale=2 \
  --opt xemu_force_texture_lod0=enabled \
  --guest-frames 0x30000c --frames 3960 --strict \
  --save 3825 --load 3870 --verify-load \
  --pixel 3830 --pixel 3860 --pixel 3875 --pixel 3910 \
  >"$work/gpu-quality-state.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "pixel_3830=0x00ff00" "pixel_3860=0xff0000" \
              "pixel_3875=0xff0000" "pixel_3910=0xff0000"; do
    grep -q "^$want$" "$work/gpu-quality-state.txt" || {
      echo "FAIL: scaled cube state: $want"; exit 1; }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: scaled cube state exited $r"; exit 1
fi

# Rebinding an exact live swizzled color view permits a full all-channel clear.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --vulkan --opt xemu_renderer=vulkan \
  --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 2900 --strict \
  --peek 0x300088 --peek 0x30008c --peek 0x300090 --peek 0x300094 \
  >"$work/gpu_swizzled_reclear.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "peek_0x300088=0x00000000" "peek_0x30008c=0xffff00ff" \
              "peek_0x300090=0xffff00ff" "peek_0x300094=0xff0000ff"; do
    grep -q "^$want$" "$work/gpu_swizzled_reclear.txt" || {
      echo "FAIL: swizzled reclear: $want"; exit 1;
    }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: swizzled reclear exited $r"; exit 1
fi

# Both renderers preserve partial clear channels and restore normal draw state.
for clear_api in gl vk; do
  clear_api_args="--opt xemu_renderer=opengl"
  if [ "$clear_api" = vk ]; then
    clear_api_args="--vulkan --opt xemu_renderer=vulkan"
  fi
  set +e
  timeout 300 $h "$core" "$work/sysg" $gpu $clear_api_args \
    --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 3080 --strict \
    --pixel 2990 --pixel 3070 --peek 0x300098 --peek 0x30009c --peek 0x3000a0 \
    --peek 0x3000a4 --peek 0x3000a8 --peek 0x3000ac >"$work/gpu_partial_clear_$clear_api.txt"
  r=$?
  set -e
  if [ "$r" = 0 ]; then
    for want in "pixel_2990=0x0000ff" "pixel_3070=0x0000ff" \
                "peek_0x300098=0x00000000" "peek_0x30009c=0xffff00ff" \
                "peek_0x3000a0=0xff0000ff" "peek_0x3000a4=0x00000000" \
                "peek_0x3000a8=0xffff00ff" "peek_0x3000ac=0xff0000ff"; do
      grep -q "^$want$" "$work/gpu_partial_clear_$clear_api.txt" || {
        echo "FAIL: $clear_api partial clear: $want"; exit 1;
      }
    done
  elif [ "$r" != 3 ]; then
    echo "FAIL: $clear_api partial clear exited $r"; exit 1
  fi
done

# Explicit FLIP_STALL exercises speculative PBO freshness across eviction/redraw.
set +e
timeout 300 $h "$core" "$work/sysg" $gpu --opt xemu_renderer=opengl \
  --opt xemu_memory=64 --opt xemu_surface_scale=1 --frames 3400 --strict \
  --peek 0x3000b0 --peek 0x3000b4 --peek 0x3000b8 --peek 0x3000bc \
  --peek 0x3000c0 --peek 0x3000c4 --peek 0x3000c8 >"$work/gpu_predownload.txt"
r=$?
set -e
if [ "$r" = 0 ]; then
  for want in "peek_0x3000b0=0xffff0000" "peek_0x3000b4=0x00000000" \
              "peek_0x3000b8=0xff0000ff" "peek_0x3000bc=0x00000011" \
              "peek_0x3000c0=0x00000000" "peek_0x3000c4=0xff00ff00" \
              "peek_0x3000c8=0x00000000"; do
    grep -q "^$want$" "$work/gpu_predownload.txt" || {
      echo "FAIL: speculative readback: $want"; exit 1;
    }
  done
elif [ "$r" != 3 ]; then
  echo "FAIL: speculative readback exited $r"; exit 1
fi

# Mip selection, CPU edits and sampler state across a load, with LOD0 on/off.
# (The picture changes every 60 frames, at 3450, 3510 ...: 15 later each, so
# that a guest a frame behind is still in it.)
for lod_api in gl vk; do
  lod_args="--opt xemu_renderer=opengl"
  [ "$lod_api" = vk ] && lod_args="--vulkan --opt xemu_renderer=vulkan"
  lod_available=true
  for lod_option in disabled enabled; do
    lod_file="$work/gpu-lod-$lod_api-$lod_option"
    set +e
    timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $lod_args \
      --opt xemu_force_texture_lod0=$lod_option --frames 3690 --strict \
      --save 3520 --load 3620 --verify-load --state-out "$(path "$lod_file.state")" \
      --pixel 3465 --pixel 3525 --pixel 3585 --pixel 3625 --pixel 3685 >"$lod_file.txt"
    r=$?
    set -e
    if [ "$r" = 3 ] && [ "$lod_api" = vk ]; then lod_available=false; break; fi
    [ "$r" = 0 ] || { echo "FAIL: $lod_api LOD0 $lod_option exited $r"; exit 1; }
    if [ "$lod_option" = enabled ]; then
      lod_wants="pixel_3465=0xff0000 pixel_3525=0xffff00 pixel_3585=0xffff00 pixel_3625=0xffff00 pixel_3685=0xffff00"
    else
      lod_wants="pixel_3465=0x00ff00 pixel_3525=0x00ff00 pixel_3585=0x0000ff pixel_3625=0x00ff00 pixel_3685=0x0000ff"
    fi
    for want in $lod_wants; do
      grep -q "^$want$" "$lod_file.txt" || { echo "FAIL: $lod_api LOD0 $lod_option: $want"; exit 1; }
    done
  done
  [ "$lod_available" = true ] || continue
  for lod_option in disabled enabled; do
    if [ "$lod_option" = enabled ]; then
      lod_saved=disabled; lod_wants="pixel_3=0xffff00 pixel_60=0xffff00"
    else
      lod_saved=enabled; lod_wants="pixel_3=0x00ff00 pixel_60=0x0000ff"
    fi
    lod_file="$work/gpu-lod-$lod_api-$lod_saved-to-$lod_option"
    timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $lod_args \
      --opt xemu_force_texture_lod0=$lod_option --frames 80 --load 1 --verify-load \
      --state-in "$(path "$work/gpu-lod-$lod_api-$lod_saved.state")" \
      --pixel 3 --pixel 60 >"$lod_file.txt"
    for want in $lod_wants; do
      grep -q "^$want$" "$lod_file.txt" || { echo "FAIL: $lod_api LOD0 state policy: $want"; exit 1; }
    done
  done
done

# A savestate taken while surfaces live only on the GPU (rom/gpu.c: before
# run 64, B drawn and its depth cleared at frame 62, nothing read back), then
# loaded in a new process, which has no GPU surfaces: the depth the guest
# reads at frame 63 is the clear value only if the save wrote every dirty
# surface into RAM. On Vulkan those read-backs go to the GPU together, one
# submission and one wait.
for r in OpenGL Vulkan; do
    o=; [ $r = Vulkan ] && o="--vulkan --opt xemu_renderer=vulkan"
    echo "== surfaces saved from the GPU, $r"
    set +e
    timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $o --frames 66 \
      --save 64 --state-out "$(path "$work/gpu.state")" >/dev/null
    a=$?
    timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $o --frames 20 \
      --load 1 --state-in "$(path "$work/gpu.state")" --peek 0x30002c \
      --peek 0x300030 >"$work/gpu_state.txt"
    b=$?
    set -e
    if [ $a = 3 ] || [ $b = 3 ]; then echo "no Vulkan device: skipped"; continue; fi
    [ $a = 0 ] && [ $b = 0 ] || { echo "FAIL: $r: the runs exited $a, $b"; exit 1; }
    grep -E "peek_" "$work/gpu_state.txt"
    for want in "peek_0x30002c=0x12345678" "peek_0x300030=0x12345678"; do
        grep -E "^$want$" "$work/gpu_state.txt" >/dev/null || {
            echo "FAIL: $r: $want expected after the load, $(grep "^${want%%=*}=" "$work/gpu_state.txt")"; exit 1; }
    done
done

# Save the composed (cyan/green) frame, switch modes and evict its images,
# then load it back in the same process: no cached pre-load pixels/keys survive.
for r in OpenGL Vulkan; do
    o=; [ $r = Vulkan ] && o="--vulkan --opt xemu_renderer=vulkan"
    echo "== offset composition after a state load, $r"
    set +e
    timeout 300 $h "$(path "$core")" "$(path "$work/sysg")" $gpu $o --frames 400 \
      --save 240 --load 390 --verify-load --state-out "$(path "$work/scanout.state")" \
      --pixel 395:320:120 --pixel 395:320:350 >"$work/scanout_state.txt"
    a=$?
    set -e
    if [ $a = 3 ]; then echo "no Vulkan device: skipped"; continue; fi
    [ $a = 0 ] || { echo "FAIL: $r: composed state load exited $a"; exit 1; }
    for want in "pixel_395_320_120=0x00ffff" "pixel_395_320_350=0x00ff00"; do
        grep -q "^$want$" "$work/scanout_state.txt" || {
            echo "FAIL: $r: $want after the composed state load"; exit 1; }
    done
done

# DVD reads (rom/dvd.c): READ(10) packets by bus-master DMA from the
# primary slave, as the kernel sends them, into one PRD entry, three
# scattered ones, and ten for 600 KB, from the disc mkdisc.c makes, whose
# every word says which sector and word it is. All 0x2c800 words read are
# checked: status 0, none wrong. The reads go from the image straight into
# the guest's memory; this is what says no byte got lost on the way.
for dvd_prefix in '' 'content://' 'saf://'; do
HARNESS_VFS_READ_LIMIT=7 t "small Xbox disc DVD profile: ${dvd_prefix:-native}" $h "$(path "$core")" "$(path "$work/sysdvdprofile")" "${dvd_prefix}$(path "$work/disc.iso")" $vp \
  --frames 60 --strict --peek 0x300000 --peek 0x300004 --peek 0x300008 >"$work/dvd-profile.txt" || {
    cat "$work/dvd-profile.txt"; exit 1;
  }
for want in "peek_0x300000=0x4b4f5044" "peek_0x300004=0x00000000" "peek_0x300008=0x00000010"; do
  grep -q "^$want$" "$work/dvd-profile.txt" || {
    cat "$work/dvd-profile.txt"; echo "FAIL: small Xbox disc profile"; exit 1;
  }
done

HARNESS_VFS_READ_LIMIT=7 t "whole-phase DVD PIO: ${dvd_prefix:-native}" $h "$(path "$core")" "$(path "$work/sysdvdpio")" "${dvd_prefix}$(path "$work/disc.iso")" $vp \
  --frames 120 --strict --peek 0x300000 --peek 0x300004 --peek 0x30000c --peek 0x300010 --peek 0x300014 >"$work/dvd-pio.txt" || {
    cat "$work/dvd-pio.txt"; exit 1;
  }
for want in "peek_0x300000=0x4b4f5044" "peek_0x300004=0x00000000" "peek_0x30000c=0x00011200" "peek_0x300010=0x00000000" "peek_0x300014=0x00000005"; do
  grep -q "^$want$" "$work/dvd-pio.txt" || {
    cat "$work/dvd-pio.txt"; echo "FAIL: whole-phase DVD PIO"; exit 1;
  }
done

echo "== DVD reads by DMA: ${dvd_prefix:-native}"
HARNESS_VFS_READ_LIMIT=7 timeout 300 $h "$(path "$core")" "$(path "$work/sysv")" "${dvd_prefix}$(path "$work/disc.iso")" $vp \
  --frames 120 --strict --peek 0x300008 --peek 0x30000c --peek 0x300010 >"$work/dvd.txt"
grep -E "peek_" "$work/dvd.txt"
grep -E "peek_0x300008=0x00000000$" "$work/dvd.txt" >/dev/null &&
grep -E "peek_0x30000c=0x0002c800$" "$work/dvd.txt" >/dev/null || {
    echo "FAIL: the DVD reads: step $(grep peek_0x300008 "$work/dvd.txt"), first wrong word at $(grep peek_0x300010 "$work/dvd.txt")"; exit 1; }
done

# The pad, through the USB controller as the kernel reads it (rom/pad.c):
# the hubs found by their status-change reports, their ports reset, the
# pad polled on the periodic list. The harness holds Start and the left
# stick at (12000, -20000) from run 20: the setup is done (status 0),
# reports came, the last one has Start (XID wButtons bit 4) and nothing
# else, and the sticks: left (11460, 19100) with the 10% dead zone scaled
# out and Y the Xbox's way up, right its negative. The ROM sends the
# motors every 64th report (left ramping, right its complement), which
# reach the harness's rumble interface.
echo "== the pad over USB"
timeout 300 $h "$(path "$core")" "$(path "$work/sysp")" $vp --frames 300 --strict \
  --pad 20:3:1000 --stick 20:12000:-20000:1000 --peek 0x300008 --peek 0x30000c \
  --peek 0x300010 --peek 0x30001c --peek 0x300020 --peek 0x300028 >"$work/pad.txt"
grep -E "speed=|peek_|rumble_" "$work/pad.txt"
grep -E "peek_0x300008=0x00000000$" "$work/pad.txt" >/dev/null || {
    echo "FAIL: the pad's USB setup did not complete: $(grep peek_0x300008 "$work/pad.txt")"; exit 1; }
grep -E "peek_0x30000c=0x0000[0-9a-f]{4}$" "$work/pad.txt" | grep -v "=0x00000000$" >/dev/null || {
    echo "FAIL: no reports from the pad"; exit 1; }
grep -E "peek_0x300010=0x00101400$" "$work/pad.txt" >/dev/null || {
    echo "FAIL: the pad's report is not Start: $(grep peek_0x300010 "$work/pad.txt")"; exit 1; }
grep -E "peek_0x30001c=0x4a9c2cc4$" "$work/pad.txt" >/dev/null || {
    echo "FAIL: the left stick did not reach the pad: $(grep peek_0x30001c "$work/pad.txt")"; exit 1; }
grep -E "peek_0x300020=0xb564d33c$" "$work/pad.txt" >/dev/null || {
    echo "FAIL: the right stick did not reach the pad: $(grep peek_0x300020 "$work/pad.txt")"; exit 1; }
grep -E "rumble_calls=[1-9]" "$work/pad.txt" >/dev/null || {
    echo "FAIL: the pad's motors did not reach the frontend"; exit 1; }
# The USB controller's packet ownership must survive a rewind. Release Start
# after the final restore, so a stale pre-load report cannot pass this check.
t "USB input after repeated state load" $h "$(path "$core")" "$(path "$work/sysp")" $vp \
  --frames 300 --strict --save 100 --load 150 --load-again 220 --verify-load \
  --pad 20:3:220 --stick 20:12000:-20000:1000 --peek 0x300008 --peek 0x300010 >"$work/pad-state.txt"
for want in "peek_0x300008=0x00000000" "peek_0x300010=0x00001400"; do
  grep -q "^$want$" "$work/pad-state.txt" || {
    cat "$work/pad-state.txt"; echo "FAIL: USB input after state load"; exit 1;
  }
done

# Both sticks pushed fully up, RetroArch's -32768: the Xbox's way up is
# 32767 on both, not -32768 (a negation that wrapped, full down: Jet Set
# Radio Future turned round instead of running forward)

echo "== the pad over USB, sticks fully up"
timeout 300 $h "$(path "$core")" "$(path "$work/sysp")" $vp --frames 300 --strict \
  --stick 20:0:-32768:1000 --peek 0x30001c --peek 0x300020 >"$work/pad2.txt"
grep -E "peek_" "$work/pad2.txt"
grep -E "peek_0x30001c=0x7fff0000$" "$work/pad2.txt" >/dev/null || {
    echo "FAIL: the left stick fully up is not 32767: $(grep peek_0x30001c "$work/pad2.txt")"; exit 1; }
grep -E "peek_0x300020=0x7fff0000$" "$work/pad2.txt" >/dev/null || {
    echo "FAIL: the right stick fully up is not 32767: $(grep peek_0x300020 "$work/pad2.txt")"; exit 1; }

# The AC97 controller's PCM out (rom/aci.c): its samples are dropped, but
# how fast it takes them is the guest's to see. A second of guest time
# takes 96000 16-bit samples (48 kHz stereo), within one 10 ms audio tick
# (960), the buffer-complete status is set and the DMA has not halted.
echo "== the AC97 controller's DMA in guest time"
timeout 300 $h "$(path "$core")" "$(path "$work/sysa")" $vp --frames 200 --strict \
  --peek 0x300008 --peek 0x30000c --peek 0x300010 --peek 0x300014 >"$work/aci.txt"
grep -E "speed=|peek_" "$work/aci.txt"
grep -E "peek_0x300008=0x00000000$" "$work/aci.txt" >/dev/null || {
    echo "FAIL: the AC97 test did not finish: $(grep peek_0x300008 "$work/aci.txt")"; exit 1; }
n=$(( $(sed -n 's/^peek_0x30000c=//p' "$work/aci.txt") ))
[ "$n" -ge 95040 ] && [ "$n" -le 96960 ] || {
    echo "FAIL: AC97 took $n samples in a second of guest time, not 96000"; exit 1; }
sr=$(( $(sed -n 's/^peek_0x300010=//p' "$work/aci.txt") ))
[ $((sr & 8)) -ne 0 ] && [ $((sr & 1)) -eq 0 ] || {
    echo "FAIL: AC97 PCM out status $sr: no buffer completed, or halted"; exit 1; }

# The same across a state saved and loaded while it runs (save at 30,
# load at 60): the controller's position and pacing come back with the
# state. They were not saved, and after the load the DMA was half a second
# ahead of the guest: 143936 samples in its second, run off its last buffer.
echo "== the AC97 controller's DMA across save and load"
timeout 300 $h "$(path "$core")" "$(path "$work/sysa")" $vp --frames 200 --strict \
  --save 30 --load 60 --verify-load --peek 0x300008 --peek 0x30000c \
  --peek 0x300010 >"$work/aci-load.txt"
grep -E "load at|peek_" "$work/aci-load.txt"
grep -E "peek_0x300008=0x00000000$" "$work/aci-load.txt" >/dev/null || {
    echo "FAIL: the AC97 test did not finish after the load"; exit 1; }
n=$(( $(sed -n 's/^peek_0x30000c=//p' "$work/aci-load.txt") ))
[ "$n" -ge 95040 ] && [ "$n" -le 96960 ] || {
    echo "FAIL: AC97 took $n samples in a second across a load, not 96000"; exit 1; }
sr=$(( $(sed -n 's/^peek_0x300010=//p' "$work/aci-load.txt") ))
[ $((sr & 8)) -ne 0 ] && [ $((sr & 1)) -eq 0 ] || {
    echo "FAIL: AC97 PCM out status $sr after the load: halted"; exit 1; }

# Reuse the ACI system after its original firmware has finished its tests.
nasm -f bin -DACI_PAYLOAD -I"$here/rom/" -o "$work/sysa/parallel-xbox/Complex_4627v1.03.bin" "$here/rom/flash.asm"
aci_mixer_test() {
    source_name=$1
    set -- --peek 0x300008 --peek 0x30000c --peek 0x300018
    address=$((0x310000))
    while [ "$address" -lt $((0x310048)) ]; do
        set -- "$@" --peek "$address"
        address=$((address + 4))
    done
    timeout 300 $h "$(path "$core")" "$(path "$work/sysa")" --frames 96 \
        --opt "xemu_audio_source=$source_name" --wav "$(path "$work/$source_name.wav")" \
        "$@" >"$work/$source_name.log"
    python3 "$here/rom/check-aci-mixer.py" "$source_name" "$work/$source_name.wav" "$work/$source_name.log"
}
aci_mixer_test ac97_pcm
aci_mixer_test ac97_analog

# The hard disk (rom/hdd.c), both kinds of image: the raw xbox_hdd.img the
# core makes from the HDD it carries when there is none (8 GB, sparse),
# and an xbox_hdd.qcow2 (as standalone xemu and earlier builds have it),
# used as it is, without a copy. The guest writes 40 sectors past the
# partitions by DMA from two PRD entries, flushes, reads them back by DMA
# into three and one by PIO, and reads past the disk's end, which must
# fail: status 0, all 0x1480 words right, and the words are in the image
# where the sectors are (the qcow2's read by qemu-img, which must also find
# it clean). Each image twice: written, then used as it was left.
hdd_test() {
    sysdir=$1
    for pass in 1 2; do
        timeout 300 $h "$(path "$core")" "$(path "$sysdir")" $vp --frames 120 --strict \
          --peek 0x300008 --peek 0x30000c --peek 0x300010 >"$sysdir/hdd-rw$pass.txt" 2>&1
        grep -E "peek_|bundled" "$sysdir/hdd-rw$pass.txt"
        grep -E "peek_0x300008=0x00000000$" "$sysdir/hdd-rw$pass.txt" >/dev/null &&
        grep -E "peek_0x30000c=0x00001480$" "$sysdir/hdd-rw$pass.txt" >/dev/null || {
            echo "FAIL: the HDD's writes and reads: step $(grep peek_0x300008 "$sysdir/hdd-rw$pass.txt"), first wrong word at $(grep peek_0x300010 "$sysdir/hdd-rw$pass.txt")"; exit 1; }
    done
}
echo "== the HDD, a raw image the core makes: written and read by the guest"
img="$work/sysh/parallel-xbox/xbox_hdd.img"
rm -f "$work/sysh/parallel-xbox/xbox_hdd."*
hdd_test "$work/sysh"
grep "wrote the bundled one" "$work/sysh/hdd-rw1.txt" >/dev/null || {
    echo "FAIL: no HDD was made"; exit 1; }
if grep "wrote the bundled one" "$work/sysh/hdd-rw2.txt"; then
    echo "FAIL: the HDD was made again"; exit 1
fi
[ -f "$img" ] || { echo "FAIL: the new HDD is not a raw xbox_hdd.img"; exit 1; }
[ "$(wc -c < "$img")" -eq 8589934592 ] || {
    echo "FAIL: the raw HDD is $(wc -c < "$img") bytes, not 8 GB"; exit 1; }
words=$(od -An -tx4 -j 8588886016 -N 8 "$img" | tr -s ' ')
[ "$words" = " c8400000 c8400001" ] || {
    echo "FAIL: the guest's sectors are not in the raw image ($words)"; exit 1; }
case $core in
*.so)
    kb=$(du -k "$img" | cut -f1)
    echo "the raw HDD takes $kb KB on the disk"
    [ "$kb" -lt 65536 ] || { echo "FAIL: the raw HDD is not sparse ($kb KB)"; exit 1; }
    ;;
esac
echo "== the HDD, a qcow2 image: written and read by the guest in place"
mkdir -p "$work/sysq/parallel-xbox"
cp "$work/sysh/parallel-xbox/mcpx_1.0.bin" "$work/sysh/parallel-xbox/Complex_4627v1.03.bin" "$work/sysq/parallel-xbox/"
rm -f "$work/sysq/parallel-xbox/xbox_hdd."*
cp "$here/../../data/xbox_hdd.qcow2" "$work/sysq/parallel-xbox/xbox_hdd.qcow2"
hdd_test "$work/sysq"
[ ! -e "$work/sysq/parallel-xbox/xbox_hdd.img" ] || {
    echo "FAIL: the qcow2 HDD was copied to a raw one"; exit 1; }
if command -v qemu-img >/dev/null 2>&1; then
    qemu-img check "$work/sysq/parallel-xbox/xbox_hdd.qcow2" || {
        echo "FAIL: qemu-img check of the qcow2 HDD the guest wrote"; exit 1; }
    rm -f "$work/sysq/hdd.raw"
    qemu-img convert -O raw "$work/sysq/parallel-xbox/xbox_hdd.qcow2" "$work/sysq/hdd.raw"
    words=$(od -An -tx4 -j 8588886016 -N 8 "$work/sysq/hdd.raw" | tr -s ' ')
    rm -f "$work/sysq/hdd.raw"
    [ "$words" = " c8400000 c8400001" ] || {
        echo "FAIL: the guest's sectors are not in the qcow2 image ($words)"; exit 1; }
fi

# A session killed with the game running (a crash, the frontend killed).
# A session that did not close (the frontend killed, a crash) leaves the
# HDD's cache partitions as they are, whether the guest was writing them
# or not: nothing it wrote is lost, and a savestate goes on reading the
# cache its game built. They were emptied at the next load (against the
# qcow2 images of earlier builds, whose tables were written only at the
# close): Ninja Gaiden Black copies a level's data into its cache as it
# plays, through a movie too, and every state made before then showed a
# black screen at the game's next read of it, at every load after. The
# guest of rom/hdd.c built for the cache partitions (hdd-cache.inc) writes
# 40 sectors of X as it starts and then nothing; the harness ends on the
# spot after the run it is told (--die-after), nothing closed. Linux only,
# as it was.
case $core in
*.so)
    hdd="$work/syshc/parallel-xbox/xbox_hdd.img"
    x_words() { od -An -tx4 -j 1048576 -N 8 "$hdd" | tr -s ' '; }
    # a word put in Y by hand, which no guest here writes: 4 KB into it
    y_put() { printf 'NGBY' | dd of="$hdd" bs=1 seek=787353600 conv=notrunc 2>/dev/null; }
    y_word() { od -An -c -j 787353600 -N 4 "$hdd" | tr -d ' '; }
    for after in 300 1200; do
        echo "== a session killed $after frames after it wrote the HDD's caches, then the next load"
        rm -f "$work/syshc/parallel-xbox/xbox_hdd."*
        set +e
        timeout 300 $h "$(path "$core")" "$(path "$work/syshc")" $vp --frames 1000000 \
          --die-after $after >/dev/null 2>&1
        set -e
        [ "$(x_words)" = " 48480000 48480001" ] || {
            echo "FAIL: the guest's sectors are not in X ($(x_words))"; exit 1; }
        y_put
        printf w >"$hdd.open"   # (an earlier build's mark of a session cut off writing them)
        timeout 300 $h "$(path "$core")" "$(path "$work/syshc")" $vp --frames 1 >"$work/hdd.txt" 2>&1
        if grep "were emptied" "$work/hdd.txt"; then
            echo "FAIL: the caches were emptied after a session that did not close"; exit 1
        fi
        [ "$(y_word)" = NGBY ] || {
            echo "FAIL: a session that did not close lost what was in Y ($(y_word))"; exit 1; }
        [ ! -f "$hdd.open" ] || { echo "FAIL: an earlier build's session mark is left"; exit 1; }
    done
    ;;
esac

# The guest's time is its instructions, never the host's: a frame is the
# same work however fast the host runs it. The busy guest's RAM (its
# counter) after 120 frames is the same flat out and at 59.94 Hz.
echo "== busy guest: the same work flat out and paced"
timeout 300 $h "$(path "$core")" "$(path "$work/sysb")" $vp --frames 120 --strict \
  >"$work/flat.txt"
timeout 300 $h "$(path "$core")" "$(path "$work/sysb")" $vp --frames 120 --strict \
  --realtime >"$work/paced.txt"
flat=$(grep -o 'counter_0x300000=.*' "$work/flat.txt")
paced=$(grep -o 'counter_0x300000=.*' "$work/paced.txt")
echo "flat out: $flat"
echo "paced:    $paced"
if [ -z "$flat" ] || [ "$flat" != "$paced" ]; then
    echo "FAIL: the guest did different work in the same frames"
    exit 1
fi

# Every shader of the seed dictionary through the GLSL to SPIR-V compiler
# (seedshaders.c): what a generator writes for any state a game is known
# to meet, the compiler takes. Built from the core's own objects, so only
# where the core was built here. Reuse the core's platform and run a
# cross-compiled Windows helper under Wine, just like the harness.
if [ -f "$here/../../hw/xbox/nv2a/pgraph/spv/glslc.o" ]; then
    echo "== seed dictionary shaders"
    seedshaders_run() {
        case $core in
        *.dll)
            case $(uname -s) in
            MINGW*|MSYS*)
                make -s -C "$here/../.." platform=win seedshaders
                "$here/seedshaders.exe" "$(path "$here/../../data/shader_seeds.bin")"
                ;;
            *)
                make -s -C "$here/../.." platform=win \
                    CROSS_PREFIX="${CROSS_PREFIX:-x86_64-w64-mingw32-}" seedshaders
                wine "$here/seedshaders.exe" "$(path "$here/../../data/shader_seeds.bin")"
                ;;
            esac
            ;;
        *)
            make -s -C "$here/../.." seedshaders
            "$here/seedshaders" "$here/../../data/shader_seeds.bin"
            ;;
        esac
    }
    seedshaders_run >"$work/seedshaders.txt"
    tail -1 "$work/seedshaders.txt"
    case $core in
    *.dll)
        # The Direct3D 9 shaders of the same states to a device: created,
        # and drawn with once so the driver compiles them
        # (test-sm3-device.c). Wine's takes any length; Windows' counts
        # those longer than the card's limit.
        echo "== seed dictionary shaders on a Direct3D 9 device"
        case $(uname -s) in
        MINGW*|MSYS*) sm3cc=${CC:-gcc}; sm3run= ;;
        *) sm3cc=${HARNESS_CC:-x86_64-w64-mingw32-gcc}; sm3run=wine ;;
        esac
        rm -rf "$work/sm3"
        mkdir -p "$work/sm3"
        $sm3run "$here/seedshaders.exe" "$(path "$here/../../data/shader_seeds.bin")" \
            "$(path "$work/sm3")" sm3 >/dev/null
        $sm3cc -O1 -Wall -Werror -o "$work/bin/sm3device.exe" \
            "$here/test-sm3-device.c" -ld3d9 -static
        set +e
        $sm3run "$work/bin/sm3device.exe" "$(path "$work/sm3")" >"$work/sm3device.txt" 2>&1
        r=$?
        set -e
        case $r in
        0) grep -E "^the device|^sm3 on" "$work/sm3device.txt" ;;
        3) echo "no Direct3D 9 device with shader model 3: skipped" ;;
        *) grep -E "REFUSED|NOT DRAWN|^sm3 on|^no " "$work/sm3device.txt" | head -20
           echo "FAIL: Direct3D 9 refuses shaders"; exit 1 ;;
        esac
        ;;
    esac
fi

# The DSP JIT against the interpreter on the test ROM's GP program
# (dspdiff.c): the whole DSP state the same after every frame, from
# random memory around it. Built from the core's sources here; nothing
# to compare where the host has no JIT.
echo "== DSP JIT against the interpreter"
make -s -C "$here/../.." dspdiff
set +e
"$here/dspdiff" --frames 60 --x 0=16 --seed 1 "$here/rom/gp.inc" && \
"$here/dspdiff" --frames 60 --x 0=16 --seed 2 "$here/rom/gp.inc"
rc=$?
set -e
if [ $rc = 2 ]; then echo "no JIT on this host"; elif [ $rc != 0 ]; then exit 1; fi

# APU DSP Emulation on, the GP DSP running a program of 16 x 4096 MACs a
# 32-sample frame (rom/gp.a56) that hands the tone on unchanged: the tone
# comes out of the GP whole, on the interpreter and on the JIT. The time the
# emulator thread spends in the DSP is not the guest's: when it was, a frame
# that took longer than its 0.67 ms made more of them due than it finished,
# and the interpreter fell to a frame a second.
dsp="--opt xemu_use_dsp=enabled"
t "GP DSP, interpreter" $h "$(path "$core")" "$(path "$work/sysd")" --frames 120 --strict \
  --min-speed 0.15 $dsp --opt xemu_dsp_jit=disabled --wav "$(path "$work/dspi.wav")"
"$work/bin/sinecheck" "$work/dspi.wav" --frames 96096 --peak 16385
t "GP DSP, JIT" $h "$(path "$core")" "$(path "$work/sysd")" --frames 600 --strict \
  $dsp --opt xemu_dsp_jit=enabled --wav "$(path "$work/dspj.wav")"
"$work/bin/sinecheck" "$work/dspj.wav" --frames 480480 --peak 16385
t "GP DSP, JIT: save, load, reset" $h "$(path "$core")" "$(path "$work/sysd")" --frames 600 \
  --strict $dsp --opt xemu_dsp_jit=enabled --save 200 --load 350 \
  --verify-load --reset 450

# The CPU writing and reading the GP's memory while its frames run
# (flash.asm -DGPWRITE): every word read back is the one written, through
# the DSPs' thread's write queue, and the tone goes on whole.
t "GP DSP, JIT, guest writes" $h "$(path "$core")" "$(path "$work/sysw")" --frames 120 --strict \
  $dsp --opt xemu_dsp_jit=enabled --wav "$(path "$work/dspw.wav")"
"$work/bin/sinecheck" "$work/dspw.wav" --frames 96096 --peak 16385

# The EP DSP's output (rom/ep.a56), which the core sinks to the frontend:
# its 256 samples a run go into the frontend's queue as the EP's DMA
# writes them. The audio is one unbroken ramp, every 16-bit sample the one
# before plus one, on the interpreter and the JIT, and through a reset
# (the EP's eight frames start again mid-run: the queue used to repeat 385
# samples there).
t "EP DSP, interpreter" $h "$(path "$core")" "$(path "$work/syse")" --frames 300 --strict \
  $dsp --opt xemu_dsp_jit=disabled --wav "$(path "$work/epi.wav")"
"$work/bin/rampcheck" "$work/epi.wav" --min 400000
t "EP DSP, JIT, through a reset" $h "$(path "$core")" "$(path "$work/syse")" --frames 300 --strict \
  $dsp --opt xemu_dsp_jit=enabled --reset 150 --wav "$(path "$work/epj.wav")"
"$work/bin/rampcheck" "$work/epj.wav" --min 400000

# Host volume integration: the EP ramp covers every S16 value. Compare
# captured output against exact decimal attenuation, including both signs,
# mute, and the actual option curve's Q16 gains (20/40/60/80 percent).
for jit in disabled enabled; do
  reference="$work/ep-volume-$jit-100.wav"
  t "EP volume reference, $jit" $h "$(path "$core")" "$(path "$work/syse")" \
    --frames 120 --strict $dsp --opt xemu_dsp_jit=$jit \
    --opt xemu_audio_volume=100 --wav "$(path "$reference")"
  for setting in 0:0 20:825 40:5430 60:16347 80:35731; do
    volume=${setting%:*}; gain=${setting#*:}
    capture="$work/ep-volume-$jit-$volume.wav"
    t "EP volume $volume percent, $jit" $h "$(path "$core")" "$(path "$work/syse")" \
      --frames 120 --strict $dsp --opt xemu_dsp_jit=$jit \
      --opt xemu_audio_volume=$volume --wav "$(path "$capture")"
    python3 "$here/test-audio-volume-wav.py" "$reference" "$capture" "$gain" --all-s16
  done
  # GP output applies gain directly; EP applies it while committing DMA.
  reference="$work/dspi.wav"
  if [ "$jit" = enabled ]; then
    reference="$work/gp-volume-enabled-100.wav"
    t "GP volume reference, JIT" $h "$(path "$core")" "$(path "$work/sysd")" \
      --frames 120 --strict $dsp --opt xemu_dsp_jit=enabled \
      --opt xemu_audio_volume=100 --wav "$(path "$reference")"
  fi
  capture="$work/gp-volume-$jit-40.wav"
  t "GP volume 40 percent, $jit" $h "$(path "$core")" "$(path "$work/sysd")" \
    --frames 120 --strict $dsp --opt xemu_dsp_jit=$jit \
    --opt xemu_audio_volume=40 --wav "$(path "$capture")"
  python3 "$here/test-audio-volume-wav.py" "$reference" "$capture" 5430
done

# Run-Ahead: after every run a save, hidden runs and a load, as RetroArch
# does. The sound has to be exactly the sound without it: the state carries
# the samples queued, the APU's engine phase, the voices' resamplers and
# the frame loop's grid. Before, every load cleared the queue to its
# preroll and restarted the voices, and the run after it played two
# frames' worth of the guest's time: the tone broke 24278 times.
echo "== Run-Ahead: the sound the same as without it"
timeout 300 $h "$(path "$core")" "$(path "$work/sys")" $vp --frames 200 --strict \
  --wav "$(path "$work/ra0.wav")" >/dev/null
for n in 1 2; do
  t "Run-Ahead $n" $h "$(path "$core")" "$(path "$work/sys")" $vp --frames 200 --strict \
    --runahead $n --wav "$(path "$work/ra$n.wav")"
  "$work/bin/sinecheck" "$work/ra$n.wav" --frames 160160
  cmp "$work/ra0.wav" "$work/ra$n.wav" || {
    echo "FAIL: the sound with Run-Ahead $n is not the sound without it"; exit 1; }
done
timeout 300 $h "$(path "$core")" "$(path "$work/sysd")" $dsp --opt xemu_dsp_jit=enabled \
  --frames 150 --strict --wav "$(path "$work/rad0.wav")" >/dev/null
t "Run-Ahead 1, GP DSP" $h "$(path "$core")" "$(path "$work/sysd")" $dsp --opt xemu_dsp_jit=enabled \
  --frames 150 --strict --runahead 1 --wav "$(path "$work/rad1.wav")"
cmp "$work/rad0.wav" "$work/rad1.wav" || {
  echo "FAIL: the GP DSP's sound with Run-Ahead is not the sound without it"; exit 1; }

# EP DMA commits eight engine frames at once, including queued-ahead state.
timeout 300 $h "$(path "$core")" "$(path "$work/syse")" $dsp --opt xemu_dsp_jit=enabled \
  --frames 150 --strict --wav "$(path "$work/rae0.wav")" >/dev/null
t "Run-Ahead 1, EP DSP" $h "$(path "$core")" "$(path "$work/syse")" $dsp --opt xemu_dsp_jit=enabled \
  --frames 150 --strict --runahead 1 --wav "$(path "$work/rae1.wav")"
"$work/bin/rampcheck" "$work/rae1.wav" --min 200000
cmp "$work/rae0.wav" "$work/rae1.wav" || {
    echo "FAIL: the EP DSP's sound with Run-Ahead is not the sound without it"; exit 1; }

# The main loop's step (util/main-loop.c, core owner) runs the bottom halves and
# timers straight: no GLib main context and no poll. Before, every pass of
# the frame loop polled, about 30 ppoll a frame (8651 in 300 frames of the
# busy ROM). Over 300 frames of the busy and the display ROM the core polls
# at its start only. Linux, the Linux core: with strace (the Windows core
# under wine would count wine's own polls).
if command -v strace >/dev/null 2>&1 && [ "$(uname -s)" = Linux ] &&
   [ "${core##*.}" = so ]; then
  for rom in sysb sysg; do
    echo "== the main loop, $rom: no poll a frame"
    timeout 300 strace -f -c -e trace=poll,ppoll,select,pselect6,epoll_wait,epoll_pwait \
      -o "$work/polls-$rom.txt" $h "$(path "$core")" "$(path "$work/$rom")" $vp --frames 300 \
      >/dev/null
    n=$(awk '$NF ~ /^(poll|ppoll|select|pselect6|epoll_wait|epoll_pwait)$/ {s += $4} END {print s+0}' "$work/polls-$rom.txt")
    echo "polls: $n"
    [ "$n" -le 30 ] || { echo "FAIL: the core polled $n times in 300 frames"; exit 1; }
  done
fi

# Savestates are the whole machine in the frontend's buffer: right after a
# load the guest's RAM is byte for byte what it was at the save, in the same
# process and in another one (the busy ROM's RAM changes every frame).
t "save, load: busy guest" $h "$(path "$core")" "$(path "$work/sysb")" $vp --frames 400 --strict \
  --save 200 --load 399 --verify-load --state-out "$(path "$work/busy.state")"
t "the sections of the state are those of older ones" \
  python3 "$here/test-state-sections.py" "$work/busy.state"
t "load in another process" $h "$(path "$core")" "$(path "$work/sysb")" $vp --frames 100 --strict \
  --load 50 --state-in "$(path "$work/busy.state")" --verify-load

# ... and before the first frame, as a frontend that loads the last state by
# itself does
set +e
$h "$(path "$core")" "$(path "$work/sysb")" $vp --vulkan --opt xemu_renderer=vulkan \
  --frames 60 --strict --load 0 --state-in "$(path "$work/busy.state")" \
  --verify-load >"$work/load_first.txt" 2>&1
r=$?
set -e
case $r in
0) echo "load before the first frame: ok" ;;
3) echo "no Vulkan device: load before the first frame not tested" ;;
*) tail -5 "$work/load_first.txt"; echo "FAIL: load before the first frame"; exit 1 ;;
esac

# Savestate, load and reset between frames.
t "save, load, reset" $h "$(path "$core")" "$(path "$work/sys")" $vp --frames 900 --strict \
  --save 200 --load 500 --reset 700

echo "all passed"
