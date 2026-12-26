#!/usr/bin/env bash

# SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
#
# SPDX-License-Identifier: GPL-3.0-or-later

# Host unit tests for the readout / post-processing logic of the ESPHome component.
# The post-processing tests of the original firmware (upstream/, from code/test of
# jomjol/AI-on-the-edge-device) are compiled unchanged against a small shim.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
COMPONENT="$ROOT/esphome/components/ai_on_the_edge"
ORIG="$HERE/upstream"
BUILD="$(mktemp -d)"
trap 'rm -rf "$BUILD"' EXIT

# Copy the original tests next to the shim so that their #include "test_flow_postrocess_helper.h"
# resolves to the shim header instead of the original one.
cp "$ORIG"/test_flowpostprocessing.cpp "$ORIG"/test_PointerEvalAnalogToDigitNew.cpp "$HERE"/shim/* "$HERE"/main.cpp \
   "$HERE"/test_esphome_readout.cpp "$BUILD"/

${CXX:-g++} -std=gnu++17 -O1 -Wall -Wno-unused-variable -Wno-sign-compare \
  -I"$BUILD" -I"$COMPONENT" \
  "$BUILD"/main.cpp "$BUILD"/helper_impl.cpp "$COMPONENT"/readout.cpp -o "$BUILD"/readout_tests
"$BUILD"/readout_tests
