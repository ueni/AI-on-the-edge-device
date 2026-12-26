# Dev container

Build, emulation and debug environment for the ESPHome port (`esphome/`):

* Python with a pinned ESPHome version (the ESP-IDF toolchain is downloaded on the first
  build and kept in Docker volumes), Pillow and a host C++ compiler for the unit tests
* Espressif QEMU (`qemu-system-xtensa`): runs the firmware without hardware
* Espressif OpenOCD and `xtensa-esp32-elf-gdb`: JTAG debugging of real hardware

Open the repository in VS Code and choose **Reopen in Container** (or use `devcontainer up`).
Tasks and debug configurations are in `.vscode/` (see `esphome/README.md`, section *VS Code*).

```bash
cd esphome
cp secrets.yaml.example secrets.yaml      # fill in WiFi etc.
esphome compile ai-on-the-edge-esp32cam.yaml
./tests/readout/run_tests.sh              # host unit tests
sim/run-qemu.sh                           # emulation, web interface on http://localhost:8080/setup
esphome dashboard .                       # dashboard on port 6052
```

## USB devices (flashing, logs, JTAG)

On Linux hosts the container gets the USB devices by default (`runArgs` in `devcontainer.json`):
cgroup rules admit USB serial adapters (`ttyUSB`, `ttyACM`) and raw USB devices (ESP-Prog), and
`/dev/bus/usb` is mounted. The user in the container is in the `dialout` and `plugdev` groups.
After changing `runArgs`: *Rebuild Container*.

The USB tasks find the board by themselves (`esphome/tools/serial-port.sh`): it looks in `/sys`
for USB serial adapters, prefers known ESP32 adapters (CH340 of the ESP32-CAM-MB, CH9102, CP210x,
FTDI, Espressif USB) and creates the `/dev` node of a board that was plugged in after the container
started. With several adapters it takes the first and lists the others; `ESP_PORT=/dev/ttyUSB1`
selects one. *USB: list serial ports* shows what it sees.

Docker Desktop (Windows, macOS) cannot pass USB devices through; remove the `-v /dev/bus/usb…` line
of `runArgs` there, otherwise the container may not start.

On Windows and macOS: do the first flash from the host (ESPHome web flasher, or `esphome run`
installed there), then update over the air (task *ESPHome: flash over the air*). On Windows,
usbipd-win can attach a USB device to WSL2 / Docker.
