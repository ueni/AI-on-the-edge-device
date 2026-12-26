/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

// The last log lines in PSRAM, served at /setup/log: the log without a serial cable (the API needs
// Home Assistant's key, and the captive portal covers /events while the access point runs).

#include "esphome/core/defines.h"

#ifdef USE_ESP32

#include <cstddef>
#include <cstdint>
#include <string>

namespace esphome::ai_on_the_edge {

class LogBuffer {
 public:
  /// Registers with the logger; call before App.setup() so the boot is in it as well
  void start(size_t size);
  /// The buffered lines, oldest first
  std::string text() const;

 protected:
  static void on_log_(void *self, uint8_t level, const char *tag, const char *message, size_t len);
  void append_(const char *data, size_t len);

  char *buf_{nullptr};
  size_t size_{0};
  size_t head_{0};  ///< next write position
  bool wrapped_{false};
  void *mutex_{nullptr};
};

}  // namespace esphome::ai_on_the_edge

#endif
