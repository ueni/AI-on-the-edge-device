/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once
// Minimal stand-in for the Unity test framework, enough for the original firmware tests.
#include <cstdio>
#include <cstring>
#include <string>

extern int g_test_failures;
extern int g_test_asserts;
extern const char *g_current_test;

#define TEST_ASSERT_EQUAL_STRING(expected, actual)                                                     \
  do {                                                                                                 \
    g_test_asserts++;                                                                                  \
    std::string _e = (expected), _a = (actual);                                                        \
    if (_e != _a) {                                                                                    \
      g_test_failures++;                                                                               \
      printf("  FAIL %s (%s:%d): expected \"%s\" got \"%s\"\n", g_current_test, __FILE__, __LINE__,    \
             _e.c_str(), _a.c_str());                                                                  \
    }                                                                                                  \
  } while (0)

#define TEST_ASSERT_EQUAL_INT(expected, actual)                                                        \
  do {                                                                                                 \
    g_test_asserts++;                                                                                  \
    long _e = (expected), _a = (actual);                                                               \
    if (_e != _a) {                                                                                    \
      g_test_failures++;                                                                               \
      printf("  FAIL %s (%s:%d): expected %ld got %ld\n", g_current_test, __FILE__, __LINE__, _e, _a); \
    }                                                                                                  \
  } while (0)

#define TEST_ASSERT_TRUE(cond) TEST_ASSERT_EQUAL_INT(1, (cond) ? 1 : 0)

#define RUN_TEST(fn)                 \
  do {                               \
    g_current_test = #fn;            \
    int _before = g_test_failures;   \
    fn();                            \
    printf("%s %s\n", g_test_failures == _before ? "PASS" : "FAIL", #fn); \
  } while (0)
