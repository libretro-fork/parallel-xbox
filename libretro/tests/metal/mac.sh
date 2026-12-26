#!/bin/sh
# The core's Metal renderer on a Mac's own Metal, with the GPU test ROM:
#
#   libretro/tests/metal/mac.sh <core> <harness> <system directory> <work>
#
# HARNESS_METAL is the library of mtlhost.c, HARNESS_LIBS where libepoxy is. (With mtlsim.c's, on Linux, the
# script tries itself.) What Metal refused, a picture that is not as it has to
# be and a renderer that is not Metal are written as annotations of a GitHub
# run; the exit is 1 for any of them, 77 where there is no Metal.
here=$(cd "$(dirname "$0")" && pwd)
core=$1
harness=$2
sys=$3
work=$4
bad=0
mkdir -p "$work"
export XEMU_D3D12_HOLD_GUEST=1
# (macOS starts /bin/sh without DYLD_LIBRARY_PATH: it has to be set in here)
[ -n "$HARNESS_LIBS" ] && export DYLD_LIBRARY_PATH="$HARNESS_LIBS"

# try <name> <"values wanted"> <the harness's arguments>
try() {
    name=$1
    wanted=$2
    shift 2
    log="$work/$(echo "$name" | tr ' ' _).txt"
    echo "== $name"
    "$harness" "$core" "$sys" --opt xemu_use_dsp=disabled --metal "$@" >"$log" 2>&1
    rc=$?
    if grep -q "^harness: no Metal device" "$log"; then
        echo "::warning::no Metal device on this runner: UNQUALIFIED"
        exit 77
    fi
    # (each a line of its own, so that the annotations have it)
    echo >>"$log"
    [ $rc = 0 ] || echo "FAIL: $name: the harness ended with $rc: $(grep -v '^$' "$log" | tail -n 3 | cut -c1-300 | tr '\n' '|')" >>"$log"
    grep -q "Using Metal HW rendering" "$log" ||
        echo "FAIL: $name: the core did not take the Metal renderer: $(grep -i 'render\|metal' "$log" | head -n 5 | cut -c1-300 | tr '\n' '|')" >>"$log"
    grep -q "Metal: first frame handed over" "$log" ||
        echo "FAIL: $name: no frame came from the Metal renderer" >>"$log"
    for want in $wanted; do
        grep -q "^$want$" "$log" ||
            echo "FAIL: $name: $want expected, $(grep "^${want%%=*}=" "$log" || echo none)" >>"$log"
    done
    grep "nv2a: metal: \|^FAIL\|^harness: \|^metal: " "$log" | cut -c1-300
    python3 "$here/annotate.py" "Metal renderer: $name" "$log" >"$log.said"
    if [ -s "$log.said" ]; then
        cat "$log.said"
        bad=1
    fi
}

display="pixel_10=0xff0000 pixel_45=0x00ff00 pixel_130_4_20=0x0000ff
    pixel_130_320_100=0xff0000 pixel_130_320_350=0x00ff00 pixel_145_4_20=0xffff00
    pixel_165_320_120=0x00ffff pixel_180=0x00ff00 pixel_240_320_120=0x00ffff
    pixel_345_320_100=0xff0000 pixel_390_320_316=0x00ff00 pixel_436_320_120=0x800080
    pixel_150_639_479=0x00ffff peek_0x300014=0xffff0000 peek_0x300024=0x00000000
    peek_0x30002c=0x12345678 peek_0x300034=0xaabbcc55 peek_0x300038=0x00000000"
at="--pixel 10 --pixel 45 --pixel 130:4:20 --pixel 130:320:100 --pixel 130:320:350
    --pixel 145:4:20 --pixel 165:320:120 --pixel 180 --pixel 240:320:120
    --pixel 345:320:100 --pixel 390:320:316 --pixel 436:320:120 --pixel 150:639:479
    --peek 0x300014 --peek 0x300024 --peek 0x30002c --peek 0x300034 --peek 0x300038"

try "Auto" "pixel_25=0xff0000" --frames 60 --strict --pixel 25
# shellcheck disable=SC2086
try "display" "$display" --opt xemu_renderer=metal --frames 485 --strict $at
# every pipeline state the ROM comes to
try "all of the ROM" "pixel_690=0xff0000 pixel_770=0x001cff pixel_1050=0xffffff pixel_1230=0xff1b82" \
    --opt xemu_renderer=metal --opt xemu_memory=64 --strict --frames 5880 \
    --pixel 690 --pixel 770 --pixel 1050 --pixel 1230
# Metal's own checks of what it is asked, which say more than a refusal
MTL_DEBUG_LAYER=1
export MTL_DEBUG_LAYER
# shellcheck disable=SC2086
try "display with validation" "$display" --opt xemu_renderer=metal --frames 485 --strict $at
exit $bad
