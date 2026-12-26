<h1 align="center">ESPHome - AI Meter</h1>

<p align="center">Reads your water, gas or electricity meter with a small camera and sends the value to Home Assistant.</p>

<p align="center">
  <a href="https://github.com/ueni/ESPHome-AI-Meter/actions/workflows/build.yaml"><img alt="Build" src="https://github.com/ueni/ESPHome-AI-Meter/actions/workflows/build.yaml/badge.svg?branch=ESPHome"></a>
  <a href="https://github.com/ueni/ESPHome-AI-Meter/actions/workflows/tests.yaml"><img alt="Tests" src="https://github.com/ueni/ESPHome-AI-Meter/actions/workflows/tests.yaml/badge.svg?branch=ESPHome"></a>
  <a href="https://github.com/ueni/ESPHome-AI-Meter/actions/workflows/release.yaml"><img alt="Release build" src="https://github.com/ueni/ESPHome-AI-Meter/actions/workflows/release.yaml/badge.svg"></a>
  <a href="https://github.com/ueni/ESPHome-AI-Meter/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/ueni/ESPHome-AI-Meter?label=release"></a>
  <a href="https://github.com/sponsors/ueni"><img alt="Sponsor" src="https://img.shields.io/badge/Sponsor-%E2%9D%A4-ea4aaa?logo=githubsponsors"></a>
</p>

An ESP32-CAM (a camera board for about 10 €) hangs in front of your meter, takes a picture every few
minutes, reads the digits and dials with a small neural network right on the board, and reports the
value to Home Assistant. No cloud, no SD card, no soldering.

ESPHome - AI Meter builds on [AI-on-the-edge-device](https://github.com/jomjol/AI-on-the-edge-device)
by jomjol and [its contributors](https://github.com/jomjol/AI-on-the-edge-device/graphs/contributors):
the proven reading (alignment, digit and dial recognition, plausibility checks) and its trained
models. On top of that, this version concentrates on three things:

* **Performance:** a reading is about 8 times faster than in the original firmware on the same
  hardware. Both processor cores work on it, and the results are exactly the same as before.
* **Stability:** the WiFi stays stable while the camera works. A failed update rolls back by itself.
  If the network is gone, the device opens its own access point so you can always reach it.
* **Ease of use with Home Assistant:** the device runs on [ESPHome](https://esphome.io). Home
  Assistant finds it by itself through the ESPHome integration: encrypted, no MQTT broker, no YAML
  in Home Assistant, ready for the Energy dashboard.

Everything lives in the board's own memory: settings, web interface and models. **No SD card
needed.** The whole setup happens in the browser, also on your phone.

<p align="center">
  <img src="esphome/docs/images/setup.gif" width="760" alt="The setup in the web interface: picture, markers, drawing a digit box, dials, reading, save">
</p>

## Why you'll like it

* **No SD card:** flash the firmware once, done. Nothing that can wear out or come loose.
* **Set up in minutes:** connect your phone to the WiFi `ai-meter-…`, choose your home network,
  then follow six guided steps. Draw a box around each digit with the mouse or your finger, and you
  see right away what the device reads.
* **Home Assistant without fuss:** the device shows up by itself. Choose water, gas, electricity
  or heat, and it lands in the right place of the Energy dashboard.
* **Fast:** a reading is about 8 times faster than in the original firmware, so the meter can be
  read much more often, and the flash is on for a quarter of the time. How long a reading takes
  depends on your setup (number of digits and dials, alignment, camera).
* **Reliable markers:** the picture is aligned with two reference points. They're found even
  when the light changes, and the page tells you whether a point is a good choice.
* **Models with one click:** the recommended models come with the firmware. Others can be chosen in
  the browser; if one is ever missing, one click installs the defaults.
* **Updates in the browser:** new versions from GitHub with one click, or automatically. If an
  update fails, the device goes back to the previous version by itself.
* **Easy camera adjustment:** a live picture with adjustable flash helps to mount and focus the camera.
* **Modern web interface:** works on phones, dark mode, and an expert mode for those who want to
  dig deeper (camera settings, what the models see, diagnostics).

Compared with the original firmware, some extras are not included: MQTT, InfluxDB, webhooks and
GPIO control. If you need those, the original is the right choice.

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
| **Value** | the meter reading (*total increasing*; device class and unit from the meter type, default water, m³): ready for the **Energy dashboard** (*Settings › Dashboards › Energy*) |
| Rate | consumption per minute |
| Raw value, Error | what the models read, and why a reading was rejected |
| Status, Processing time | what the device is doing, how long the last reading took |
| Read meter now | button: reads the meter immediately |
| Flash, Camera | the LED and the camera picture |
| Firmware version | e.g. `v1.2.0+abc1234`, also in the device info |

**Meter type:** water, gas, electricity or heat? Choose it in *Device › Home Assistant › Meter type*
(default: water meter, m³). Options: water (m³ or litres), gas (m³), electricity (kWh), heat (kWh or MWh),
other counter. It sets the device class, unit and icon of *Value* (and the units of *Rate* and *Change*),
so the meter lands in the right place of the Energy dashboard. The device restarts and Home Assistant
takes the new type when it reconnects. "As in the firmware" uses what the YAML says.

Example automation, a notification on a leak:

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
  change `VERSION` (e.g. `1.2`).
* or push a tag `v*` (e.g. `git tag v2.0.0 && git push origin v2.0.0`), or run it by hand (*Actions ›
  Release*).

It builds the firmware with that version and the commit (e.g. `v1.0.0+abc1234`; shown in the web
interface and in Home Assistant, device info and the entity *Firmware version*; other builds show
`dev+<commit>`), creates the tag, publishes the factory image (first flash) and the OTA image
(updates) as a GitHub release, and mirrors the latest release to the branch `firmware`, from where the
web interface installs updates (*Device › Firmware*, also automatically). The OTA password of the
release comes from the repository secret `OTA_PASSWORD` (*Settings › Secrets and variables ›
Actions*); without it the release build stops.

## Support the project

ESPHome - AI Meter is free and developed in spare time. If it saves you a trip to the basement
every month, you can support the work with [GitHub Sponsors](https://github.com/sponsors/ueni): it pays
for test hardware and the time for new features, fixes and support. Thank you!

<a href="https://github.com/sponsors/ueni"><img alt="Sponsor ueni on GitHub" src="https://img.shields.io/badge/Sponsor-%E2%9D%A4-ea4aaa?style=for-the-badge&logo=githubsponsors"></a>

Please also consider supporting [AI-on-the-edge-device](https://github.com/jomjol/AI-on-the-edge-device),
the project this one is based on.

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
