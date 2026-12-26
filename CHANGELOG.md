# Changelog

## v1.2.1

### Fixed
- **Live view fast again:** in v1.2.0 the live picture came at 640x480 and took several seconds
  per frame. It is 320x240 again, about as fast as before, with your camera settings applied.

### Releases
- The release waits for the checks of its commit instead of running them a second time.

## v1.2.0

**Meter types for Home Assistant, licenses and SBOM, clearer settings.**

### Home Assistant
- **Meter type:** *Device › Home Assistant* sets water (m³ or litres), gas, electricity, heat or
  other. It sets the device class, unit and icon, so gas and electricity meters no longer show up
  as water meters and land in the right place of the Energy dashboard (default stays water, m³).

### Web interface
- **Help for the camera settings:** a "?" next to each setting explains it in plain words.
- **Live view keeps your camera settings:** after leaving the live view, the saved settings are
  applied again (before, the live view's settings stayed until the next restart).
- **Licenses & security** in *Device › Firmware*: licenses of the firmware and its components,
  links to the SBOM and license texts of the running version, security updates, how to report a
  vulnerability, disclaimer.
- *Device › Models* links to the description of the models; the device page names the author and
  the project this one is based on.

### Alignment
- Only **Standard** and **Off** remain. The old *High accuracy* and *Fast* modes are removed;
  settings that still name them use Standard.

### Licenses and security
- **REUSE:** every file states its copyright and license. Own code is GPL-3.0-or-later; the parts
  ported from AI-on-the-edge-device, its models and reference pictures keep its license.
- **SBOM in every release:** SPDX and CycloneDX of the firmware with all components and versions,
  including the web interface, the file licenses of the sources, and all license texts.
- **Private vulnerability reporting** on GitHub, see `SECURITY.md`.

### Documentation
- README for hobbyists; speed given as speed-up against the original firmware (about 8 times
  faster) instead of times that depend on the setup.

## v1.1.0

**Faster, smaller, more robust.** Readings are about 8 times faster, models are
stored compressed, the WiFi stays stable while the camera works, and the setup page has a
shorter address.

> **Before updating from 1.0.x:** the models moved out of the firmware into the models partition.
> After the update the page offers *Install default models*; one click installs them (needs
> internet in the browser). Your settings are kept.

### Faster readings
- **About 8 times faster** on the same hardware, with the same results bit for bit (measured on
  an ESP32-CAM with 8 digits, 4 dials and alignment; the speed-up depends on the setup: digits
  about 9x, dials about 6x, alignment about 5x, JPEG decoding about 4x). How:
  - own convolution kernel and both CPU cores;
  - faster batch normalization and LeakyReLU;
  - faster JPEG decoder, whole firmware compiled for speed;
  - flash on for 0.5 s instead of 2 s before the picture.
- **The picture is no longer rotated as a whole:** only the digit and dial boxes and the marker
  search ranges are computed. Rotation takes 1 ms instead of 370 ms, and 1 MB of memory is free.
  The browser draws the aligned picture itself.

### Models
- **Stored compressed** in the models partition: digits 316 → 270 kB, dials 54 → 45 kB. They are
  unpacked into PSRAM at start, which takes 0.15 s. Larger models fit now.
- **Default models with one click:** if a model the meter needs is missing, every page offers to
  install the recommended ones.
- *Device › Models* shows a bar of the space used, stored and uncompressed.

### Web interface
- **New address `/setup`** (was `/aiote`). The old address forwards there, and scripts using the
  API keep working.
- **Simpler camera settings:** change them, then *Save & read*. The per-setting "set" markers are
  gone, and *Reset to YAML values* undoes everything.
- **Live picture** for adjusting the camera is now a real stream with an adjustable flash.
- The configuration loads by itself when the device answers again, e.g. after an update.

### Network
- **Access point when no network works:** if the WiFi is not reachable or no DHCP server
  answers, `ai-meter-<mac>` opens after 90 s. The device keeps trying meanwhile.
- Fixed addresses removed (always DHCP); own DNS servers remain optional.
- **Stable WiFi while the camera works:** weaker camera signals, the camera clock is stopped when
  idle, and 802.11b/g is used.
- Diagnostics: `/setup/log` shows the last log lines, and the WiFi section says why connecting
  fails.

### Fixes
- No restart loop when the alignment runs short of memory (the 1.0.1 hotfix).

### Documentation
- README: what this version does better than the original, no SD card needed, Home Assistant
  integration (entities, Energy dashboard, example automation).
- New screenshots in dark mode and an animated GIF of the setup.

## v1.0.1
- Alignment in *Setup › Picture* fixed.

## v1.0.0
- First release: port of AI-on-the-edge-device to ESPHome with a new web interface, WiFi setup
  over an access point, Home Assistant over the native API, firmware updates from the releases.
