#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

# Finds the USB serial port of the ESP32 (ESP32-CAM-MB, USB-UART adapter, ESP32 with native USB) and
# prints it, for the flash/log tasks:   esphome run ... --device "$(tools/serial-port.sh)"
#
#   tools/serial-port.sh          print the port (the first one of a known ESP32 adapter)
#   tools/serial-port.sh --list   list all USB serial ports with their adapter
#
# ESP_PORT=/dev/ttyUSB1 selects a port explicitly.
# In the dev container the host's adapters are visible in /sys, but a device plugged in after the
# container started has no /dev node yet: it is created here (sudo mknod), which the cgroup rules in
# .devcontainer/devcontainer.json allow.
set -euo pipefail

SYS="${AIOTE_SYSFS:-/sys}"   # test hooks
DEV="${AIOTE_DEV:-/dev}"

# USB vendor:product -> name; vendors of ESP32 boards and adapters are preferred
known_name() {
  case "$1" in
    1a86:7523) echo "CH340 (ESP32-CAM-MB)" ;;
    1a86:55d4|1a86:55d3) echo "CH9102 / CH343" ;;
    1a86:*) echo "WCH USB serial" ;;
    10c4:ea60) echo "CP210x" ;;
    10c4:*) echo "Silicon Labs USB serial" ;;
    0403:6010) echo "FTDI FT2232 (ESP-Prog UART)" ;;
    0403:*) echo "FTDI USB serial" ;;
    303a:*) echo "Espressif native USB" ;;
    *) return 1 ;;
  esac
}

usb_id() {  # vendor:product of the USB device a tty belongs to
  local d
  d="$(readlink -f "$SYS/class/tty/$1/device" 2>/dev/null)" || return 1
  while [[ -n "$d" && "$d" != "/" && "$d" != "$SYS" ]]; do
    if [[ -f "$d/idVendor" ]]; then
      echo "$(cat "$d/idVendor"):$(cat "$d/idProduct")"
      return 0
    fi
    d="$(dirname "$d")"
  done
  return 1
}

ensure_node() {  # create /dev/<tty> if only sysfs knows it (hot-plugged in the container)
  local n="$1" majmin
  [[ -e "$DEV/$n" ]] && return 0
  majmin="$(cat "$SYS/class/tty/$n/dev" 2>/dev/null)" || return 1
  sudo -n mknod -m 0666 "$DEV/$n" c "${majmin%%:*}" "${majmin##*:}" 2>/dev/null || return 1
}

ports_known=() ports_other=()
descr=()
shopt -s nullglob
for p in "$SYS"/class/tty/ttyUSB* "$SYS"/class/tty/ttyACM*; do
  n="$(basename "$p")"
  id="$(usb_id "$n" || echo "?:?")"
  if name="$(known_name "$id")"; then ports_known+=("$n"); else ports_other+=("$n"); name="USB serial"; fi
  descr+=("$DEV/$n  $id  $name")
done
ports=("${ports_known[@]}" "${ports_other[@]}")

if [[ "${1:-}" == "--list" ]]; then
  if [[ ${#descr[@]} -eq 0 ]]; then echo "no USB serial ports"; else printf '%s\n' "${descr[@]}"; fi
  exit 0
fi

if [[ -n "${ESP_PORT:-}" ]]; then
  [[ -e "$ESP_PORT" ]] || { echo "ESP_PORT=$ESP_PORT does not exist" >&2; exit 1; }
  echo "$ESP_PORT"
  exit 0
fi

if [[ ${#ports[@]} -eq 0 ]]; then
  {
    echo "No USB serial port found. Plug in the ESP32-CAM-MB (or USB-UART adapter)."
    if [[ -f /.dockerenv || -n "${REMOTE_CONTAINERS:-}" ]]; then
      echo "If it is plugged in: the dev container passes USB devices through on Linux hosts only"
      echo "(runArgs in .devcontainer/devcontainer.json, then Rebuild Container). See .devcontainer/README.md."
    fi
  } >&2
  exit 1
fi

port="${ports[0]}"
if ! ensure_node "$port"; then
  echo "$DEV/$port is not accessible in the container: enable runArgs in .devcontainer/devcontainer.json" >&2
  exit 1
fi
if [[ ! -r "$DEV/$port" || ! -w "$DEV/$port" ]]; then
  if [[ -f /.dockerenv || -n "${REMOTE_CONTAINERS:-}" ]]; then
    echo "No access to $DEV/$port: the dev container needs the USB pass-through of" \
      ".devcontainer/devcontainer.json (runArgs); rebuild the container after changing it" >&2
  else
    echo "No permission for $DEV/$port: add the user to the dialout group (then log in again)" >&2
  fi
  exit 1
fi
if [[ ${#ports[@]} -gt 1 ]]; then
  echo "Several USB serial ports, using $DEV/$port (choose another with ESP_PORT=...):" >&2
  printf '  %s\n' "${descr[@]}" >&2
else
  echo "Using $DEV/$port" >&2
fi
echo "$DEV/$port"
