// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

// Fast int8 ADD, MUL (with a per-channel operand) and LEAKY_RELU for TFLite Micro.
//
// The digit models normalize every convolution output with MUL and ADD by one value per channel
// (batch normalization) and then apply LeakyReLU. TFLite runs the per-channel case through its
// generic 4D broadcast (index arithmetic for every element) and LeakyReLU with two multiplications
// per element, all on one core: about a third of a digit. Here:
// * ADD/MUL with an operand of one value per channel: pixel by pixel through ESP-NN's element-wise
//   routine (the one TFLite itself uses without broadcasting, same parameters), on both cores.
// * LEAKY_RELU: TFLite's own function computes the 256 possible results, then a table lookup.
// Every other case goes to the original kernel. AIOTE_ELEMENTWISE_VERIFY compares each result with
// the original kernel (development).

#ifdef USE_ESP32

#include "elementwise.h"
#include "parallel.h"

#include <cstring>

#include "esphome/core/log.h"

#include <esp_nn.h>
#include <tensorflow/lite/kernels/internal/reference/leaky_relu.h>
#include <tensorflow/lite/micro/kernels/add.h>
#include <tensorflow/lite/micro/kernels/kernel_util.h>
#include <tensorflow/lite/micro/kernels/leaky_relu.h>
#include <tensorflow/lite/micro/kernels/micro_ops.h>
#include <tensorflow/lite/micro/kernels/mul.h>

#ifdef AIOTE_ELEMENTWISE_VERIFY
#include <esp_heap_caps.h>
#endif

namespace esphome::ai_on_the_edge {

static const char *const TAG = "ai_on_the_edge.elementwise";

static TFLMRegistration g_add, g_mul, g_leaky;  // the original kernels

namespace {

// Per-channel operand: one input covers the output, the other has one value per channel (last dim)
struct PerChannel {
  const int8_t *full;
  const int8_t *channel;
  int8_t *out;
  int pixels, channels;
  bool full_is_first;
};

bool per_channel(const TfLiteEvalTensor *in1, const TfLiteEvalTensor *in2, TfLiteEvalTensor *out, PerChannel *pc) {
  if (in1->type != kTfLiteInt8 || in2->type != kTfLiteInt8 || out->type != kTfLiteInt8)
    return false;
  const tflite::RuntimeShape s1 = tflite::micro::GetTensorShape(in1), s2 = tflite::micro::GetTensorShape(in2),
                             so = tflite::micro::GetTensorShape(out);
  const int n = so.FlatSize(), dims = so.DimensionsCount();
  if (dims < 1)
    return false;
  const int c = so.Dims(dims - 1);
  if (c <= 0 || n % c != 0)
    return false;
  auto is_vector = [c](const tflite::RuntimeShape &s) {
    return s.FlatSize() == c && s.DimensionsCount() >= 1 && s.Dims(s.DimensionsCount() - 1) == c;
  };
  if (s1.FlatSize() == n && is_vector(s2) && n != c) {
    pc->full_is_first = true;
  } else if (s2.FlatSize() == n && is_vector(s1) && n != c) {
    pc->full_is_first = false;
  } else {
    return false;
  }
  pc->full = tflite::micro::GetTensorData<int8_t>(pc->full_is_first ? in1 : in2);
  pc->channel = tflite::micro::GetTensorData<int8_t>(pc->full_is_first ? in2 : in1);
  pc->out = tflite::micro::GetTensorData<int8_t>(out);
  pc->pixels = n / c;
  pc->channels = c;
  return true;
}

// pixels per chunk of parallel_for: a few hundred elements
int chunk_for(int channels) { return channels >= 256 ? 1 : 256 / channels; }

#ifdef AIOTE_ELEMENTWISE_VERIFY
// Runs the original kernel into a copy of the output and compares
void verify(const char *name, TFLMRegistration &orig, TfLiteContext *context, TfLiteNode *node) {
  TfLiteEvalTensor *out = tflite::micro::GetEvalOutput(context, node, 0);
  const size_t n = tflite::micro::GetTensorShape(out).FlatSize();
  auto *mine = (int8_t *) heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
  if (mine == nullptr)
    return;
  int8_t *data = tflite::micro::GetTensorData<int8_t>(out);
  memcpy(mine, data, n);
  orig.invoke(context, node);
  size_t diff = 0;
  for (size_t i = 0; i < n; i++)
    diff += mine[i] != data[i];
  static uint32_t checked = 0, failed = 0;
  checked++;
  failed += diff != 0;
  if (diff != 0 || checked % 50 == 0)
    ESP_LOGI(TAG, "Verify %s: %u of %u values differ (%u layers checked, %u differed)", name, (unsigned) diff,
             (unsigned) n, (unsigned) checked, (unsigned) failed);
  heap_caps_free(mine);
}
#endif

TfLiteStatus add_eval(TfLiteContext *context, TfLiteNode *node) {
  const TfLiteEvalTensor *in1 = tflite::micro::GetEvalInput(context, node, 0);
  const TfLiteEvalTensor *in2 = tflite::micro::GetEvalInput(context, node, 1);
  TfLiteEvalTensor *out = tflite::micro::GetEvalOutput(context, node, 0);
  PerChannel pc;
  if (!per_channel(in1, in2, out, &pc))
    return g_add.invoke(context, node);
  const auto *d = static_cast<const tflite::OpDataAdd *>(node->user_data);
  parallel_for(pc.pixels, chunk_for(pc.channels), [&](int begin, int end) {
    for (int p = begin; p < end; p++) {
      const int8_t *full = pc.full + p * pc.channels;
      esp_nn_add_elementwise_s8(pc.full_is_first ? full : pc.channel, pc.full_is_first ? pc.channel : full,
                                d->input1_offset, d->input2_offset, d->input1_multiplier, d->input2_multiplier,
                                d->input1_shift, d->input2_shift, d->left_shift, pc.out + p * pc.channels,
                                d->output_offset, d->output_multiplier, d->output_shift, d->output_activation_min,
                                d->output_activation_max, pc.channels);
    }
  });
#ifdef AIOTE_ELEMENTWISE_VERIFY
  verify("ADD", g_add, context, node);
#endif
  return kTfLiteOk;
}

TfLiteStatus mul_eval(TfLiteContext *context, TfLiteNode *node) {
  const TfLiteEvalTensor *in1 = tflite::micro::GetEvalInput(context, node, 0);
  const TfLiteEvalTensor *in2 = tflite::micro::GetEvalInput(context, node, 1);
  TfLiteEvalTensor *out = tflite::micro::GetEvalOutput(context, node, 0);
  PerChannel pc;
  if (!per_channel(in1, in2, out, &pc))
    return g_mul.invoke(context, node);
  const auto *d = static_cast<const tflite::OpDataMul *>(node->user_data);
  // the offsets of input 1 and 2 as TFLite's MulEvalQuantized sets them
  const int32_t off_full = -(pc.full_is_first ? d->input1_zero_point : d->input2_zero_point);
  const int32_t off_channel = -(pc.full_is_first ? d->input2_zero_point : d->input1_zero_point);
  parallel_for(pc.pixels, chunk_for(pc.channels), [&](int begin, int end) {
    for (int p = begin; p < end; p++) {
      // multiplication is symmetric: the full input always goes first with its own offset
      esp_nn_mul_elementwise_s8(pc.full + p * pc.channels, pc.channel, off_full, off_channel, pc.out + p * pc.channels,
                                d->output_zero_point, d->output_multiplier, d->output_shift,
                                d->output_activation_min, d->output_activation_max, pc.channels);
    }
  });
#ifdef AIOTE_ELEMENTWISE_VERIFY
  verify("MUL", g_mul, context, node);
#endif
  return kTfLiteOk;
}

TfLiteStatus leaky_eval(TfLiteContext *context, TfLiteNode *node) {
  const TfLiteEvalTensor *in = tflite::micro::GetEvalInput(context, node, 0);
  TfLiteEvalTensor *out = tflite::micro::GetEvalOutput(context, node, 0);
  if (in->type != kTfLiteInt8 || out->type != kTfLiteInt8)
    return g_leaky.invoke(context, node);
  const auto &d = *static_cast<const tflite::LeakyReluOpData *>(node->user_data);
  tflite::LeakyReluParams params{};
  params.input_offset = d.input_zero_point;
  params.output_offset = d.output_zero_point;
  params.output_multiplier_alpha = d.output_multiplier_alpha;
  params.output_shift_alpha = d.output_shift_alpha;
  params.output_multiplier_identity = d.output_multiplier_identity;
  params.output_shift_identity = d.output_shift_identity;
  // all 256 inputs through TFLite's own function
  int8_t all[256], table[256];
  for (int i = 0; i < 256; i++)
    all[i] = (int8_t) (i - 128);
  const int32_t entries = 256;
  const tflite::RuntimeShape shape(1, &entries);  // (not shape({256}): that would be 256 dimensions)
  tflite::reference_ops::QuantizeLeakyRelu(params, shape, all, shape, table);
  const int8_t *src = tflite::micro::GetTensorData<int8_t>(in);
  int8_t *dst = tflite::micro::GetTensorData<int8_t>(out);
  const int n = tflite::micro::GetTensorShape(out).FlatSize();
  parallel_for(n, 1024, [&](int begin, int end) {
    for (int i = begin; i < end; i++)
      dst[i] = table[src[i] + 128];
  });
#ifdef AIOTE_ELEMENTWISE_VERIFY
  verify("LEAKY_RELU", g_leaky, context, node);
#endif
  return kTfLiteOk;
}

}  // namespace

TFLMRegistration fast_add() {
  g_add = tflite::Register_ADD();
  TFLMRegistration r = g_add;
  r.invoke = add_eval;
  return r;
}

TFLMRegistration fast_mul() {
  g_mul = tflite::Register_MUL();
  TFLMRegistration r = g_mul;
  r.invoke = mul_eval;
  return r;
}

TFLMRegistration fast_leaky_relu() {
  g_leaky = tflite::Register_LEAKY_RELU();
  TFLMRegistration r = g_leaky;
  r.invoke = leaky_eval;
  return r;
}

}  // namespace esphome::ai_on_the_edge

#endif
