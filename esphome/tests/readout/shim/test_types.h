/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once
#include "readout.h"
enum t_CNNType { AutoDetect, Analogue, Analogue100, Digit, DigitHyprid10, DoubleHyprid10, Digit100, None };

inline esphome::ai_on_the_edge::ModelType to_model_type(t_CNNType t) {
  using esphome::ai_on_the_edge::ModelType;
  switch (t) {
    case Analogue: return ModelType::ANALOG;
    case Analogue100: return ModelType::ANALOG100;
    case Digit: return ModelType::DIGIT;
    case DoubleHyprid10: return ModelType::DIGIT_HYBRID10;
    case Digit100: return ModelType::DIGIT100;
    default: return ModelType::NONE;
  }
}
