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
sim/run-qemu.sh                           # emulation, web interface on http://localhost:8080/aiote
esphome dashboard .                       # dashboard on port 6052
```

## USB devices (flashing, logs, JTAG)

Docker only passes USB devices into the container on Linux hosts. Uncomment `runArgs` in
`devcontainer.json` and rebuild the container. The rules there admit USB serial adapters and raw
USB devices (ESP-Prog); the user in the container is in the `dialout` and `plugdev` groups.
Devices plugged in later are visible without a rebuild.

On Windows and macOS: do the first flash from the host (ESPHome web flasher, or `esphome run`
installed there), then update over the air (task *ESPHome: flash over the air*). On Windows,
usbipd-win can attach a USB device to WSL2 / Docker.
