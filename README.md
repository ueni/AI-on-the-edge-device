<h1 align="center">AI on the Edge Device for ESPHome</h1>

<p align="center">Reads water, gas and electricity meters with an ESP32-CAM and sends the value to Home Assistant.</p>

This is a port of [AI-on-the-edge-device](https://github.com/jomjol/AI-on-the-edge-device) by jomjol
and [its contributors](https://github.com/jomjol/AI-on-the-edge-device/graphs/contributors) to
[ESPHome](https://esphome.io). The meter is read with the same algorithms and TFLite models as the
original firmware: alignment with two markers, cutting of the digit and dial regions, the CNN models and
the post-processing (previous value, rate checks, extended resolution, …). Everything is set up in a web
interface on the device; Home Assistant gets the values over the ESPHome API.

<p align="center">
  <img src="esphome/docs/images/setup.gif" width="760" alt="The setup in the web interface: picture, markers, drawing a digit box, dials, reading, save">
</p>

## What this version does better

Compared with the original firmware it was forked from:

| | Original firmware | This version |
|---|---|---|
| **SD card** | needed: settings, WiFi, web pages and models live on it | **not needed**: settings in flash (NVS), web interface and models in the firmware's flash |
| **First setup** | write `wlan.ini` on the SD card | connect to the WiFi `ai-meter-<mac>`, choose your network in the browser |
| **Home Assistant** | MQTT broker and discovery | native ESPHome integration: found automatically, encrypted, no broker |
| **Reading speed** (5 digits, 1 dial, ESP32-CAM) | – | **about 3 s** for a reading, using both cores, with the same results bit for bit |
| **Setup** | many pages and settings | guided in 6 steps; boxes drawn with the mouse, the result of every box right on the picture, undo |
| **Markers** | pixel difference: easily lost when the light changes | normalized cross-correlation: found also in a brighter or darker picture; the browser rates a marker before you use it |
| **Models** | copied to the SD card | chosen in the browser, checked and compressed there and uploaded; the default models installed with one click if none is there |
| **Updates** | upload a file | from the GitHub releases in the browser, also automatically; a crashing update is rolled back by itself |
| **Adjusting the camera** | single pictures | live picture with the flash brightness, camera settings applied with *Save & read* |
| **Web interface** | classic pages | modern, works on phones, dark mode; expert mode for camera, model inputs and diagnostics |
| **Development** | – | emulation in QEMU, host tests and a build check on every pull request, VS Code tasks |

The reading itself (alignment, cutting of the digits and dials, the CNN models and the
post-processing) is the same as in the original and uses its models. Not included: MQTT, InfluxDB,
webhooks, GPIO handling, the SD card for settings and the old web interface.

## Features

* Guided setup in the browser: rotation, alignment markers, digit and dial boxes, post-processing, backup
  (also import of a `config.ini` of the original firmware)
* WiFi setup over the access point `ai-meter-<mac>`, network and time settings, host name and the
  Home Assistant encryption key in the web interface; the access point comes back when the network is
  not reachable
* Live picture for adjusting the camera (fast, low resolution, flash brightness adjustable), firmware
  updates from the releases in the browser, dark mode, works on phones
* Other models uploaded from the browser (checked and compressed there), stored in flash (or on an SD
  card, if you like)
* Expert mode: camera settings, model inputs, diagnostics (time per step, memory, stacks, reason of the
  last restart)

<p align="center">
  <img src="esphome/docs/images/overview.jpg" width="345" alt="Overview of a water meter"> <img src="esphome/docs/images/device.jpg" width="345" alt="Device page with the models">
</p>
<p align="center">
  <img src="esphome/docs/images/expert-diagnostics.jpg" width="345" alt="Expert mode: diagnostics"> <img src="esphome/docs/images/expert-camera.jpg" width="345" alt="Expert mode: camera settings">
</p>

## No SD card needed

Everything lives in the 4 MB flash of the ESP32-CAM: the firmware with the web interface, the
settings (NVS; they survive firmware updates) and the two models (a partition of their own,
compressed). The first flash includes the default models. So the card slot can stay empty, and an
SD card cannot wear out or come loose. If you want, the models can still be stored on an SD card
(`model_storage: sd_card` in the YAML).

## Getting started

**Hardware:** ESP32-CAM (AI-Thinker, 4 MB PSRAM), e.g. with the ESP32-CAM-MB USB board; a stable 5 V
supply. No SD card.

**Firmware:** download `ai-on-the-edge-esphome-<version>.factory.bin` from the [releases](../../releases) and write it at address
0 (e.g. [ESPHome Web](https://web.esphome.io) or `esptool write-flash 0x0 <file>`), or build
it yourself (below).

**Setup:**

1. Connect to the WiFi `ai-meter-<mac>`; the setup page opens (otherwise `http://192.168.4.1/setup`).
   Choose your network and save: the device restarts and joins it.
2. Open `http://ai-meter-<mac>.local/setup` and follow *Setup* (picture, markers, digits, dials,
   reading). *Save & read* stores it and reads the meter.
3. Connect it to Home Assistant (below).

## Home Assistant

The device speaks the native ESPHome API, so Home Assistant finds it by itself; no MQTT broker,
no YAML in Home Assistant.

1. In the web interface: *Device › Home Assistant* › *Generate key*, *Copy*, *Store on device*.
2. In Home Assistant: *Settings › Devices & services*. The device shows up as *discovered*
   (ESPHome); otherwise *Add integration › ESPHome* with the host `ai-meter-<mac>.local`. Enter the key.

You get these entities:

| Entity | |
|---|---|
| **Value** | the meter reading (m³, device class *water*, *total increasing*): ready for the **Energy dashboard** (*Settings › Dashboards › Energy › Water consumption*) |
| Rate | consumption per minute |
| Raw value, Error | what the models read, and why a reading was rejected |
| Status, Processing time | what the device is doing, how long the last reading took |
| Read meter now | button: reads the meter immediately |
| Flash, Camera | the LED and the camera picture |
| Firmware version | e.g. `v1.1.0+abc1234`, also in the device info |

For a gas or electricity meter, change the unit and device class of *Value* in the YAML (e.g.
`device_class: gas`). Example automation, a notification on a leak:

```yaml
automation:
  - alias: Water running for an hour
    triggers:
      - trigger: numeric_state
        entity_id: sensor.ai_meter_rate
        above: 0
        for: "01:00:00"
    actions:
      - action: notify.notify
        data:
          message: "Water has been running for an hour ({{ states('sensor.ai_meter_rate') }} m³/min)"
```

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

## Licenses

This project follows the [REUSE](https://reuse.software) specification: every file states its
copyright and license, the license texts are in [`LICENSES/`](LICENSES).

* **Own code** of this project (web interface, firmware component, model storage, network, the
  faster kernels, tools, tests, documentation):
  [GPL-3.0-or-later](LICENSES/GPL-3.0-or-later.txt), © Nico Ueberfeldt.
* **Parts ported from [AI-on-the-edge-device](https://github.com/jomjol/AI-on-the-edge-device)**
  (`readout`, `image`, `cnn`: reading of digits and dials, image processing, model interface), its
  **models**, reference pictures and tests: the
  [Dual Use License of AI-on-the-edge-device](Licence.md) (unchanged), © jomjol and contributors.
  Free for private, non-commercial use; commercial use needs a license from its author. This is a
  modified version and not provided by the original authors.
* **Components** in the firmware (ESPHome: GPL-3.0/MIT; ESP-IDF, TensorFlow Lite Micro, ESP-NN,
  esp32-camera: Apache-2.0; ArduinoJson and others: MIT, …): every release has an **SBOM**
  (`*.sbom.spdx`, `*.sbom.cdx.json`), the license list of the sources (`*.source.spdx`) and the
  license texts (`*.licenses.txt`). The web interface shows them in *Device › Firmware › Licenses &
  security*.

Note: the firmware combines ESPHome's GPL-3.0 runtime with the non-commercial parts of
AI-on-the-edge-device. Use it privately; for anything commercial, clarify the licenses first.

Security: see [SECURITY.md](SECURITY.md). Provided as is, without warranty; the reading can be
wrong, do not use it for billing or for safety-relevant systems.
