/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once
// Shim: maps the original ClassFlowCNNGeneral test API onto the ESPHome port.
#include "readout.h"
#include "test_types.h"

class ClassFlowAlignment;

class ClassFlowCNNGeneral {
 public:
  ClassFlowCNNGeneral(ClassFlowAlignment *, t_CNNType type) : type_(type) {}
  virtual ~ClassFlowCNNGeneral() = default;

 protected:
  int PointerEvalAnalogToDigitNew(float number, float numeral_preceder, int eval_predecessors, float start,
                                  bool continuous = false) {
    return esphome::ai_on_the_edge::pointer_eval_analog_to_digit(number, numeral_preceder, eval_predecessors, start,
                                                                 continuous);
  }
  int PointerEvalHybridNew(float number, float pred, int eval_pred, bool analog = false, float start = 9.2f,
                           bool continuous = false) {
    return esphome::ai_on_the_edge::pointer_eval_hybrid(number, pred, eval_pred, analog, start, continuous);
  }
  int PointerEvalAnalogNew(float number, int pred) {
    return esphome::ai_on_the_edge::pointer_eval_analog(number, pred);
  }
  t_CNNType type_;
};
