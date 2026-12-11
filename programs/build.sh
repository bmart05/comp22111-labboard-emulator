#!/usr/bin/env bash
# Assemble every program with Bennett's riscasm and check the instruction subset.
#   ./build.sh            all programs
#   ./build.sh synth      just synth.s
set -euo pipefail
cd "$(dirname "$0")"
RISCASM=${RISCASM:-/opt/bennett/bin/Utils/linux/riscv/riscasm}
progs=("$@")
[[ ${#progs[@]} -eq 0 ]] && progs=(synth snake pong g2048)
for p in "${progs[@]}"; do
    [[ -f "$p.s" ]] || continue
    out=$("$RISCASM" -lk "$p.kmd" "$p.s" 2>&1) || { echo "$out"; exit 1; }
    if ! grep -q "Complete" <<<"$out" || grep -qi "error" <<<"$out"; then echo "$out"; exit 1; fi
    printf '%-8s ' "$p"
    python3 tools/check_isa.py "$p.kmd"
done
