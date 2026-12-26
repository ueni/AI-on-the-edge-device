/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 * SPDX-FileCopyrightText: jomjol and the contributors of AI-on-the-edge-device <https://github.com/jomjol/AI-on-the-edge-device>
 *
 * SPDX-License-Identifier: LicenseRef-AI-on-the-edge-Dual-Use
 */

#pragma once

// Platform independent readout logic of AI-on-the-edge-device.
//
// This is a port of the evaluation code of ClassFlowCNNGeneral (getReadout and the
// PointerEval* helpers) and of ClassFlowPostProcessing (doFlow). It has no dependency
// on ESP-IDF or ESPHome so that it can be unit tested on the host
// (see esphome/tests/readout).

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace esphome::ai_on_the_edge {

/// The kind of model, determines how the output tensor is interpreted.
enum class ModelType : uint8_t {
  AUTO = 0,        ///< Detect from the output tensor shape
  ANALOG,          ///< 2 outputs (sin/cos) -> continuous 0..10 (ana-cont-*)
  ANALOG100,       ///< 100 classes, 32x32 input -> 0.0..9.9 (ana-class100-*)
  DIGIT,           ///< 11 classes (0..9, N) (dig-class11-*)
  DIGIT_HYBRID10,  ///< 10 outputs, continuous digit 0..10 (dig-cont-*), "DoubleHyprid10"
  DIGIT100,        ///< 100 classes -> 0.0..9.9 (dig-class100-*)
  NONE,
};

const char *model_type_to_string(ModelType type);

/// Result of the neural network for one region of interest.
struct RoiResult {
  float value{-1.0f};  ///< continuous result (0.0..<10.0) or -1 for "not a number"
  int klass{-1};       ///< class result for ModelType::DIGIT (0..9, 10 = N)
  bool reject{false};  ///< rejected because the fit was below the threshold
};

// Tuning constants (defines.h of the original firmware)
static constexpr float ANALOG_ERROR = 3.0f;
static constexpr float DIGIT_UNCERTAINTY = 0.2f;
static constexpr int DIGIT_BAND = 3;
static constexpr float DIGIT_TRANSITION_AREA_PREDECESSOR = 0.7f;
static constexpr float DIGIT_TRANSITION_AREA_FORWARD = 9.7f;

int pointer_eval_analog(float number, int numeral_preceder);
int pointer_eval_analog_to_digit(float number, float numeral_preceder, int eval_predecessors,
                                 float analog_to_digit_transition_start, bool continuous_last_digit = false);
int pointer_eval_hybrid(float number, float number_of_predecessors, int eval_predecessors,
                        bool analog_predecessors = false, float analog_to_digit_transition_start = 9.2f,
                        bool continuous_last_digit = false);

/// Whether the model type supports extended resolution (all but DIGIT).
bool supports_extended_resolution(ModelType type);

/// Convert the ROI results of one model into a string of digits ("N" for unknown).
/// Port of ClassFlowCNNGeneral::getReadout().
std::string get_readout(ModelType type, const std::vector<RoiResult> &rois, bool extended_resolution = false,
                        int prev = -1, float before_narrow_analog = -1.0f,
                        float analog_to_digit_transition_start = 9.2f, bool continuous_last_digit = false);

/// Comma separated raw values of every ROI. Port of ClassFlowCNNGeneral::getReadoutRawString().
std::string get_readout_raw_string(ModelType type, const std::vector<RoiResult> &rois);

std::string round_output(double value, int decimals);
std::string shift_decimal(std::string in, int decimal_shift);
std::string replace_n(std::string input, double previous_value);
double check_digit_consistency(double input, int decimal_shift, bool is_analog, double previous_value);

enum class RateType : uint8_t {
  ABSOLUTE_CHANGE = 0,  ///< max_rate compares to the plain value difference
  RATE_CHANGE,          ///< max_rate compares to the difference per minute
};

/// Settings of one meter value ("NUMBER" in the original firmware).
struct NumberConfig {
  int decimal_shift{0};
  float analog_to_digit_transition_start{9.2f};
  /// The last digit drum rolls continuously with the first analog pointer (drum = digit + pointer/10)
  bool continuous_last_digit{false};
  int change_rate_threshold{2};
  bool use_previous_value{true};
  bool allow_negative_rates{false};
  bool use_max_rate{false};
  double max_rate{0.1};
  RateType max_rate_type{RateType::ABSOLUTE_CHANGE};
  bool extended_resolution{false};
  bool ignore_leading_nan{false};
  bool check_digit_increase_consistency{false};
};

/// Output of one evaluation round.
struct NumberResult {
  bool valid{false};          ///< value holds a new reading
  double value{0};            ///< corrected value (or previous value on error)
  std::string value_str;      ///< value formatted with `decimals` decimals; empty on error
  std::string raw;            ///< raw value as read, with 'N' for unknown digits
  double rate{0};             ///< change per minute
  bool rate_valid{false};
  double change{0};           ///< absolute change to the previous value
  int decimals{0};            ///< number of decimal places
  std::string error;          ///< "no error" or description of the problem
};

/// Holds the state (previous value) of one meter and evaluates new readings.
/// Port of ClassFlowPostProcessing::doFlow() for one NUMBER.
class NumberEvaluator {
 public:
  NumberConfig config;

  /// Evaluate a new round. Pass an empty vector for a missing ROI group.
  NumberResult evaluate(ModelType digit_type, const std::vector<RoiResult> &digits, ModelType analog_type,
                        const std::vector<RoiResult> &analogs, time_t now);

  void set_previous_value(double value, time_t timestamp) {
    this->previous_value_ = value;
    this->previous_value_time_ = timestamp;
    this->previous_value_valid_ = true;
  }
  void clear_previous_value() { this->previous_value_valid_ = false; }
  bool has_previous_value() const { return this->previous_value_valid_; }
  double get_previous_value() const { return this->previous_value_; }
  time_t get_previous_value_time() const { return this->previous_value_time_; }

  /// Number of decimals of the result for the given ROI configuration.
  int compute_decimals(ModelType digit_type, size_t num_digits, ModelType analog_type, size_t num_analogs,
                       int *decimal_shift_out = nullptr) const;

 protected:
  double previous_value_{0};
  time_t previous_value_time_{0};
  bool previous_value_valid_{false};
};

}  // namespace esphome::ai_on_the_edge
