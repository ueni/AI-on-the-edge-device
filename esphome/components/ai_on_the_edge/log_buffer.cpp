// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "log_buffer.h"

#ifdef USE_ESP32

#include <algorithm>
#include <cstring>

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "esphome/core/hal.h"
#ifdef USE_LOGGER
#include "esphome/components/logger/logger.h"
#endif

namespace esphome::ai_on_the_edge {

void LogBuffer::start(size_t size) {
#if defined(USE_LOGGER) && defined(USE_LOG_LISTENERS)
  this->buf_ = (char *) heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (this->buf_ == nullptr)
    return;
  this->size_ = size;
  this->mutex_ = xSemaphoreCreateMutex();
  if (logger::global_logger != nullptr)
    logger::global_logger->add_log_callback(this, LogBuffer::on_log_);
#endif
}

void LogBuffer::on_log_(void *self, uint8_t level, const char *tag, const char *message, size_t len) {
  auto *lb = static_cast<LogBuffer *>(self);
  if (lb->buf_ == nullptr)
    return;
  // "12.345 " + the formatted line (it carries level and tag) without colour codes. Little stack:
  // the line may come from the web server task, which has little left.
  char prefix[16];  // without snprintf (stack)
  uint32_t ms = millis();
  int n = sizeof(prefix);
  prefix[--n] = ' ';
  for (int d = 0; d < 4 || ms != 0; d++) {
    if (d == 3)
      prefix[--n] = '.';
    prefix[--n] = (char) ('0' + ms % 10);
    ms /= 10;
  }
  if (xSemaphoreTake((SemaphoreHandle_t) lb->mutex_, pdMS_TO_TICKS(20)) != pdTRUE)
    return;
  lb->append_(prefix + n, sizeof(prefix) - n);
  size_t start = 0;
  for (size_t i = 0; i < len; i++) {
    if (message[i] != '\033')
      continue;
    lb->append_(message + start, i - start);
    while (i < len && message[i] != 'm')  // ESC [ ... m
      i++;
    start = i + 1;
  }
  if (start < len)
    lb->append_(message + start, len - start);
  lb->append_("\n", 1);
  xSemaphoreGive((SemaphoreHandle_t) lb->mutex_);
}

void LogBuffer::append_(const char *data, size_t len) {
  while (len > 0) {
    const size_t chunk = std::min(len, this->size_ - this->head_);
    memcpy(this->buf_ + this->head_, data, chunk);
    this->head_ += chunk;
    data += chunk;
    len -= chunk;
    if (this->head_ == this->size_) {
      this->head_ = 0;
      this->wrapped_ = true;
    }
  }
}

std::string LogBuffer::text() const {
  std::string out;
  if (this->buf_ == nullptr)
    return "Log buffer not available\n";
  xSemaphoreTake((SemaphoreHandle_t) this->mutex_, portMAX_DELAY);
  if (this->wrapped_) {
    out.assign(this->buf_ + this->head_, this->size_ - this->head_);
    // the first line is cut: start after its end
    const size_t nl = out.find('\n');
    out.erase(0, nl == std::string::npos ? 0 : nl + 1);
  }
  out.append(this->buf_, this->head_);
  xSemaphoreGive((SemaphoreHandle_t) this->mutex_);
  return out;
}

}  // namespace esphome::ai_on_the_edge

#endif
