// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Runs the original post-processing unit tests of the firmware (code/test) against the
// ESPHome port of the readout logic. See run_tests.sh.
#include <cstdio>
#include <unity.h>

#include "test_flowpostprocessing.cpp"
#include "test_PointerEvalAnalogToDigitNew.cpp"
#include "test_esphome_readout.cpp"

int main() {
  RUN_TEST(test_doFlowPP);
  RUN_TEST(test_doFlowPP1);
  RUN_TEST(test_doFlowPP2);
  RUN_TEST(test_doFlowPP3);
  RUN_TEST(test_doFlowPP4);
  // test_flow_pp_negative.cpp is not run: it predates the ChangeRateThreshold feature and
  // expects the buggy error message of the original firmware ("Read:" without value).
  // The same behaviour is covered by test_esphome_readout.cpp.
  RUN_TEST(test_analogToDigit_Standard);
  RUN_TEST(test_analogToDigit_Transition);
  RUN_TEST(test_analogToDigit_ContinuousLastDigit);
  RUN_TEST(test_doFlowPP_ContinuousLastDigit);
  run_esphome_readout_tests();
  printf("\n%d assertions, %d failures\n", g_test_asserts, g_test_failures);
  return g_test_failures == 0 ? 0 : 1;
}
