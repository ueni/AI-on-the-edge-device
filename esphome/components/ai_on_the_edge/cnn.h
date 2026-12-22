#pragma once

#ifdef USE_ESP32

#include <cstddef>
#include <cstdint>
#include <memory>

#include "image.h"
#include "readout.h"

namespace tflite {
class MicroInterpreter;
class Model;
}  // namespace tflite

namespace esphome::ai_on_the_edge {

/// Runs one TFLite model (digit or analog) on the regions of interest.
/// Port of CTfLiteClass and the evaluation part of ClassFlowCNNGeneral::doNeuralNetwork.
class CnnModel {
 public:
  CnnModel(const uint8_t *model_data, size_t model_size, ModelType type, float good_threshold)
      : model_data_(model_data), model_size_(model_size), type_(type), good_threshold_(good_threshold) {}
  ~CnnModel();

  /// Load the model into the (shared) tensor arena and detect type and input size.
  bool load(uint8_t *arena, size_t arena_size);
  /// Free the interpreter (keeps the detected parameters).
  void unload();
  bool is_loaded() const { return this->interpreter_ != nullptr; }

  /// Evaluate one ROI image, which must have the input size of the model.
  RoiResult evaluate(const RgbImage &roi, bool ccw);

  ModelType type() const { return this->type_; }
  int input_width() const { return this->input_width_; }
  int input_height() const { return this->input_height_; }
  int input_channels() const { return this->input_channels_; }
  size_t arena_used() const { return this->arena_used_; }

 protected:
  bool fill_input_(const RgbImage &roi);
  float output_(int index) const;
  int output_count_() const;
  int argmax_(int from, int to) const;

  const uint8_t *model_data_;
  size_t model_size_;
  ModelType type_;
  float good_threshold_;

  const tflite::Model *model_{nullptr};
  tflite::MicroInterpreter *interpreter_{nullptr};
  int input_width_{0};
  int input_height_{0};
  int input_channels_{3};
  size_t arena_used_{0};
};

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
