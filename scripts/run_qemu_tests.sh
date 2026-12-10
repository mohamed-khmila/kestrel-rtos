#!/usr/bin/env bash
# Run every test image under QEMU and summarise.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
pass=0
fail=0
for elf in "$@"; do
    name="$(basename "$elf" .elf)"
    if out="$("$here/qemu.sh" "$elf" 2>&1)"; then
        echo "[PASS] $name"
        pass=$((pass + 1))
    else
        echo "[FAIL] $name"
        echo "$out" | sed 's/^/    /'
        fail=$((fail + 1))
    fi
done
echo
echo "QEMU: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
