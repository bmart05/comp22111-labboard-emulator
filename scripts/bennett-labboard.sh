#!/usr/bin/env bash
# Start Bennett (RISC-V "Emulator" target) talking to the lab board emulator
# instead of its built-in riscvemu.
#
# /opt/bennett is root-owned and left untouched. Bennett runs
# ./Utils/linux/riscv/riscvemu relative to its working directory, so we build
# an overlay directory of symlinks to /opt/bennett/bin in which only riscvemu
# is swapped for our shim, and start Bennett from there.
#
# If the emulator window is open, the shim connects Bennett to it; otherwise
# the shim starts a windowless emulator on Bennett's stdin/stdout.
# --setup-only builds the overlay without starting Bennett.
set -euo pipefail

BENNETT=${BENNETT_DIR:-/opt/bennett/bin}
HERE=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
SHIM=${LABBOARD_SHIM:-$HERE/build/riscvemu-shim}
OVERLAY=${XDG_DATA_HOME:-$HOME/.local/share}/labboard/bennett

[[ -x "$SHIM" ]] || { echo "build the emulator first: $SHIM not found" >&2; exit 1; }
[[ -d "$BENNETT" ]] || { echo "Bennett not found at $BENNETT" >&2; exit 1; }

# Mirror $1 into $2 as symlinks, descending only along the path to riscvemu.
mirror() {
    local src=$1 dst=$2 keep=$3   # keep = name of the child to descend into ("" = none)
    mkdir -p "$dst"
    for entry in "$src"/* "$src"/.[!.]*; do
        [[ -e "$entry" ]] || continue
        local name=${entry##*/}
        [[ "$name" == "$keep" ]] && continue
        ln -sfn "$entry" "$dst/$name"
    done
}

rm -rf "$OVERLAY"
mirror "$BENNETT"                     "$OVERLAY"                     Utils
mirror "$BENNETT/Utils"               "$OVERLAY/Utils"               linux
mirror "$BENNETT/Utils/linux"         "$OVERLAY/Utils/linux"         riscv
mirror "$BENNETT/Utils/linux/riscv"   "$OVERLAY/Utils/linux/riscv"   riscvemu
ln -sfn "$SHIM" "$OVERLAY/Utils/linux/riscv/riscvemu"

[[ "${1:-}" == "--setup-only" ]] && { echo "overlay ready: $OVERLAY"; exit 0; }

cd "$OVERLAY"
# Same arguments as /opt/bennett/bin/start_bennett_151.
exec ./bennett -m "RISCV" module -s 0 "$@"
