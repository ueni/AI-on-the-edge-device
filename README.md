<h1 align="center">AI on the Edge Device for ESPHome</h1>

<p align="center">Reads water, gas and electricity meters with an ESP32-CAM and sends the value to Home Assistant.</p>

This is a port of [AI-on-the-edge-device](https://github.com/jomjol/AI-on-the-edge-device) by jomjol
and [its contributors](https://github.com/jomjol/AI-on-the-edge-device/graphs/contributors) to
[ESPHome](https://esphome.io). The meter is read with the same algorithms and TFLite models as the
original firmware: alignment with two markers, cutting of the digit and dial regions, the CNN models and
the post-processing (previous value, rate checks, extended resolution, …). Everything is set up in a web
interface on the device; Home Assistant gets the values over the ESPHome API.

<p align="center">
  <img src="esphome/docs/images/overview.jpg" width="700" alt="Web interface: overview of a water meter">
</p>

## Features

* Guided setup in the browser: rotation, alignment markers, digit and dial boxes, post-processing, backup
  (also import of a `config.ini` of the original firmware)
* WiFi setup over the access point `ai-meter-<mac>`, network and time settings, host name and the
  Home Assistant encryption key in the web interface
* Live picture for adjusting the camera (fast, low resolution, flash switchable), firmware updates from
  the releases in the browser, dark mode, works on phones
* Other models uploaded from the browser (checked there before the upload), stored in flash or on the SD card
* Expert mode: camera settings, model inputs, diagnostics (memory, stacks, reason of the last restart)
* Emulation in QEMU, VS Code tasks for building, flashing (USB port found automatically) and JTAG debugging

<p align="center">
  <img src="esphome/docs/images/setup-digits.jpg" width="345" alt="Setup: digits"> <img src="esphome/docs/images/device.jpg" width="345" alt="Device page">
</p>

## Getting started

**Hardware:** ESP32-CAM (AI-Thinker, 4 MB PSRAM), e.g. with the ESP32-CAM-MB USB board; a stable 5 V supply.

**Firmware:** download `ai-on-the-edge-esphome-<version>.factory.bin` from the [releases](../../releases) and write it at address
0 (e.g. [ESPHome Web](https://web.esphome.io) or `esptool write-flash 0x0 <file>`), or build
it yourself (below).

**Setup:**

1. Connect to the WiFi `ai-meter-<mac>`; the setup page opens (otherwise `http://192.168.4.1/aiote`).
   Choose your network and save: the device restarts and joins it.
2. Open `http://ai-meter-<mac>.local/aiote` and follow *Setup*.
3. *Device › Home Assistant*: generate an encryption key, store it on the device and add the device in
   Home Assistant (*Settings › Devices & services › ESPHome*) with this key.

## Build it yourself

Open the repository in VS Code with the dev container (*Reopen in Container*), or install the ESPHome
version from `.devcontainer/devcontainer.json`:

```bash
cd esphome
cp secrets.yaml.example secrets.yaml      # OTA password
esphome run ai-on-the-edge-esp32cam.yaml  # build and flash (USB or OTA)
```

Builds land in `.build/`. The VS Code tasks build, flash over USB, start the emulation and run the host
tests. Details: [esphome/README.md](esphome/README.md).

## Releases

The GitHub workflow *Build* checks every push and pull request (configuration, firmware, emulation,
host tests). *Release* publishes the firmware:

* **Push to the branch `release`** (e.g. `git push origin ESPHome:release`): the next version of the
  series in [`esphome/VERSION`](esphome/VERSION) (`1.0` → `v1.0.0`, `v1.0.1`, …). For a new series
  change `VERSION` (e.g. `1.1`).
* or push a tag `v*` (e.g. `git tag v2.0.0 && git push origin v2.0.0`), or run it by hand (*Actions ›
  Release*).

It builds the firmware with that version and the commit (e.g. `v1.0.0+abc1234`; shown in the web
interface and in Home Assistant, device info and the entity *Firmware version*; other builds show
`dev+<commit>`), creates the tag, publishes the factory image (first flash) and the OTA image
(updates) as a GitHub release, and mirrors the latest release to the branch `firmware`, from where the
web interface installs updates (*Device › Firmware*, also automatically). The OTA password of the
release comes from the repository secret `OTA_PASSWORD` (*Settings › Secrets and variables ›
Actions*); without it the release build stops.

## License

See [Licence.md](Licence.md). The models and the reading algorithms come from
[jomjol/AI-on-the-edge-device](https://github.com/jomjol/AI-on-the-edge-device).
