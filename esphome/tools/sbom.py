# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

"""SBOM (software bill of materials) and license texts of the firmware, for the releases.

Runs Espressif's esp-idf-sbom on the ESP-IDF build that ESPHome made and writes SPDX 2.2
(tag/value) and CycloneDX 1.6 (JSON). Before that it adds esp-idf-sbom manifests (sbom.yml):

- the firmware itself (name, version, supplier, license),
- ESPHome (its C++ runtime is compiled into the firmware) and our component as subpackages,
- the license of every downloaded component without one, as its LICENSE file states it.

Afterwards it adds the web interface (web/index.html, a single page without third-party code that is
embedded gzip-compressed in the firmware) as its own package, contained in our component, with
its SHA-256 and license.

It also writes <output prefix>.licenses.txt: the license texts of the firmware, ESPHome, ESP-IDF
and every downloaded component (MIT and Apache-2.0 ask to pass them on with the binaries).

Usage: sbom.py <ESPHome build dir, e.g. ~/.esphome-data/build/ai-meter> <version> <output prefix>
Needs: pip install esp-idf-sbom; IDF_PATH is taken from project_description.json.
"""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

REPO = "https://github.com/ueni/ESPHome-AI-Meter"
SUPPLIER = "Person: Nico Ueberfeldt"
WEBAPP = Path(__file__).resolve().parent.parent / "components" / "ai_on_the_edge" / "web" / "index.html"
WEBAPP_NAME = "esphome-ai-meter-webapp"
WEBAPP_DESC = "Web interface (setup, live view, settings): one HTML page without third-party code, embedded in the firmware"
WEBAPP_LICENSE = "GPL-3.0-or-later"


def yaml_str(s):
    return json.dumps(s, ensure_ascii=False)  # a JSON string is a valid YAML string


def write_manifest(directory, **fields):
    lines = [f"{k}: {yaml_str(v)}" for k, v in fields.items() if v]
    (Path(directory) / "sbom.yml").write_text("\n".join(lines) + "\n", encoding="utf-8")


def license_of(component_dir):
    """SPDX id of a component's LICENSE file (only the common cases; else None)."""
    for name in ("LICENSE", "LICENSE.txt", "LICENSE.md", "COPYING"):
        f = component_dir / name
        if not f.is_file():
            continue
        head = f.read_text(encoding="utf-8", errors="replace")[:2000]
        if "Apache License" in head and "Version 2.0" in head:
            return "Apache-2.0"
        if "ESPRESSIF MIT License" in head:
            return "LicenseRef-Espressif-MIT"
        if "MIT License" in head or "Permission is hereby granted, free of charge" in head:
            return "MIT"
    return None


def esphome_version():
    import esphome.const

    return esphome.const.__version__


def main():
    build, version, out = Path(sys.argv[1]).expanduser(), sys.argv[2], sys.argv[3]
    desc = build / "build" / "project_description.json"
    idf_path = json.loads(desc.read_text())["idf_path"]

    write_manifest(
        build,
        name="esphome-ai-meter",
        version=version,
        description="ESPHome - AI Meter: firmware for the ESP32-CAM that reads water, gas and electricity meters",
        url=REPO,
        supplier=SUPPLIER,
        license="GPL-3.0-or-later AND LicenseRef-AI-on-the-edge-Dual-Use AND GPL-3.0-only AND MIT",
    )
    src = build / "src" / "esphome"
    if src.is_dir():
        write_manifest(
            src,
            name="esphome",
            version=esphome_version(),
            description="ESPHome runtime (C++ part GPLv3, the rest MIT)",
            url="https://github.com/esphome/esphome",
            supplier="Organization: ESPHome",
            license="GPL-3.0-only AND MIT",
        )
        comp = src / "components" / "ai_on_the_edge"
        if comp.is_dir():
            write_manifest(
                comp,
                name="ai_on_the_edge",
                version=version,
                description="Meter reading component; readout, image and cnn are ported from AI-on-the-edge-device",
                url=REPO,
                supplier=SUPPLIER,
                license="GPL-3.0-or-later AND LicenseRef-AI-on-the-edge-Dual-Use",
            )
    for comp in sorted((build / "managed_components").glob("*")):
        if not comp.is_dir() or (comp / "sbom.yml").exists():
            continue
        lic = license_of(comp)
        if lic:
            (comp / "sbom.yml").write_text(f"license: {yaml_str(lic)}\n", encoding="utf-8")

    env = dict(os.environ, IDF_PATH=idf_path)
    # Complete on purpose: --rem-config / --rem-unused would also drop header-only and prebuilt
    # components (ArduinoJson, esp_new_jpeg) that are in the firmware
    common = ["esp-idf-sbom", "create", "--file-tags", str(desc)]
    subprocess.run([*common, "-o", f"{out}.spdx"], check=True, env=env)
    subprocess.run([*common, "--format", "cyclonedx-json", "-o", f"{out}.cdx.json"], check=True, env=env)
    add_webapp(Path(f"{out}.spdx"), Path(f"{out}.cdx.json"), version)
    write_license_texts(build, Path(idf_path), Path(f"{out}.licenses.txt"))
    print(f"SBOM: {out}.spdx, {out}.cdx.json; license texts: {out}.licenses.txt")


def add_webapp(spdx, cdx, version):
    """Add the web interface as a package to both SBOMs, contained in our component (or the firmware)."""
    sha = hashlib.sha256(WEBAPP.read_bytes()).hexdigest()
    purl = f"pkg:github/ueni/ESPHome-AI-Meter@{version}#esphome/components/ai_on_the_edge/web"

    text = spdx.read_text(encoding="utf-8")
    parent = "SPDXRef-SUBPACKAGE-src-esphome-components-ai-on-the-edge"
    if f"SPDXID: {parent}\n" not in text:
        parent = text.split("DESCRIBES ", 1)[1].split()[0]
    text = text.rstrip("\n") + "\n\n" + "\n".join([
        f"# {WEBAPP_NAME}",
        f"PackageName: {WEBAPP_NAME}",
        f"PackageSummary: <text>{WEBAPP_DESC}</text>",
        "SPDXID: SPDXRef-WEBAPP",
        f"PackageVersion: {version}",
        f"PackageSupplier: {SUPPLIER}",
        f"PackageDownloadLocation: {REPO}",
        "FilesAnalyzed: false",
        f"PackageChecksum: SHA256: {sha}",
        f"PackageLicenseConcluded: {WEBAPP_LICENSE}",
        f"PackageLicenseDeclared: {WEBAPP_LICENSE}",
        "PackageCopyrightText: <text>2026 Nico Ueberfeldt</text>",
        f"ExternalRef: PACKAGE-MANAGER purl {purl}",
        f"Relationship: {parent} CONTAINS SPDXRef-WEBAPP",
    ]) + "\n"
    spdx.write_text(text, encoding="utf-8")

    bom = json.loads(cdx.read_text(encoding="utf-8"))
    comps = bom.setdefault("components", [])
    parent = next((c["bom-ref"] for c in comps if c.get("name") == "ai_on_the_edge" and "bom-ref" in c),
                  bom["metadata"]["component"]["bom-ref"])
    comps.append({
        "type": "application",
        "bom-ref": "WEBAPP",
        "name": WEBAPP_NAME,
        "version": version,
        "supplier": {"name": SUPPLIER.split(": ", 1)[1]},
        "description": WEBAPP_DESC,
        "licenses": [{"expression": WEBAPP_LICENSE, "acknowledgement": "declared"}],
        "hashes": [{"alg": "SHA-256", "content": sha}],
        "purl": purl,
        "copyright": "2026 Nico Ueberfeldt",
    })
    deps = bom.setdefault("dependencies", [])
    entry = next((d for d in deps if d.get("ref") == parent), None)
    if entry is None:
        entry = {"ref": parent, "dependsOn": []}
        deps.append(entry)
    entry.setdefault("dependsOn", []).append("WEBAPP")
    deps.append({"ref": "WEBAPP", "dependsOn": []})
    cdx.write_text(json.dumps(bom, indent=2) + "\n", encoding="utf-8")


def first_license_file(directory):
    for name in ("LICENSE", "LICENSE.txt", "LICENSE.md", "COPYING", "COPYING.txt"):
        if (directory / name).is_file():
            return directory / name
    return None


def write_license_texts(build, idf_path, target):
    repo = Path(__file__).resolve().parents[2]
    parts = [
        ("ESPHome - AI Meter: own code (GPL-3.0-or-later)", repo / "LICENSES" / "GPL-3.0-or-later.txt"),
        ("ESPHome - AI Meter: parts ported from AI-on-the-edge-device and its models", repo / "Licence.md"),
    ]
    import esphome

    esphome_license = first_license_file(Path(esphome.__file__).resolve().parent.parent / f"esphome-{esphome_version()}.dist-info" / "licenses")
    if esphome_license:
        parts.append((f"ESPHome {esphome_version()}", esphome_license))
    if first_license_file(idf_path):
        parts.append(("ESP-IDF", first_license_file(idf_path)))
    for comp in sorted((build / "managed_components").glob("*")):
        f = first_license_file(comp) if comp.is_dir() else None
        if f:
            parts.append((comp.name.replace("__", "/"), f))
    with target.open("w", encoding="utf-8") as out:
        out.write("License texts of the firmware and its components (versions: see the SBOM).\n"
                  "The ESP-IDF components inside ESP-IDF carry their licenses in their source files;\n"
                  "the SBOM lists them with the licenses found there.\n")
        for title, f in parts:
            out.write(f"\n\n{'=' * 78}\n{title}\n({f.name})\n{'=' * 78}\n\n")
            out.write(f.read_text(encoding="utf-8", errors="replace"))


if __name__ == "__main__":
    main()
