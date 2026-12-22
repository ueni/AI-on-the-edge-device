# Build environment for the ESPHome port of AI-on-the-edge-device (branch ESPHome).
FROM python:3.13-slim-bookworm

ARG ESPHOME_VERSION=2026.12.2
ARG USERNAME=vscode
ARG USER_UID=1000
ARG USER_GID=$USER_UID

ENV DEBIAN_FRONTEND=noninteractive \
    PIP_NO_CACHE_DIR=1 \
    PIP_DISABLE_PIP_VERSION_CHECK=1 \
    PLATFORMIO_CORE_DIR=/home/${USERNAME}/.platformio \
    ESPHOME_DATA_DIR=/home/${USERNAME}/.esphome-data

# build-essential: host unit tests; git/curl/unzip/cmake/ninja: ESP-IDF toolchain;
# libusb + udev: flashing via USB serial adapter
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build git curl ca-certificates unzip \
        libusb-1.0-0 udev sudo less nano \
    && rm -rf /var/lib/apt/lists/*

RUN groupadd --gid ${USER_GID} ${USERNAME} \
    && useradd --uid ${USER_UID} --gid ${USER_GID} -m -s /bin/bash ${USERNAME} \
    && usermod -aG dialout ${USERNAME} \
    && echo "${USERNAME} ALL=(root) NOPASSWD:ALL" > /etc/sudoers.d/${USERNAME} \
    && chmod 0440 /etc/sudoers.d/${USERNAME}

RUN pip install "esphome==${ESPHOME_VERSION}" pillow

USER ${USERNAME}
RUN mkdir -p ${PLATFORMIO_CORE_DIR} ${ESPHOME_DATA_DIR}
WORKDIR /workspaces
