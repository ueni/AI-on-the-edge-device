/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#ifdef USE_ESP32

#include <tensorflow/lite/micro/micro_common.h>

namespace esphome::ai_on_the_edge {

/// TFLite registrations with fast int8 paths (elementwise.cpp); other cases use the original kernel
TFLMRegistration fast_add();
TFLMRegistration fast_mul();
TFLMRegistration fast_leaky_relu();

}  // namespace esphome::ai_on_the_edge

#endif
