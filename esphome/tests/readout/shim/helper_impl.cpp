// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "test_flow_postrocess_helper.h"

int g_test_failures = 0;
int g_test_asserts = 0;
const char *g_current_test = "";

using namespace esphome::ai_on_the_edge;

UnderTestPost *init_do_flow(std::vector<float> analog, std::vector<float> digits, t_CNNType digType,
                            bool checkConsistency, bool extendedResolution, int decimal_shift) {
  auto *p = new UnderTestPost();
  p->digit_type = to_model_type(digType);
  p->analog_type = ModelType::ANALOG100;
  for (float d : digits) {
    RoiResult r;
    r.value = d;
    r.klass = (int) d;
    p->digits.push_back(r);
  }
  for (float a : analog) {
    RoiResult r;
    r.value = a;
    p->analogs.push_back(r);
  }
  p->evaluator.config.check_digit_increase_consistency = checkConsistency;
  p->evaluator.config.extended_resolution = extendedResolution;
  p->evaluator.config.decimal_shift = decimal_shift;
  return p;
}

std::string process_doFlow(UnderTestPost *p) {
  TEST_ASSERT_TRUE(p->doFlow(""));
  return p->getReadout(0);
}

std::string process_doFlow(std::vector<float> analog, std::vector<float> digits, t_CNNType digType,
                           bool checkConsistency, bool extendedResolution, int decimal_shift) {
  UnderTestPost *p = init_do_flow(analog, digits, digType, checkConsistency, extendedResolution, decimal_shift);
  std::string r = process_doFlow(p);
  delete p;
  return r;
}

void setPreValue(UnderTestPost *p, double v) {
  if (v > 0)
    p->evaluator.set_previous_value(v, p->now - 60);
}
void setAllowNegatives(UnderTestPost *p, bool v) { p->evaluator.config.allow_negative_rates = v; }
void setAnalogdigitTransistionStart(UnderTestPost *p, float v) {
  if (v != 0)
    p->evaluator.config.analog_to_digit_transition_start = v;
}
void setContinuousLastDigit(UnderTestPost *p, bool v) { p->evaluator.config.continuous_last_digit = v; }
