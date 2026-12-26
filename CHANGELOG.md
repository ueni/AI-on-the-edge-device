# Changelog

## Unreleased
- **Meter type for Home Assistant:** *Device › Home Assistant* sets water (m³ or litres), gas,
  electricity, heat or other. It sets the device class, unit and icon, so gas and electricity
  meters no longer show up as water meters (default stays water, m³).

## v1.1.0

**Faster, smaller, more robust.** A reading takes seconds instead of over half a minute, models are
stored compressed, the WiFi stays stable while the camera works, and the setup page has a
shorter address.

> **Before updating from 1.0.x:** the models moved out of the firmware into the models partition.
> After the update the page offers *Install default models*; one click installs them (needs
> internet in the browser). Your settings are kept.

### Faster readings
- **Seconds instead of over half a minute**, with the same results bit for bit. On an ESP32-CAM,
  8 digits, 4 dials and alignment took 37.8 s in 1.0.1 and 5.6 s after the first part of this
  work (less since); 5 digits and 1 dial now take about 3 s. How:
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
