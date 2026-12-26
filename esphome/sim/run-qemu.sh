#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

# Build the emulation firmware and run it in Espressif QEMU.
#
#   ./run-qemu.sh            build (if needed) and run; web interface: http://localhost:8080/setup
#   ./run-qemu.sh --debug    wait for GDB on localhost:1234 before starting the CPU
#   ./run-qemu.sh --reset    start with an erased flash (forget the settings made in the web UI)
#   ./run-qemu.sh --no-build run the last build
#
# Environment: HTTP_PORT (8080), API_PORT (6053: the ESPHome API, e.g. for Home Assistant), GDB_PORT (1234),
#              QEMU_EXTRA (additional QEMU arguments)
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
CONFIG="$HERE/ai-on-the-edge-qemu.yaml"
NAME="ai-meter-qemu"
HTTP_PORT="${HTTP_PORT:-8080}"
API_PORT="${API_PORT:-6053}"
GDB_PORT="${GDB_PORT:-1234}"
STATE_DIR="$HERE/.qemu"
FLASH="$STATE_DIR/flash.bin"
FLASH_SIZE=$((4 * 1024 * 1024))

build=1
debug=0
reset=0
for arg in "$@"; do
  case "$arg" in
    --debug) debug=1 ;;
    --reset) reset=1 ;;
    --no-build) build=0 ;;
    -h|--help) sed -n '2,10p' "$0"; exit 0 ;;
    *) echo "unknown argument: $arg" >&2; exit 2 ;;
  esac
done

command -v qemu-system-xtensa >/dev/null || { echo "qemu-system-xtensa not found (use the dev container)" >&2; exit 1; }

# Build output in .build/<name> of the repository (as in the dev container)
export ESPHOME_BUILD_PATH="${ESPHOME_BUILD_PATH:-$(cd "$HERE/../.." && pwd)/.build}"

if [[ $build -eq 1 ]]; then
  (cd "$HERE" && esphome compile "$CONFIG")
fi

BUILD_DIR="$ESPHOME_BUILD_PATH/$NAME/build"
[[ -f "$BUILD_DIR/flasher_args.json" ]] || { echo "No build found in $BUILD_DIR" >&2; exit 1; }

mkdir -p "$STATE_DIR"
# a changed partition table moves the partitions: the old flash content does not fit any more
PT_SUM="$(sha256sum "$BUILD_DIR/partition_table/partition-table.bin" | cut -d' ' -f1)"
if [[ -f "$FLASH" && "$(cat "$STATE_DIR/partition-table.sha256" 2>/dev/null)" != "$PT_SUM" ]]; then
  echo "Partition table changed: starting with an erased flash"
  reset=1
fi
echo "$PT_SUM" > "$STATE_DIR/partition-table.sha256"
if [[ $reset -eq 1 || ! -f "$FLASH" ]]; then
  # erased flash is 0xFF
  python3 -I -c "import sys; open(sys.argv[1], 'wb').write(b'\xff' * int(sys.argv[2]))" "$FLASH" "$FLASH_SIZE"
fi

# Write bootloader, partition table, OTA data and app at their offsets. The NVS partition is not
# touched, so the configuration made in the web interface survives a rebuild.
python3 -I - "$BUILD_DIR" "$FLASH" <<'PY'
import json, sys
from pathlib import Path
build, flash = Path(sys.argv[1]), sys.argv[2]
args = json.loads((build / "flasher_args.json").read_text())
with open(flash, "r+b") as f:
    for offset, name in args["flash_files"].items():
        data = (build / name).read_bytes()
        f.seek(int(offset, 16))
        f.write(data)
        print(f"  {offset:>8}  {name} ({len(data)} bytes)")
PY
cp "$BUILD_DIR/firmware.elf" "$STATE_DIR/firmware.elf"

QEMU_ARGS=(
  -nographic
  -machine esp32
  -m 4M                                   # PSRAM
  -drive "file=$FLASH,if=mtd,format=raw"
  -nic "user,model=open_eth,hostfwd=tcp::${HTTP_PORT}-:80,hostfwd=tcp::${API_PORT}-:6053"
  -global driver=timer.esp32.timg,property=wdt_disable,value=true
  -serial mon:stdio
)
if [[ $debug -eq 1 ]]; then
  QEMU_ARGS+=(-gdb "tcp::${GDB_PORT}" -S)
  echo "Waiting for GDB on localhost:${GDB_PORT} (ELF: $STATE_DIR/firmware.elf)"
fi

echo "Web interface: http://localhost:${HTTP_PORT}/setup   (quit QEMU: Ctrl-A X)"
# shellcheck disable=SC2086
exec qemu-system-xtensa "${QEMU_ARGS[@]}" ${QEMU_EXTRA:-}
