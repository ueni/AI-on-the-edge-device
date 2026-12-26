# Security

## Supported versions

Security fixes come as new releases. Only the latest release receives them: please update
(*Device › Firmware* in the web interface, also automatically).

## Reporting a vulnerability

Please report vulnerabilities **privately**:
[Security › Report a vulnerability](https://github.com/ueni/ESPHome-AI-Meter/security/advisories/new)
on GitHub. Please do not open a public issue for them.

Please describe what is affected (firmware version, web interface or API), how to reproduce it and
what an attacker could do. You get an answer as soon as possible. This is a hobby project, run in
spare time: there is no guaranteed response time.

Vulnerabilities in components (ESPHome, ESP-IDF, TensorFlow Lite Micro, …) are best reported to
their projects as well. The SBOM of each release (`*.sbom.spdx`, `*.sbom.cdx.json`) lists all
components with their versions.

## Using the device safely

* The setup page (`/setup`) has no login: keep the device in a trusted network, not reachable from
  the internet.
* Encrypt the connection to Home Assistant (*Device › Home Assistant*, encryption key) and set an
  OTA password when you build the firmware yourself.
* Keep the firmware up to date. A failed update is rolled back by the device itself.
