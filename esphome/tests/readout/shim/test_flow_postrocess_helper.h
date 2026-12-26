/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once
// Shim replacing code/test/components/jomjol-flowcontroll/test_flow_postrocess_helper.h:
// the original post-processing tests run unchanged against the ESPHome port.
#include <unity.h>
#include <ctime>
#include <string>
#include <vector>
#include "readout.h"
#include "test_types.h"

using std::string;

class UnderTestPost {
 public:
  esphome::ai_on_the_edge::NumberEvaluator evaluator;
  std::vector<esphome::ai_on_the_edge::RoiResult> digits, analogs;
  esphome::ai_on_the_edge::ModelType digit_type, analog_type;
  esphome::ai_on_the_edge::NumberResult result;
  time_t now{1700000000};

  bool doFlow(string) {
    result = evaluator.evaluate(digit_type, digits, analog_type, analogs, now);
    return true;
  }
  string getReadout(int = 0) { return result.value_str; }
  string getReadoutError(int = 0) { return result.error; }
};

inline std::string RundeOutput(double in, int decimals) { return esphome::ai_on_the_edge::round_output(in, decimals); }

UnderTestPost *init_do_flow(std::vector<float> analog, std::vector<float> digits, t_CNNType digType = Digit100,
                            bool checkConsistency = false, bool extendedResolution = false, int decimal_shift = 0);
std::string process_doFlow(std::vector<float> analog, std::vector<float> digits, t_CNNType digType = Digit100,
                           bool checkConsistency = false, bool extendedResolution = false, int decimal_shift = 0);
std::string process_doFlow(UnderTestPost *p);
void setPreValue(UnderTestPost *p, double v);
void setAllowNegatives(UnderTestPost *p, bool v);
void setAnalogdigitTransistionStart(UnderTestPost *p, float v);
void setContinuousLastDigit(UnderTestPost *p, bool v);
