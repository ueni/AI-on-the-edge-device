// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Additional tests for the ESPHome specific parts of the readout logic.
#include "readout.h"

using namespace esphome::ai_on_the_edge;

static RoiResult roi(float v) {
  RoiResult r;
  r.value = v;
  r.klass = (int) v;
  return r;
}

static void test_previous_value_replaces_n() {
  NumberEvaluator ev;
  ev.set_previous_value(123.4, 1000);
  RoiResult unknown;  // value -1 -> "N"
  auto res = ev.evaluate(ModelType::DIGIT100, {roi(1.0), unknown, roi(3.0)}, ModelType::ANALOG100, {roi(4.5)}, 1060);
  TEST_ASSERT_EQUAL_STRING("123.4", res.value_str);
  TEST_ASSERT_EQUAL_STRING("1N3.4", res.raw);
}

static void test_n_without_previous_value() {
  NumberEvaluator ev;
  RoiResult unknown;
  auto res = ev.evaluate(ModelType::DIGIT100, {roi(1.0), unknown}, ModelType::NONE, {}, 1000);
  TEST_ASSERT_TRUE(!res.valid);
  TEST_ASSERT_EQUAL_STRING("", res.value_str);
}

static void test_rate_and_max_rate() {
  NumberEvaluator ev;
  ev.config.use_max_rate = true;
  ev.config.max_rate = 0.5;
  ev.set_previous_value(10.0, 0);
  auto res = ev.evaluate(ModelType::DIGIT100, {roi(1.0), roi(0.0)}, ModelType::ANALOG100, {roi(3.0)}, 120);
  TEST_ASSERT_EQUAL_STRING("10.3", res.value_str);
  TEST_ASSERT_EQUAL_INT(1, res.rate_valid);
  TEST_ASSERT_EQUAL_INT(150, (int) (res.rate * 1000 + 0.5));  // 0.3 per 2 min
  // too large a jump is rejected and keeps the previous value
  res = ev.evaluate(ModelType::DIGIT100, {roi(1.0), roi(2.0)}, ModelType::ANALOG100, {roi(0.0)}, 240);
  TEST_ASSERT_TRUE(!res.valid);
  TEST_ASSERT_EQUAL_INT(103, (int) (ev.get_previous_value() * 10 + 0.5));
}

static void test_digit_class11() {
  NumberEvaluator ev;
  RoiResult n;
  n.klass = 10;
  auto res = ev.evaluate(ModelType::DIGIT, {roi(4), roi(2)}, ModelType::NONE, {}, 0);
  TEST_ASSERT_EQUAL_STRING("42", res.value_str);
  res = ev.evaluate(ModelType::DIGIT, {roi(4), n}, ModelType::NONE, {}, 60);
  TEST_ASSERT_EQUAL_STRING("42", res.value_str);  // N replaced by previous value
}

static void test_shift_decimal() {
  TEST_ASSERT_EQUAL_STRING("1.234", shift_decimal("1234", -3));
  TEST_ASSERT_EQUAL_STRING("0.0012", shift_decimal("12", -4));
  TEST_ASSERT_EQUAL_STRING("12300", shift_decimal("123", 2));
  TEST_ASSERT_EQUAL_STRING("123.45", shift_decimal("12.345", 1));
}

// Port of test_flow_pp_negative.cpp with the ChangeRateThreshold (default 2) taken into account
static void test_negative_rates() {
  auto make = [](bool extended, bool allow_negative, double pre) {
    NumberEvaluator ev;
    ev.config.extended_resolution = extended;
    ev.config.allow_negative_rates = allow_negative;
    ev.set_previous_value(pre, 0);
    return ev;
  };
  std::vector<RoiResult> digits = {roi(1.2), roi(6.7)};
  std::vector<RoiResult> analogs = {roi(9.5), roi(8.4)};

  auto ev = make(false, false, 16.98);
  auto res = ev.evaluate(ModelType::DIGIT100, digits, ModelType::ANALOG100, analogs, 60);
  TEST_ASSERT_EQUAL_STRING("no error", res.error);
  TEST_ASSERT_EQUAL_STRING("16.98", res.value_str);

  // within ChangeRateThreshold (2 on the last digit): previous value is kept, no error
  ev = make(true, false, 16.985);
  res = ev.evaluate(ModelType::DIGIT100, digits, ModelType::ANALOG100, analogs, 60);
  TEST_ASSERT_EQUAL_STRING("no error", res.error);
  TEST_ASSERT_EQUAL_STRING("16.985", res.value_str);

  // outside the tolerance: negative rate error, no value
  ev = make(true, false, 16.988);
  res = ev.evaluate(ModelType::DIGIT100, digits, ModelType::ANALOG100, analogs, 60);
  TEST_ASSERT_EQUAL_STRING("Neg. Rate - Read: 16.984 - Raw: 16.984 - Pre: 16.988", res.error);
  TEST_ASSERT_EQUAL_STRING("", res.value_str);

  ev = make(false, false, 17.01);
  res = ev.evaluate(ModelType::DIGIT100, digits, ModelType::ANALOG100, analogs, 60);
  TEST_ASSERT_EQUAL_STRING("Neg. Rate - Read: 16.98 - Raw: 16.98 - Pre: 17.01", res.error);

  // negative rates allowed: value is taken
  ev = make(false, true, 17.99);
  res = ev.evaluate(ModelType::DIGIT100, digits, ModelType::ANALOG100, analogs, 60);
  TEST_ASSERT_EQUAL_STRING("no error", res.error);
  TEST_ASSERT_EQUAL_STRING("16.98", res.value_str);

  // https://github.com/jomjol/AI-on-the-edge-device/issues/2145#issuecomment-1461899094
  ev = make(false, false, 22018.09);
  ev.config.decimal_shift = -2;
  res = ev.evaluate(ModelType::DIGIT100, {roi(2.0), roi(2.0), roi(0.0), roi(1.0), roi(7.2), roi(9.0), roi(8.0)},
                    ModelType::NONE, {}, 60);
  TEST_ASSERT_EQUAL_STRING("", res.value_str);
  TEST_ASSERT_EQUAL_STRING("Neg. Rate - Read: 22017.98 - Raw: 22017.98 - Pre: 22018.09", res.error);
}

// RATE_CHANGE without a valid rate (no time passed, e.g. clock not set): the absolute change is
// checked instead of letting any value through
static void test_max_rate_without_valid_rate() {
  NumberEvaluator ev;
  ev.config.use_max_rate = true;
  ev.config.max_rate_type = RateType::RATE_CHANGE;
  ev.config.max_rate = 0.5;
  ev.set_previous_value(10.0, 100);
  auto res = ev.evaluate(ModelType::DIGIT100, {roi(1.0), roi(2.0)}, ModelType::ANALOG100, {roi(0.0)}, 100);
  TEST_ASSERT_TRUE(!res.valid);  // 12.0 - 10.0 > 0.5
  res = ev.evaluate(ModelType::DIGIT100, {roi(1.0), roi(0.0)}, ModelType::ANALOG100, {roi(3.0)}, 100);
  TEST_ASSERT_EQUAL_STRING("10.3", res.value_str);  // 0.3 <= 0.5
  TEST_ASSERT_TRUE(!res.rate_valid);
}

static void run_esphome_readout_tests() {
  RUN_TEST(test_max_rate_without_valid_rate);
  RUN_TEST(test_negative_rates);
  RUN_TEST(test_previous_value_replaces_n);
  RUN_TEST(test_n_without_previous_value);
  RUN_TEST(test_rate_and_max_rate);
  RUN_TEST(test_digit_class11);
  RUN_TEST(test_shift_decimal);
}
