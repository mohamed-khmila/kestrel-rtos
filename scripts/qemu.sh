#!/usr/bin/env bash
# Run one Kestrel image on QEMU's emulated LM3S6965 (Cortex-M3).
# The image ends the run itself through semihosting; the exit status of
# this script is the image's verdict (0 = pass).
set -euo pipefail
elf="$1"
timeout_s="${QEMU_TIMEOUT:-30}"
exec timeout "$timeout_s" "${QEMU:-qemu-system-arm}" \
    -M lm3s6965evb -nographic -monitor none -serial stdio \
    -semihosting-config enable=on,target=native \
    -kernel "$elf"
