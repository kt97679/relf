#!/bin/sh
# tools/cross-check.sh [--all] - the C engine and its runtime
# (engine/cv8.c, engine/rt-linux.c) compiled for 32-bit ARM, in Thumb-2 and
# in A32, for AArch64 and for RISC-V 64, made a shell of its own with the
# same images x86 runs, and tests/shell/run-lines run on each under
# qemu-user (Iteration 1008), then rill3's suite on the bare engine (1012);
# --all runs the shell's whole suite, an hour or so. A machine whose compiler or emulator is missing is skipped. On
# Debian and Ubuntu the four are
#   apt install qemu-user gcc-arm-linux-gnueabihf gcc-aarch64-linux-gnu \
#       gcc-riscv64-linux-gnu        (and libc6-dev-*-cross, their headers)
# - which take gcc-multilib away, and with it the /usr/include/asm that
# `cc -m32` wants: ln -s x86_64-linux-gnu/asm /usr/include/asm brings it back.
# What the emulator cannot tell: speed, and the real kernel's signal frames.
cd "$(dirname "$0")/.." || exit 2
suite=run-lines; [ "${1-}" = --all ] && suite=run-all
work=$(mktemp -d "${TMPDIR:-/tmp}/cross.XXXXXX") || exit 2
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
flags='-O2 -Wall -static -no-pie -nostdlib -fno-stack-protector -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0
    -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -Wl,--gc-sections
    -Wl,-z,norelro -Wl,-z,common-page-size=16 -fno-ident
    -s -Wl,-z,noseparate-code -Wl,--build-id=none'
failed=0
while read -r name cc emulator image own; do
    if ! command -v "$cc" > /dev/null || ! command -v "$emulator" > /dev/null; then
        echo "cross: $name skipped - no $cc or no $emulator here"; continue
    fi
    # shellcheck disable=SC2086
    if ! "$cc" $flags $own -o "$work/$name" engine/cv8.c engine/rt-linux.c -lgcc; then
        echo "cross: $name does not compile"; failed=1; continue
    fi
    sh tools/embed.sh "$work/$name" "$image" "$work/$name.shell"
    printf '#!/bin/sh\nexec %s %s "$@"\n' "$(command -v "$emulator")" "$work/$name.shell" > "$work/$name.sh"
    chmod +x "$work/$name.sh"
    out=$(THIS_SH=$work/$name.sh "tests/shell/$suite" 2>&1 < /dev/null) || { failed=1; echo "$out" | grep -v ' 0 failed'; }
    echo "cross: $name, an engine of $(wc -c < "$work/$name") bytes: $(echo "$out" | tail -1)"
    printf '#!/bin/sh\nexec %s %s "$@"\n' "$(command -v "$emulator")" "$work/$name" > "$work/$name.engine"
    chmod +x "$work/$name.engine"
    case $image in *32*) w=32 ;; *) w=64 ;; esac
    out=$(CM_ENGINE=$work/$name.engine CM_BUILDER=./relf$w CM_WIDTH=$w sh tests/cm/run 2>&1 < /dev/null) || { failed=1; echo "$out" | head -40; }
    echo "cross: $name, rill3: $(echo "$out" | tail -1)"
done <<'LIST'
armv7-thumb arm-linux-gnueabihf-gcc qemu-arm kernel32-shell.img -mthumb -D_FILE_OFFSET_BITS=64 -U_TIME_BITS
armv7-arm arm-linux-gnueabihf-gcc qemu-arm kernel32-shell.img -marm -D_FILE_OFFSET_BITS=64 -U_TIME_BITS
aarch64 aarch64-linux-gnu-gcc qemu-aarch64 kernel64-shell.img
riscv64 riscv64-linux-gnu-gcc qemu-riscv64 kernel64-shell.img
LIST
exit $failed
