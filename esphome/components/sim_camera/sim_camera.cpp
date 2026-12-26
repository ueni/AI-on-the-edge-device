// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sim_camera.h"

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::sim_camera {

static const char *const TAG = "sim_camera";

void SimCamera::dump_config() {
  ESP_LOGCONFIG(TAG,
                "Simulated camera:\n"
                "  Images: %u\n"
                "  Delay: %u ms",
                (unsigned) this->images_.size(), (unsigned) this->delay_);
}

void SimCamera::request_image(camera::CameraRequester requester) {
  if (this->requesters_ == 0)
    this->request_time_ = millis();
  this->requesters_ |= (1 << requester);
}

void SimCamera::loop() {
  if (this->requesters_ == 0 || this->images_.empty() || millis() - this->request_time_ < this->delay_)
    return;
  const Image &img = this->images_[this->next_];
  ESP_LOGD(TAG, "Delivering image %u (%u bytes)", (unsigned) this->next_, (unsigned) img.len);
  this->next_ = (this->next_ + 1) % this->images_.size();
  auto image = std::make_shared<SimCameraImage>(img.data, img.len, this->requesters_);
  this->requesters_ = 0;
  for (auto *listener : this->listeners_)
    listener->on_camera_image(image);
}

}  // namespace esphome::sim_camera
