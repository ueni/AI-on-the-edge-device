/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <memory>
#include <vector>

#include "esphome/components/camera/camera.h"
#include "esphome/core/component.h"

namespace esphome::sim_camera {

/// A picture from flash, handed to the camera listeners.
class SimCameraImage : public camera::CameraImage {
 public:
  SimCameraImage(const uint8_t *data, size_t len, uint8_t requesters)
      : data_(data), len_(len), requesters_(requesters) {}
  uint8_t *get_data_buffer() override { return const_cast<uint8_t *>(this->data_); }
  size_t get_data_length() override { return this->len_; }
  bool was_requested_by(camera::CameraRequester requester) const override {
    return (this->requesters_ & (1 << requester)) != 0;
  }

 protected:
  const uint8_t *data_;
  size_t len_;
  uint8_t requesters_;
};

class SimCameraImageReader : public camera::CameraImageReader {
 public:
  void set_image(std::shared_ptr<camera::CameraImage> image) override {
    this->image_ = std::move(image);
    this->offset_ = 0;
  }
  size_t available() const override { return this->image_ ? this->image_->get_data_length() - this->offset_ : 0; }
  uint8_t *peek_data_buffer() override { return this->image_->get_data_buffer() + this->offset_; }
  void consume_data(size_t consumed) override { this->offset_ += consumed; }
  void return_image() override { this->image_.reset(); }

 protected:
  std::shared_ptr<camera::CameraImage> image_;
  size_t offset_{0};
};

/// Camera for the emulation (QEMU): returns the configured JPEG files in turn.
class SimCamera : public camera::Camera {
 public:
  void setup() override {}
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void add_image(const uint8_t *data, size_t len) { this->images_.push_back({data, len}); }
  void set_delay(uint32_t ms) { this->delay_ = ms; }

  void add_listener(camera::CameraListener *listener) override { this->listeners_.push_back(listener); }
  camera::CameraImageReader *create_image_reader() override { return new SimCameraImageReader; }  // NOLINT
  void request_image(camera::CameraRequester requester) override;
  void start_stream(camera::CameraRequester requester) override { this->request_image(requester); }
  void stop_stream(camera::CameraRequester requester) override {}

 protected:
  struct Image {
    const uint8_t *data;
    size_t len;
  };
  std::vector<Image> images_;
  std::vector<camera::CameraListener *> listeners_;
  size_t next_{0};
  uint8_t requesters_{0};
  uint32_t request_time_{0};
  uint32_t delay_{200};
};

}  // namespace esphome::sim_camera
