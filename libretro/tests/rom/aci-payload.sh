#!/bin/sh
# Builds aci-payload.inc from aci-payload.c: freestanding 32-bit code linked at ACI_BASE in
# the flash (flash.asm puts it there with -DACI_PAYLOAD), as bytes, with the entry
# point's address. Needs a gcc that takes -m32 and GNU ld; the result is
# committed, so the tests do not.
set -e
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
base=0xFFF20000
rate=48000
if [ -n "$PO_RATE" ]; then rate=$PO_RATE; fi
case "$rate" in
    8000|11025|16000|22050|24000|32000|44100|48000) ;;
    *) echo "Unsupported PCM test rate: $rate" >&2; exit 1 ;;
esac
output="$here/aci-payload.inc"
if [ "$#" -gt 0 ]; then output=$1; fi
gcc -m32 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
    -mno-sse -mno-mmx -O2 -Wall -DPO_RATE="$rate" -c -o "$work/aci.o" "$here/aci-payload.c"
ld -m elf_i386 -Ttext=$base -e aci_payload_main -o "$work/aci.elf" "$work/aci.o"
entry=$(nm "$work/aci.elf" | awk '$3 == "aci_payload_main" { print $1 }')
objcopy -O binary -j .text -j .rodata -j .data "$work/aci.elf" "$work/aci.bin"
{
    echo "; aci-payload.c built by aci-payload.sh: 32-bit code at $base, entered at aci_payload_main;"
    echo "; included at the top of flash.asm, which lays the bytes out with aci_bytes"
    echo "%define ACI_BASE $base"
    echo "%define ACI_ENTRY 0x$entry"
    echo "%macro aci_bytes 0"
    od -An -v -tx1 "$work/aci.bin" | sed 's/^ *//; s/ *$//; s/ /, 0x/g; s/^/        db 0x/'
    echo "%endmacro"
} > "$output"
rm -rf "$work"
echo "$output: $(wc -c < "$output") bytes, rate $rate, entry 0x$entry"
