#pragma once

#ifdef USE_ESP32

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "esphome/components/camera/camera.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"

#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#include "cnn.h"
#include "image.h"
#include "readout.h"

namespace esphome::ai_on_the_edge {

/// A region of interest in the aligned image.
struct Roi {
  int x{0};
  int y{0};
  int width{0};
  int height{0};
  bool ccw{false};  ///< analog pointer turning counter clockwise
  RgbImage image;   ///< resized to the model input
  RoiResult result;
};

/// One meter value, consisting of digit and/or analog ROIs ("NUMBER" of the original firmware).
/// The entities are declared in YAML, the ROIs and settings come from the web configuration.
class MeterNumber {
 public:
  explicit MeterNumber(const char *name) : name_(name) {}

  const std::string &get_name() const { return this->name_; }
  NumberEvaluator &evaluator() { return this->evaluator_; }
  std::vector<std::unique_ptr<Roi>> &digits() { return this->digits_; }
  std::vector<std::unique_ptr<Roi>> &analogs() { return this->analogs_; }

#ifdef USE_SENSOR
  void set_value_sensor(sensor::Sensor *s) { this->value_sensor_ = s; }
  void set_rate_sensor(sensor::Sensor *s) { this->rate_sensor_ = s; }
  void set_change_sensor(sensor::Sensor *s) { this->change_sensor_ = s; }
#endif
#ifdef USE_TEXT_SENSOR
  void set_raw_sensor(text_sensor::TextSensor *s) { this->raw_sensor_ = s; }
  void set_error_sensor(text_sensor::TextSensor *s) { this->error_sensor_ = s; }
#endif

  /// Evaluate the ROI results of the last round and publish the states.
  void process(ModelType digit_type, ModelType analog_type, time_t now);
  void publish_error(const std::string &error);

  const NumberResult &last_result() const { return this->last_; }
  bool has_result() const { return this->has_result_; }

  /// Restore the previous value from NVS (called once at startup).
  void load_previous_value(uint32_t index, uint32_t max_age_s);
  void set_previous_value(double value, time_t now);

 protected:
  void save_previous_value_();

  std::string name_;
  uint32_t index_{0};
  NumberEvaluator evaluator_;
  std::vector<std::unique_ptr<Roi>> digits_;
  std::vector<std::unique_ptr<Roi>> analogs_;
  NumberResult last_;
  bool has_result_{false};
  uint32_t max_age_s_{0};
  bool age_checked_{false};

#ifdef USE_SENSOR
  sensor::Sensor *value_sensor_{nullptr};
  sensor::Sensor *rate_sensor_{nullptr};
  sensor::Sensor *change_sensor_{nullptr};
#endif
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *raw_sensor_{nullptr};
  text_sensor::TextSensor *error_sensor_{nullptr};
#endif
};

enum class FlowState : uint8_t {
  IDLE = 0,
  WAITING_FOR_IMAGE,
  PROCESSING,
  DONE,
  FAILED,
};

class AiOnTheEdge : public PollingComponent, public camera::CameraListener, public AsyncWebHandler {
 public:
  void setup() override;
  void loop() override;
  void update() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  // camera::CameraListener
  void on_camera_image(const std::shared_ptr<camera::CameraImage> &image) override;

  // AsyncWebHandler (web configuration interface below /aiote)
  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;
  void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) override;

  // Configuration from YAML
  void set_camera(camera::Camera *camera) { this->camera_ = camera; }
  void set_web_server(web_server_base::WebServerBase *base) { this->web_base_ = base; }
  void set_web_page(const uint8_t *data, size_t size) {
    this->web_page_ = data;
    this->web_page_size_ = size;
  }
  void set_digit_model(const uint8_t *data, size_t size, ModelType type, float threshold) {
    this->digit_model_ = std::make_unique<CnnModel>(data, size, type, threshold);
  }
  void set_analog_model(const uint8_t *data, size_t size, ModelType type, float threshold) {
    this->analog_model_ = std::make_unique<CnnModel>(data, size, type, threshold);
  }
  void set_tensor_arena_size(size_t size) { this->arena_size_ = size; }
  void set_image_timeout(uint32_t ms) { this->image_timeout_ = ms; }
  void set_jpeg_quality(uint8_t quality) { this->jpeg_quality_ = quality; }
  void add_number(MeterNumber *number) { this->numbers_.push_back(number); }
  MeterNumber *get_number(const std::string &name);

#ifdef USE_TEXT_SENSOR
  void set_status_sensor(text_sensor::TextSensor *s) { this->status_sensor_ = s; }
#endif
#ifdef USE_SENSOR
  void set_duration_sensor(sensor::Sensor *s) { this->duration_sensor_ = s; }
#endif

  /// Start a new reading now (same as component.update).
  void trigger() { this->update(); }
  void add_on_value_callback(std::function<void()> &&cb) { this->value_callback_.add(std::move(cb)); }

 protected:
  // Runtime configuration (stored as JSON in NVS, edited in the web interface)
  bool load_config_();
  bool apply_config_(const std::string &json, std::string *error);
  bool store_blob_(const char *key, const void *data, size_t len);
  bool load_marker_(int index);
  bool set_marker_(int index, const uint8_t *body, size_t len, std::string *error);

  static void processing_task_(void *arg);
  bool run_pipeline_();
  bool decode_image_();
  bool run_model_(CnnModel *model, bool digits);
  void encode_debug_image_();
  void finish_round_();
  void update_status_json_();
  void set_status_(const char *status) { this->status_ = status; }

  void send_jpeg_(AsyncWebServerRequest *request, bool raw);

  camera::Camera *camera_{nullptr};
  web_server_base::WebServerBase *web_base_{nullptr};
  const uint8_t *web_page_{nullptr};
  size_t web_page_size_{0};

  // runtime configuration
  std::string config_json_;
  float rotation_{0};
  bool flip_{false};
  bool antialiasing_{false};
  AlignmentAlgorithm align_algo_{AlignmentAlgorithm::OFF};
  int search_x_{20};
  int search_y_{20};
  uint32_t max_age_s_{12 * 3600};
  ReferenceMarker markers_[2];

  std::unique_ptr<CnnModel> digit_model_;
  std::unique_ptr<CnnModel> analog_model_;
  size_t arena_size_{800 * 1024};
  uint8_t *arena_{nullptr};
  uint32_t image_timeout_{20000};
  uint8_t jpeg_quality_{85};
  std::vector<MeterNumber *> numbers_;

  // Pipeline state, shared with the processing task
  std::atomic<FlowState> state_{FlowState::IDLE};
  TaskHandle_t task_{nullptr};
  uint32_t request_time_{0};
  uint32_t start_time_{0};
  uint32_t duration_{0};
  uint32_t rounds_{0};
  std::string error_;
  std::atomic<const char *> status_{"idle"};
  const char *published_status_{nullptr};
  RgbImage image_;
  RgbImage tmp_;
  AlignmentResult alignment_;

  // Shared with the web server task, protected by data_mutex_
  SemaphoreHandle_t data_mutex_{nullptr};
  uint8_t *jpeg_{nullptr};  ///< last raw camera image
  size_t jpeg_capacity_{0};
  size_t jpeg_len_{0};
  uint8_t *aligned_jpeg_{nullptr};  ///< last aligned image (malloc'd by fmt2jpg)
  size_t aligned_jpeg_len_{0};
  std::string status_json_;
  std::string pending_config_;
  bool has_pending_config_{false};
  std::vector<uint8_t> pending_marker_[2];
  std::vector<std::pair<std::string, double>> pending_prevalues_;
  bool pending_trigger_{false};
  std::vector<uint8_t> body_;  ///< request body being received

#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *status_sensor_{nullptr};
#endif
#ifdef USE_SENSOR
  sensor::Sensor *duration_sensor_{nullptr};
#endif
  CallbackManager<void()> value_callback_;
};

/// Action: take a reading now.
template<typename... Ts> class TriggerAction : public Action<Ts...>, public Parented<AiOnTheEdge> {
 public:
  void play(const Ts &...x) override { this->parent_->trigger(); }
};

/// Action: set the previous value of a meter (e.g. after replacing the meter or a misreading).
template<typename... Ts> class SetPreviousValueAction : public Action<Ts...>, public Parented<AiOnTheEdge> {
 public:
  TEMPLATABLE_VALUE(std::string, number)
  TEMPLATABLE_VALUE(double, value)

  void play(const Ts &...x) override {
    auto *number = this->parent_->get_number(this->number_.value(x...));
    if (number != nullptr)
      number->set_previous_value(this->value_.value(x...), ::time(nullptr));
  }
};

class ValueTrigger : public Trigger<> {
 public:
  explicit ValueTrigger(AiOnTheEdge *parent) {
    parent->add_on_value_callback([this]() { this->trigger(); });
  }
};

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
