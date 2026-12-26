// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
// SPDX-FileCopyrightText: jomjol and the contributors of AI-on-the-edge-device <https://github.com/jomjol/AI-on-the-edge-device>
//
// SPDX-License-Identifier: LicenseRef-AI-on-the-edge-Dual-Use

#include "readout.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace esphome::ai_on_the_edge {

const char *model_type_to_string(ModelType type) {
  switch (type) {
    case ModelType::AUTO:
      return "auto";
    case ModelType::ANALOG:
      return "analog";
    case ModelType::ANALOG100:
      return "analog100";
    case ModelType::DIGIT:
      return "digit";
    case ModelType::DIGIT_HYBRID10:
      return "digit_hybrid10";
    case ModelType::DIGIT100:
      return "digit100";
    case ModelType::NONE:
    default:
      return "none";
  }
}

static std::string int_to_string(int value) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%d", value);
  return buf;
}

// ---------------------------------------------------------------------------------------------
// Evaluation of single pointers / digits (ClassFlowCNNGeneral::PointerEval*)
// ---------------------------------------------------------------------------------------------

int pointer_eval_hybrid(float number, float number_of_predecessors, int eval_predecessors, bool analog_predecessors,
                        float analog_to_digit_transition_start, bool continuous_last_digit) {
  int result;
  int result_after_decimal_point = ((int) floor(number * 10)) % 10;
  int result_before_decimal_point = ((int) floor(number) + 10) % 10;

  if (eval_predecessors < 0) {
    // First digit: no special transition logic needed, use the recognition as is.
    // Note: same expression as the original firmware ("number + 10 % 10" == "number + 0").
    result = (int) ((int) trunc(round((number + 10 % 10) * 100))) / 100;
    return result;
  }

  if (analog_predecessors) {
    return pointer_eval_analog_to_digit(number, number_of_predecessors, eval_predecessors,
                                        analog_to_digit_transition_start, continuous_last_digit);
  }

  if ((number_of_predecessors >= DIGIT_TRANSITION_AREA_PREDECESSOR) &&
      (number_of_predecessors <= (10.0f - DIGIT_TRANSITION_AREA_PREDECESSOR))) {
    // No digit change, because the predecessor is far enough away -> round
    if ((result_after_decimal_point <= DIGIT_BAND) || (result_after_decimal_point >= (10 - DIGIT_BAND))) {
      result = ((int) round(number) + 10) % 10;
    } else {
      result = ((int) trunc(number) + 10) % 10;
    }
    return result;
  }

  // Zero crossing at the predecessor has taken place -> round up (2.8 -> 3, but also 3.1 -> 3)
  if (eval_predecessors <= 1) {
    if (result_after_decimal_point > 5) {
      // The current digit has no zero crossing yet, but the predecessor has
      result = (result_before_decimal_point + 1) % 10;
    } else {
      result = result_before_decimal_point % 10;
    }
    return result;
  }

  // Remains only >= 9.x -> no zero crossing yet
  if (DIGIT_TRANSITION_AREA_FORWARD >= number_of_predecessors || result_after_decimal_point >= 4) {
    result = result_before_decimal_point % 10;
  } else {
    // current digit runs ahead of the predecessor (9.x), reduce by one
    result = (result_before_decimal_point - 1 + 10) % 10;
  }
  return result;
}

int pointer_eval_analog_to_digit(float number, float numeral_preceder, int eval_predecessors,
                                 float analog_to_digit_transition_start, bool continuous_last_digit) {
  // Drum geared continuously to the first analog pointer: its position is digit + pointer/10, so there is
  // no step to detect. Remove the pointer's share and round (tolerates +/-0.5, wraps 9 <-> 0).
  if (continuous_last_digit) {
    float pointer = numeral_preceder;
    // Near 0 the pointer can be read on the wrong side; the analog evaluation (eval_predecessors) decided
    // the side already: 9.8 evaluated as 0 -> -0.2, 0.1 evaluated as 9 -> 10.1
    if (eval_predecessors >= 0) {
      int pointer_before_decimal_point = (int) floor(pointer);
      if (pointer_before_decimal_point - eval_predecessors >= 5) {
        pointer -= 10;
      } else if (eval_predecessors - pointer_before_decimal_point >= 5) {
        pointer += 10;
      }
    }
    return ((int) round(number - pointer / 10.0) + 10) % 10;
  }

  int result;
  int result_after_decimal_point = ((int) floor(number * 10)) % 10;
  int result_before_decimal_point = ((int) floor(number) + 10) % 10;
  bool rounded_up = false;

  if ((result_after_decimal_point >= (10 - DIGIT_UNCERTAINTY * 10)) ||
      (eval_predecessors <= 4 && result_after_decimal_point >= 6)) {
    result = (int) (round(number) + 10) % 10;
    rounded_up = true;
    result_after_decimal_point = ((int) floor(result * 10)) % 10;
    result_before_decimal_point = ((int) floor(result) + 10) % 10;
  } else {
    result = (int) ((int) trunc(number) + 10) % 10;
  }

  // No zero crossing has taken place yet
  if ((eval_predecessors >= 6 &&
       (numeral_preceder > analog_to_digit_transition_start || numeral_preceder <= 0.2f) && rounded_up)) {
    result = ((result_before_decimal_point + 10) - 1) % 10;
  }

  return result;
}

int pointer_eval_analog(float number, int numeral_preceder) {
  if (numeral_preceder == -1) {
    return (int) floor(number);
  }

  float number_min = number - ANALOG_ERROR / 10.0f;
  float number_max = number + ANALOG_ERROR / 10.0f;

  if ((int) floor(number_max) - (int) floor(number_min) != 0) {
    if (numeral_preceder <= ANALOG_ERROR) {
      return ((int) floor(number_max) + 10) % 10;
    }
    if (numeral_preceder >= 10 - ANALOG_ERROR) {
      return ((int) floor(number_min) + 10) % 10;
    }
  }

  return ((int) floor(number) + 10) % 10;
}

bool supports_extended_resolution(ModelType type) { return type != ModelType::DIGIT; }

std::string get_readout(ModelType type, const std::vector<RoiResult> &rois, bool extended_resolution, int prev,
                        float before_narrow_analog, float analog_to_digit_transition_start,
                        bool continuous_last_digit) {
  std::string result;
  if (rois.empty())
    return result;

  const int last = (int) rois.size() - 1;

  if (type == ModelType::ANALOG || type == ModelType::ANALOG100) {
    float number = rois[last].value;
    int result_after_decimal_point = ((int) floor(number * 10) + 10) % 10;

    prev = pointer_eval_analog(number, prev);
    result = int_to_string(prev);

    if (extended_resolution)
      result += int_to_string(result_after_decimal_point);

    for (int i = last - 1; i >= 0; --i) {
      prev = pointer_eval_analog(rois[i].value, prev);
      result = int_to_string(prev) + result;
    }
    return result;
  }

  if (type == ModelType::DIGIT) {
    for (const auto &roi : rois) {
      if (roi.klass >= 0 && roi.klass < 10) {
        result += int_to_string(roi.klass);
      } else {
        result += "N";
      }
    }
    return result;
  }

  if (type == ModelType::DIGIT_HYBRID10 || type == ModelType::DIGIT100) {
    float number = rois[last].value;
    if (number >= 0 && number < 10) {
      if (extended_resolution) {
        // only set if it is the first digit (no analog before)
        int result_after_decimal_point = ((int) floor(number * 10)) % 10;
        int result_before_decimal_point = ((int) floor(number)) % 10;
        result = int_to_string(result_before_decimal_point) + int_to_string(result_after_decimal_point);
        prev = result_before_decimal_point;
      } else {
        if (before_narrow_analog >= 0) {
          prev = pointer_eval_hybrid(number, before_narrow_analog, prev, true, analog_to_digit_transition_start,
                                     continuous_last_digit);
        } else {
          prev = pointer_eval_hybrid(number, prev, prev);
        }
        // a number greater than 9.994999 returns a 10
        if (prev >= 0 && prev < 10) {
          result = int_to_string(prev);
        } else {
          result = "N";
        }
      }
    } else {
      result = "N";
      if (extended_resolution)
        result = "NN";
    }

    for (int i = last - 1; i >= 0; --i) {
      if (rois[i].value >= 0 && rois[i].value < 10) {
        prev = pointer_eval_hybrid(rois[i].value, rois[i + 1].value, prev);
        result = int_to_string(prev) + result;
      } else {
        prev = -1;
        result = "N" + result;
      }
    }
    return result;
  }

  return result;
}

std::string get_readout_raw_string(ModelType type, const std::vector<RoiResult> &rois) {
  std::string rt;
  for (const auto &roi : rois) {
    if (!rt.empty())
      rt += ",";
    if (type == ModelType::DIGIT) {
      rt += (roi.klass >= 10 || roi.klass < 0) ? std::string("N") : round_output(roi.klass, 0);
    } else {
      rt += round_output(roi.value, 1);
    }
  }
  return rt;
}

// ---------------------------------------------------------------------------------------------
// Post processing helpers (ClassFlowPostProcessing / Helper.cpp)
// ---------------------------------------------------------------------------------------------

std::string round_output(double value, int decimals) {
  char buf[48];
  if (decimals > 0) {
    snprintf(buf, sizeof(buf), "%.*f", decimals, value);
  } else {
    snprintf(buf, sizeof(buf), "%d", (int) value);
  }
  return buf;
}

std::string shift_decimal(std::string in, int decimal_shift) {
  if (decimal_shift == 0)
    return in;

  int pos_dec_org;
  size_t pos = in.find('.');
  if (pos == std::string::npos) {
    pos_dec_org = (int) in.length();
  } else {
    pos_dec_org = (int) pos;
    in.erase(pos, 1);
  }

  int pos_dec_new = pos_dec_org + decimal_shift;

  // decimal point is before the first digit
  if (pos_dec_new <= 0) {
    for (int i = 0; i > pos_dec_new; --i)
      in.insert(0, "0");
    return "0." + in;
  }

  // decimal point is after the string (123 -> 1230)
  if (pos_dec_new > (int) in.length()) {
    for (int i = (int) in.length(); i < pos_dec_new; ++i)
      in.push_back('0');
    return in;
  }

  return in.substr(0, pos_dec_new) + "." + in.substr(pos_dec_new);
}

std::string replace_n(std::string input, double previous_value) {
  size_t pos_n = input.find('N');
  size_t pos_point = input.find('.');
  if (pos_point == std::string::npos)
    pos_point = input.length();

  while (pos_n != std::string::npos) {
    int pot;
    if (pos_n < pos_point) {
      pot = (int) pos_point - (int) pos_n - 1;
    } else {
      pot = (int) pos_point - (int) pos_n;
    }
    float zw = previous_value / pow(10, pot);
    int digit = ((int) zw) % 10;
    input[pos_n] = (char) ('0' + digit);
    pos_n = input.find('N');
  }
  return input;
}

double check_digit_consistency(double input, int decimal_shift, bool is_analog, double previous_value) {
  int pot = decimal_shift;
  // if there are no analog values, the last digit cannot be evaluated
  if (!is_analog)
    pot++;

  int pot_max = ((int) log10(input)) + 1;

  while (pot <= pot_max) {
    float zw = input / pow(10, pot - 1);
    int aktdigit_before = ((int) zw) % 10;
    zw = previous_value / pow(10, pot - 1);
    int olddigit_before = ((int) zw) % 10;

    zw = input / pow(10, pot);
    int aktdigit = ((int) zw) % 10;
    zw = previous_value / pow(10, pot);
    int olddigit = ((int) zw) % 10;

    bool no_zero_crossing = (olddigit_before <= aktdigit_before);

    if (no_zero_crossing) {
      if (aktdigit != olddigit) {
        // new digit is replaced by the old digit
        input = input + ((float) (olddigit - aktdigit)) * pow(10, pot);
      }
    } else {
      // despite zero crossing, digit was not incremented -> add 1
      if (aktdigit == olddigit) {
        input = input + ((float) (1)) * pow(10, pot);
      }
    }
    pot++;
  }
  return input;
}

// ---------------------------------------------------------------------------------------------
// NumberEvaluator
// ---------------------------------------------------------------------------------------------

int NumberEvaluator::compute_decimals(ModelType digit_type, size_t num_digits, ModelType analog_type,
                                      size_t num_analogs, int *decimal_shift_out) const {
  int decimal_shift = this->config.decimal_shift;
  int decimals = 0;
  const bool has_digits = num_digits > 0;
  const bool has_analogs = num_analogs > 0;

  if (has_digits && !has_analogs) {
    if (this->config.extended_resolution && supports_extended_resolution(digit_type))
      decimal_shift -= 1;
    decimals = -decimal_shift;
  } else if (!has_digits && has_analogs) {
    if (this->config.extended_resolution && supports_extended_resolution(analog_type))
      decimal_shift -= 1;
    decimals = -decimal_shift;
  } else if (has_digits && has_analogs) {
    decimals = (int) num_analogs - decimal_shift;
    if (this->config.extended_resolution && supports_extended_resolution(analog_type))
      decimals += 1;
  }

  if (decimal_shift_out != nullptr)
    *decimal_shift_out = decimal_shift;
  return decimals;
}

NumberResult NumberEvaluator::evaluate(ModelType digit_type, const std::vector<RoiResult> &digits,
                                       ModelType analog_type, const std::vector<RoiResult> &analogs, time_t now) {
  NumberResult res;
  int decimal_shift = 0;
  res.decimals = this->compute_decimals(digit_type, digits.size(), analog_type, analogs.size(), &decimal_shift);
  const bool has_digits = !digits.empty();
  const bool has_analogs = !analogs.empty();
  const bool prevalue_ok = this->config.use_previous_value && this->previous_value_valid_;

  int previous_digit = -1;
  std::string raw;

  if (has_analogs) {
    raw = get_readout(analog_type, analogs, this->config.extended_resolution);
    if (!raw.empty() && raw[0] >= '0' && raw[0] <= '9')
      previous_digit = raw[0] - '0';
  }

  if (has_digits && has_analogs)
    raw = "." + raw;

  if (has_digits) {
    if (has_analogs) {
      raw = get_readout(digit_type, digits, false, previous_digit, analogs[0].value,
                        this->config.analog_to_digit_transition_start, this->config.continuous_last_digit) +
            raw;
    } else {
      // extended resolution only if there are no analog pointers
      raw = get_readout(digit_type, digits, this->config.extended_resolution, previous_digit);
    }
  }

  raw = shift_decimal(raw, decimal_shift);

  if (this->config.ignore_leading_nan) {
    while (raw.length() > 1 && raw[0] == 'N')
      raw.erase(0, 1);
  }
  res.raw = raw;

  std::string value_str = raw;
  if (value_str.empty()) {
    res.error = "No ROI configured";
    return res;
  }

  if (value_str.find('N') != std::string::npos) {
    if (prevalue_ok) {
      value_str = replace_n(value_str, this->previous_value_);
    } else {
      res.error = "Unknown digit (N) and no previous value";
      res.value = this->previous_value_;
      return res;
    }
  }

  // Delete leading zeros (unless there is only one 0 left)
  while (value_str.length() > 1 && value_str[0] == '0')
    value_str.erase(0, 1);

  double value = strtod(value_str.c_str(), nullptr);

  // Only meaningful with a valid previous value (the original firmware compared against 0 otherwise)
  if (this->config.check_digit_increase_consistency && has_digits && prevalue_ok) {
    value = check_digit_consistency(value, decimal_shift, has_analogs, this->previous_value_);
  }

  if (prevalue_ok) {
    const double pre = this->previous_value_;

    if (res.decimals > 0 && this->config.change_rate_threshold > 0) {
      double tolerance = this->config.change_rate_threshold / pow(10, res.decimals);
      if (value >= pre - tolerance && value <= pre + tolerance) {
        value = pre;
      }
    }

    if (!this->config.allow_negative_rates && value < pre) {
      res.error = "Neg. Rate - Read: " + round_output(value, res.decimals) + " - Raw: " + raw +
                  " - Pre: " + round_output(pre, res.decimals);
      res.value = pre;
      return res;
    }

    double minutes = difftime(now, this->previous_value_time_) / 60.0;
    if (minutes > 0) {
      res.rate = (value - pre) / minutes;
      res.rate_valid = true;
    }

    if (this->config.use_max_rate && value != pre) {
      double rate_difference;
      if (this->config.max_rate_type == RateType::RATE_CHANGE && res.rate_valid) {
        rate_difference = res.rate;
      } else {
        // also for RATE_CHANGE without a valid rate (no time passed, clock not set or jumped):
        // check the absolute change instead of letting any value through
        rate_difference = value - pre;
      }
      if (fabs(rate_difference) > fabs(this->config.max_rate)) {
        res.error = "Rate too high - Read: " + round_output(value, res.decimals) +
                    " - Pre: " + round_output(pre, res.decimals) +
                    " - Rate: " + round_output(rate_difference, res.decimals);
        res.value = pre;
        res.rate_valid = false;
        return res;
      }
    }
    res.change = value - pre;
  }

  this->previous_value_ = value;
  this->previous_value_time_ = now;
  this->previous_value_valid_ = true;

  res.value = value;
  res.value_str = round_output(value, res.decimals);
  res.valid = true;
  res.error = "no error";
  return res;
}

}  // namespace esphome::ai_on_the_edge
