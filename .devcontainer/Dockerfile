# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

# Build, emulation and debug environment for the ESPHome port of AI-on-the-edge-device.
#
# - ESPHome (pinned) builds the firmware; ESP-IDF and its toolchain are downloaded on the first
#   build into ~/.cache/esphome (a volume, see devcontainer.json)
# - Espressif QEMU runs the firmware without hardware (esphome/sim)
# - Espressif OpenOCD + GDB debug real hardware over JTAG (e.g. ESP-Prog)
FROM python:3.13-slim-bookworm

ARG ESPHOME_VERSION=2026.12.2
ARG QEMU_RELEASE=esp-develop-9.2.2-20261109
ARG QEMU_VERSION=esp_develop_9.2.2_20261109
ARG OPENOCD_RELEASE=v0.12.0-esp32-20261216
ARG OPENOCD_VERSION=0.12.0-esp32-20261216
ARG GDB_RELEASE=esp-gdb-v17.1_20260402
ARG GDB_VERSION=17.1_20260402
ARG USERNAME=vscode
ARG USER_UID=1000
ARG USER_GID=$USER_UID
ARG TARGETARCH

ENV DEBIAN_FRONTEND=noninteractive \
    PIP_NO_CACHE_DIR=1 \
    PIP_DISABLE_PIP_VERSION_CHECK=1 \
    PLATFORMIO_CORE_DIR=/home/${USERNAME}/.platformio \
    ESPHOME_DATA_DIR=/home/${USERNAME}/.esphome-data \
    PATH=/opt/esp/qemu/bin:/opt/esp/openocd-esp32/bin:/opt/esp/xtensa-esp-elf-gdb/bin:${PATH} \
    OPENOCD_SCRIPTS=/opt/esp/openocd-esp32/share/openocd/scripts

# build-essential: host unit tests; git/cmake/ninja: ESP-IDF; xz/curl: tool downloads;
# libslirp/libpixman/libsdl2/libgcrypt: QEMU; libusb/udev: OpenOCD and serial flashing
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git curl ca-certificates unzip xz-utils \
        libslirp0 libpixman-1-0 libsdl2-2.0-0 libgcrypt20 libglib2.0-0 \
        libusb-1.0-0 libftdi1-2 libhidapi-hidraw0 udev sudo less nano \
    && rm -rf /var/lib/apt/lists/*

RUN set -eux; \
    case "${TARGETARCH:-amd64}" in \
      amd64) Q=x86_64-linux-gnu;  O=linux-amd64; G=x86_64-linux-gnu ;; \
      arm64) Q=aarch64-linux-gnu; O=linux-arm64; G=aarch64-linux-gnu ;; \
      *) echo "unsupported architecture ${TARGETARCH}"; exit 1 ;; \
    esac; \
    mkdir -p /opt/esp; cd /opt/esp; \
    curl -fsSL "https://github.com/espressif/qemu/releases/download/${QEMU_RELEASE}/qemu-xtensa-softmmu-${QEMU_VERSION}-${Q}.tar.xz" | tar xJ; \
    curl -fsSL "https://github.com/espressif/openocd-esp32/releases/download/${OPENOCD_RELEASE}/openocd-esp32-${O}-${OPENOCD_VERSION}.tar.gz" | tar xz; \
    curl -fsSL "https://github.com/espressif/binutils-gdb/releases/download/${GDB_RELEASE}/xtensa-esp-elf-gdb-${GDB_VERSION}-${G}.tar.gz" | tar xz; \
    qemu-system-xtensa --version; openocd --version; xtensa-esp32-elf-gdb --version | head -1

RUN groupadd --gid ${USER_GID} ${USERNAME} \
    && useradd --uid ${USER_UID} --gid ${USER_GID} -m -s /bin/bash ${USERNAME} \
    && usermod -aG dialout,plugdev ${USERNAME} \
    && echo "${USERNAME} ALL=(root) NOPASSWD:ALL" > /etc/sudoers.d/${USERNAME} \
    && chmod 0440 /etc/sudoers.d/${USERNAME}

# esptool comes with ESPHome (flashing, image merging)
RUN pip install "esphome==${ESPHOME_VERSION}" pillow

USER ${USERNAME}
RUN mkdir -p ${PLATFORMIO_CORE_DIR} ${ESPHOME_DATA_DIR} /home/${USERNAME}/.cache/esphome
WORKDIR /workspaces
