#ifdef USE_ESP32

#include "ai_on_the_edge.h"

#include <cinttypes>
#include <cmath>
#include <cstring>

#include <esp_heap_caps.h>
#include <img_converters.h>
#include <nvs.h>

#include "esphome/components/json/json_util.h"
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::ai_on_the_edge {

static const char *const TAG = "ai_on_the_edge";
static const char *const NVS_NAMESPACE = "ai_on_the_edge";
static const char *const URL_PREFIX = "/aiote";
static constexpr size_t MAX_BODY_SIZE = 64 * 1024;
static constexpr int MAX_MARKER_SIZE = 128;  // maximum width/height of an alignment marker
static constexpr uint32_t MARKER_MAGIC = 0x4D524B31;  // "MRK1"

/// Header of a marker blob (NVS and web upload), followed by width * height * 3 bytes RGB.
struct MarkerHeader {
  uint16_t x;
  uint16_t y;
  uint16_t width;
  uint16_t height;
} __attribute__((packed));

struct SavedValue {
  double value;
  int64_t timestamp;
} __attribute__((packed));

static bool clock_valid() { return ::time(nullptr) > 1600000000; }

static time_t now_seconds() {
  if (clock_valid())
    return ::time(nullptr);
  return (time_t) (millis() / 1000);
}

class Lock {
 public:
  explicit Lock(SemaphoreHandle_t m) : m_(m) { xSemaphoreTake(m_, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m_); }

 private:
  SemaphoreHandle_t m_;
};

// ---------------------------------------------------------------------------------------------
// NVS helpers
// ---------------------------------------------------------------------------------------------

static bool nvs_read_blob(const char *key, std::vector<uint8_t> &out) {
  nvs_handle_t handle;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK)
    return false;
  size_t len = 0;
  bool ok = nvs_get_blob(handle, key, nullptr, &len) == ESP_OK && len > 0;
  if (ok) {
    out.resize(len);
    ok = nvs_get_blob(handle, key, out.data(), &len) == ESP_OK;
  }
  nvs_close(handle);
  return ok;
}

bool AiOnTheEdge::store_blob_(const char *key, const void *data, size_t len) {
  nvs_handle_t handle;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
    return false;
  }
  err = nvs_set_blob(handle, key, data, len);
  if (err == ESP_OK)
    err = nvs_commit(handle);
  nvs_close(handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Storing '%s' (%u bytes) failed: %s", key, (unsigned) len, esp_err_to_name(err));
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------------------------
// MeterNumber
// ---------------------------------------------------------------------------------------------

void MeterNumber::load_previous_value(uint32_t index, uint32_t max_age_s) {
  this->index_ = index;
  this->max_age_s_ = max_age_s;
  char key[16];
  snprintf(key, sizeof(key), "pv%" PRIu32, index);
  std::vector<uint8_t> data;
  if (nvs_read_blob(key, data) && data.size() == sizeof(SavedValue)) {
    SavedValue saved;
    memcpy(&saved, data.data(), sizeof(saved));
    this->evaluator_.set_previous_value(saved.value, (time_t) saved.timestamp);
    ESP_LOGI(TAG, "'%s': restored previous value %.5f", this->name_.c_str(), saved.value);
  }
}

void MeterNumber::save_previous_value_() {
  char key[16];
  snprintf(key, sizeof(key), "pv%" PRIu32, this->index_);
  SavedValue saved{this->evaluator_.get_previous_value(), (int64_t) this->evaluator_.get_previous_value_time()};
  nvs_handle_t handle;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK)
    return;
  nvs_set_blob(handle, key, &saved, sizeof(saved));
  nvs_commit(handle);
  nvs_close(handle);
}

void MeterNumber::set_previous_value(double value, time_t now) {
  if (!clock_valid())
    now = now_seconds();
  this->evaluator_.set_previous_value(value, now);
  this->age_checked_ = true;
  this->save_previous_value_();
  ESP_LOGI(TAG, "'%s': previous value set to %.5f", this->name_.c_str(), value);
}

void MeterNumber::process(ModelType digit_type, ModelType analog_type, time_t now) {
  if (!this->age_checked_ && clock_valid() && this->evaluator_.has_previous_value()) {
    this->age_checked_ = true;
    double age = difftime(now, this->evaluator_.get_previous_value_time());
    if (this->max_age_s_ > 0 && (age < 0 || age > this->max_age_s_)) {
      ESP_LOGW(TAG, "'%s': previous value is too old (%.0f s), ignoring it", this->name_.c_str(), age);
      this->evaluator_.clear_previous_value();
    }
  }

  std::vector<RoiResult> digits, analogs;
  for (auto &roi : this->digits_)
    digits.push_back(roi->result);
  for (auto &roi : this->analogs_)
    analogs.push_back(roi->result);

  double old_pre = this->evaluator_.get_previous_value();
  bool old_valid = this->evaluator_.has_previous_value();
  this->last_ = this->evaluator_.evaluate(digit_type, digits, analog_type, analogs, now);
  this->has_result_ = true;
  const NumberResult &res = this->last_;

  ESP_LOGI(TAG, "'%s': raw %s, value %s, %s", this->name_.c_str(), res.raw.c_str(),
           res.value_str.empty() ? "-" : res.value_str.c_str(), res.error.c_str());

  if (res.valid) {
    if (!old_valid || old_pre != res.value)
      this->save_previous_value_();
#ifdef USE_SENSOR
    if (this->value_sensor_ != nullptr) {
      if (!this->value_sensor_->has_accuracy_decimals())
        this->value_sensor_->set_accuracy_decimals(res.decimals < 0 ? 0 : res.decimals);
      this->value_sensor_->publish_state(res.value);
    }
    if (this->rate_sensor_ != nullptr && res.rate_valid)
      this->rate_sensor_->publish_state(res.rate);
    if (this->change_sensor_ != nullptr)
      this->change_sensor_->publish_state(res.change);
#endif
  }
#ifdef USE_TEXT_SENSOR
  if (this->raw_sensor_ != nullptr)
    this->raw_sensor_->publish_state(res.raw);
  if (this->error_sensor_ != nullptr)
    this->error_sensor_->publish_state(res.error);
#endif
}

void MeterNumber::publish_error(const std::string &error) {
  this->last_ = NumberResult();
  this->last_.error = error;
  this->has_result_ = true;
#ifdef USE_TEXT_SENSOR
  if (this->error_sensor_ != nullptr)
    this->error_sensor_->publish_state(error);
#endif
}

// ---------------------------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------------------------

/// Parsed form of the configuration JSON (see README.md for the format).
struct ParsedConfig {
  struct RoiDef {
    int x, y, w, h;
    bool ccw;
  };
  struct NumberDef {
    std::string name;
    std::vector<RoiDef> digits, analogs;
    NumberConfig cfg;
  };
  float rotation{0};
  bool flip{false};
  bool antialiasing{false};
  AlignmentAlgorithm algo{AlignmentAlgorithm::DEFAULT};
  int search_x{20};
  int search_y{20};
  uint32_t max_age_s{12 * 3600};
  std::vector<NumberDef> numbers;
};

static AlignmentAlgorithm parse_algo(const std::string &s) {
  if (s == "high_accuracy")
    return AlignmentAlgorithm::HIGH_ACCURACY;
  if (s == "fast")
    return AlignmentAlgorithm::FAST;
  if (s == "off")
    return AlignmentAlgorithm::OFF;
  return AlignmentAlgorithm::DEFAULT;
}

static const char *algo_to_string(AlignmentAlgorithm a) {
  switch (a) {
    case AlignmentAlgorithm::HIGH_ACCURACY:
      return "high_accuracy";
    case AlignmentAlgorithm::FAST:
      return "fast";
    case AlignmentAlgorithm::OFF:
      return "off";
    default:
      return "default";
  }
}

static bool parse_rois(JsonArrayConst arr, std::vector<ParsedConfig::RoiDef> &out, std::string *error) {
  for (JsonObjectConst r : arr) {
    ParsedConfig::RoiDef d{r["x"] | 0, r["y"] | 0, r["w"] | 0, r["h"] | 0, r["ccw"] | false};
    if (d.w <= 0 || d.h <= 0 || d.x < 0 || d.y < 0 || d.w > 1024 || d.h > 1024) {
      *error = "invalid ROI geometry";
      return false;
    }
    out.push_back(d);
  }
  return true;
}

static bool parse_config(const std::string &json, ParsedConfig &cfg, std::string *error) {
  JsonDocument doc = json::parse_json(json);
  if (doc.isNull() || !doc.is<JsonObject>()) {
    *error = "invalid JSON";
    return false;
  }
  JsonObjectConst root = doc.as<JsonObjectConst>();
  cfg.rotation = root["rotation"] | 0.0f;
  cfg.flip = root["flip"] | false;
  cfg.antialiasing = root["antialiasing"] | false;
  cfg.max_age_s = (uint32_t) ((root["previous_value_max_age"] | 720) * 60);
  JsonObjectConst align = root["alignment"];
  cfg.algo = parse_algo(align["algorithm"] | "default");
  cfg.search_x = align["search_x"] | 20;
  cfg.search_y = align["search_y"] | 20;

  for (JsonObjectConst n : root["numbers"].as<JsonArrayConst>()) {
    ParsedConfig::NumberDef def;
    def.name = n["name"] | "";
    if (!parse_rois(n["digits"].as<JsonArrayConst>(), def.digits, error) ||
        !parse_rois(n["analogs"].as<JsonArrayConst>(), def.analogs, error))
      return false;
    NumberConfig &c = def.cfg;
    c.decimal_shift = n["decimal_shift"] | 0;
    c.analog_to_digit_transition_start = n["analog_to_digit_transition_start"] | 9.2f;
    c.continuous_last_digit = n["continuous_last_digit"] | false;
    c.change_rate_threshold = n["change_rate_threshold"] | 2;
    c.use_previous_value = n["use_previous_value"] | true;
    c.allow_negative_rates = n["allow_negative_rates"] | false;
    c.use_max_rate = n["use_max_rate"] | false;
    c.max_rate = n["max_rate"] | 0.1;
    c.max_rate_type =
        strcmp(n["max_rate_type"] | "absolute", "rate") == 0 ? RateType::RATE_CHANGE : RateType::ABSOLUTE_CHANGE;
    c.extended_resolution = n["extended_resolution"] | false;
    c.ignore_leading_nan = n["ignore_leading_nan"] | false;
    c.check_digit_increase_consistency = n["check_digit_increase_consistency"] | false;
    cfg.numbers.push_back(std::move(def));
  }
  return true;
}

bool AiOnTheEdge::apply_config_(const std::string &json, std::string *error) {
  ParsedConfig cfg;
  if (!parse_config(json, cfg, error))
    return false;

  this->rotation_ = cfg.rotation;
  this->flip_ = cfg.flip;
  this->antialiasing_ = cfg.antialiasing;
  this->align_algo_ = cfg.algo;
  this->search_x_ = cfg.search_x;
  this->search_y_ = cfg.search_y;
  this->max_age_s_ = cfg.max_age_s;
  for (auto &m : this->markers_) {
    m.fast_x = m.fast_y = -1;
  }

  for (auto *number : this->numbers_) {
    number->digits().clear();
    number->analogs().clear();
    for (auto &def : cfg.numbers) {
      if (def.name != number->get_name())
        continue;
      auto add = [](std::vector<std::unique_ptr<Roi>> &list, const ParsedConfig::RoiDef &d) {
        auto roi = std::make_unique<Roi>();
        roi->x = d.x;
        roi->y = d.y;
        roi->width = d.w;
        roi->height = d.h;
        roi->ccw = d.ccw;
        list.push_back(std::move(roi));
      };
      for (auto &d : def.digits)
        add(number->digits(), d);
      for (auto &d : def.analogs)
        add(number->analogs(), d);
      number->evaluator().config = def.cfg;
    }
  }
  this->config_json_ = json;
  return true;
}

bool AiOnTheEdge::load_config_() {
  std::vector<uint8_t> data;
  if (nvs_read_blob("config", data)) {
    std::string json(data.begin(), data.end());
    std::string error;
    if (this->apply_config_(json, &error))
      return true;
    ESP_LOGE(TAG, "Stored configuration is invalid (%s), using defaults", error.c_str());
  }
  // Default: a number entry for every meter, without ROIs
  std::string json = R"({"rotation":0,"alignment":{"algorithm":"default","search_x":20,"search_y":20},"numbers":[)";
  for (size_t i = 0; i < this->numbers_.size(); i++) {
    if (i > 0)
      json += ",";
    json += "{\"name\":\"" + this->numbers_[i]->get_name() + "\",\"digits\":[],\"analogs\":[]}";
  }
  json += "]}";
  std::string error;
  this->apply_config_(json, &error);
  return false;
}

bool AiOnTheEdge::load_marker_(int index) {
  char key[16];
  snprintf(key, sizeof(key), "marker%d", index);
  std::vector<uint8_t> data;
  if (!nvs_read_blob(key, data))
    return false;
  std::string error;
  return this->set_marker_(index, data.data(), data.size(), &error);
}

bool AiOnTheEdge::set_marker_(int index, const uint8_t *body, size_t len, std::string *error) {
  if (len < sizeof(MarkerHeader)) {
    *error = "marker data too short";
    return false;
  }
  MarkerHeader hdr;
  memcpy(&hdr, body, sizeof(hdr));
  if (hdr.width == 0 || hdr.height == 0 || hdr.width > MAX_MARKER_SIZE || hdr.height > MAX_MARKER_SIZE) {
    *error = "marker size must be between 1 and 128 pixels";
    return false;
  }
  if (len != sizeof(hdr) + (size_t) hdr.width * hdr.height * 3) {
    *error = "marker data has the wrong size";
    return false;
  }
  ReferenceMarker &m = this->markers_[index];
  if (!m.image.allocate(hdr.width, hdr.height)) {
    *error = "out of memory";
    return false;
  }
  memcpy(m.image.data(), body + sizeof(hdr), (size_t) hdr.width * hdr.height * 3);
  m.target_x = hdr.x;
  m.target_y = hdr.y;
  m.fast_x = m.fast_y = -1;
  return true;
}

// ---------------------------------------------------------------------------------------------
// Component
// ---------------------------------------------------------------------------------------------

MeterNumber *AiOnTheEdge::get_number(const std::string &name) {
  for (auto *n : this->numbers_) {
    if (n->get_name() == name)
      return n;
  }
  ESP_LOGW(TAG, "Unknown meter '%s'", name.c_str());
  return nullptr;
}

void AiOnTheEdge::setup() {
  this->data_mutex_ = xSemaphoreCreateMutex();

  this->arena_ = (uint8_t *) heap_caps_aligned_alloc(16, this->arena_size_, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (this->arena_ == nullptr) {
    ESP_LOGE(TAG, "Could not allocate the tensor arena (%u bytes) - is PSRAM enabled?", (unsigned) this->arena_size_);
    this->mark_failed();
    return;
  }

  this->load_config_();
  this->load_marker_(0);
  this->load_marker_(1);
  for (uint32_t i = 0; i < this->numbers_.size(); i++)
    this->numbers_[i]->load_previous_value(i, this->max_age_s_);

  this->camera_->add_listener(this);

  // Run the image processing in its own low priority task, so that the main loop stays responsive.
  const BaseType_t core = portNUM_PROCESSORS > 1 ? 1 : 0;
  if (xTaskCreatePinnedToCore(processing_task_, "ai_on_the_edge", 16384, this, tskIDLE_PRIORITY, &this->task_,
                              core) != pdPASS) {
    ESP_LOGE(TAG, "Could not create the processing task");
    this->mark_failed();
    return;
  }

  this->web_base_->init();
  this->web_base_->add_handler(this);
  this->update_status_json_();
}

void AiOnTheEdge::dump_config() {
  ESP_LOGCONFIG(TAG,
                "AI-on-the-edge:\n"
                "  Tensor arena: %u bytes\n"
                "  Digit model: %s\n"
                "  Analog model: %s\n"
                "  Meters: %u\n"
                "  Web interface: http://<device>%s",
                (unsigned) this->arena_size_, this->digit_model_ ? "yes" : "no", this->analog_model_ ? "yes" : "no",
                (unsigned) this->numbers_.size(), URL_PREFIX);
  LOG_UPDATE_INTERVAL(this);
}

void AiOnTheEdge::update() {
  if (this->is_failed())
    return;
  if (this->state_.load() != FlowState::IDLE) {
    ESP_LOGW(TAG, "Previous reading still in progress, skipping");
    return;
  }
  ESP_LOGD(TAG, "Requesting image");
  this->request_time_ = millis();
  this->state_ = FlowState::WAITING_FOR_IMAGE;
  this->set_status_("taking picture");
  // The web requester uses the capture delay (flash light) of esp32_camera, the idle requester does not.
  this->camera_->request_image(camera::WEB_REQUESTER);
}

void AiOnTheEdge::on_camera_image(const std::shared_ptr<camera::CameraImage> &image) {
  if (this->state_.load() != FlowState::WAITING_FOR_IMAGE || !image->was_requested_by(camera::WEB_REQUESTER))
    return;
  size_t len = image->get_data_length();
  {
    Lock lock(this->data_mutex_);
    if (this->jpeg_capacity_ < len) {
      heap_caps_free(this->jpeg_);
      size_t cap = len + 16 * 1024;
      this->jpeg_ = (uint8_t *) heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      this->jpeg_capacity_ = this->jpeg_ != nullptr ? cap : 0;
    }
    if (this->jpeg_ == nullptr) {
      this->error_ = "out of memory";
      this->state_ = FlowState::FAILED;
      return;
    }
    memcpy(this->jpeg_, image->get_data_buffer(), len);
    this->jpeg_len_ = len;
  }
  this->start_time_ = millis();
  this->state_ = FlowState::PROCESSING;
  xTaskNotifyGive(this->task_);
}

void AiOnTheEdge::loop() {
  FlowState state = this->state_.load();

  if (state == FlowState::WAITING_FOR_IMAGE && millis() - this->request_time_ > this->image_timeout_) {
    this->error_ = "no image from the camera";
    this->state_ = FlowState::FAILED;
    state = FlowState::FAILED;
  }
  if (state == FlowState::DONE || state == FlowState::FAILED)
    this->finish_round_();

  // Changes from the web interface are applied while no reading is in progress
  if (this->state_.load() == FlowState::IDLE) {
    bool changed = false;
    bool trigger = false;
    {
      Lock lock(this->data_mutex_);
      if (this->has_pending_config_) {
        std::string error;
        if (this->apply_config_(this->pending_config_, &error)) {
          this->store_blob_("config", this->config_json_.data(), this->config_json_.size());
          ESP_LOGI(TAG, "New configuration stored");
        } else {
          ESP_LOGE(TAG, "Configuration rejected: %s", error.c_str());
        }
        this->has_pending_config_ = false;
        this->pending_config_.clear();
        changed = true;
      }
      for (int i = 0; i < 2; i++) {
        if (this->pending_marker_[i].empty())
          continue;
        std::string error;
        auto &data = this->pending_marker_[i];
        if (this->set_marker_(i, data.data(), data.size(), &error)) {
          char key[16];
          snprintf(key, sizeof(key), "marker%d", i);
          this->store_blob_(key, data.data(), data.size());
          ESP_LOGI(TAG, "Alignment marker %d stored", i);
        } else {
          ESP_LOGE(TAG, "Marker %d rejected: %s", i, error.c_str());
        }
        data.clear();
        changed = true;
      }
      for (auto &pv : this->pending_prevalues_) {
        if (auto *n = this->get_number(pv.first))
          n->set_previous_value(pv.second, ::time(nullptr));
        changed = true;
      }
      this->pending_prevalues_.clear();
      trigger = this->pending_trigger_;
      this->pending_trigger_ = false;
    }
    if (changed)
      this->update_status_json_();
    if (trigger)
      this->update();
  }

  const char *status = this->status_.load();
  if (status != this->published_status_) {
    this->published_status_ = status;
#ifdef USE_TEXT_SENSOR
    if (this->status_sensor_ != nullptr)
      this->status_sensor_->publish_state(status);
#endif
    this->update_status_json_();
  }
}

void AiOnTheEdge::finish_round_() {
  const bool ok = this->state_.load() == FlowState::DONE;
  this->rounds_++;
  if (ok) {
    const time_t now = now_seconds();
    ModelType dtype = this->digit_model_ ? this->digit_model_->type() : ModelType::NONE;
    ModelType atype = this->analog_model_ ? this->analog_model_->type() : ModelType::NONE;
    for (auto *number : this->numbers_)
      number->process(dtype, atype, now);
    this->set_status_("idle");
  } else {
    ESP_LOGE(TAG, "Reading failed: %s", this->error_.c_str());
    for (auto *number : this->numbers_)
      number->publish_error(this->error_);
    this->set_status_("error");
  }
#ifdef USE_SENSOR
  if (this->duration_sensor_ != nullptr && ok)
    this->duration_sensor_->publish_state(this->duration_ / 1000.0f);
#endif
  this->state_ = FlowState::IDLE;
  this->update_status_json_();
  this->value_callback_.call();
}

// ---------------------------------------------------------------------------------------------
// Processing task
// ---------------------------------------------------------------------------------------------

void AiOnTheEdge::processing_task_(void *arg) {
  auto *self = static_cast<AiOnTheEdge *>(arg);
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (self->state_.load() != FlowState::PROCESSING)
      continue;
    self->error_.clear();
    bool ok = self->run_pipeline_();
    self->duration_ = millis() - self->start_time_;
    ESP_LOGD(TAG, "Pipeline finished in %" PRIu32 " ms", self->duration_);
    self->state_ = ok ? FlowState::DONE : FlowState::FAILED;
  }
}

bool AiOnTheEdge::decode_image_() {
  Lock lock(this->data_mutex_);
  int w = 0, h = 0;
  if (!jpeg_dimensions(this->jpeg_, this->jpeg_len_, &w, &h)) {
    this->error_ = "invalid JPEG image";
    return false;
  }
  if (!this->image_.allocate(w, h)) {
    this->error_ = "out of memory for the image";
    return false;
  }
  if (!fmt2rgb888(this->jpeg_, this->jpeg_len_, PIXFORMAT_JPEG, this->image_.data())) {
    this->error_ = "JPEG decoding failed";
    return false;
  }
  // esp32-camera decodes to BGR order, the models expect RGB
  uint8_t *p = this->image_.data();
  for (size_t i = 0; i < this->image_.size(); i += 3)
    std::swap(p[i], p[i + 2]);
  return true;
}

bool AiOnTheEdge::run_pipeline_() {
  this->set_status_("decoding image");
  if (!this->decode_image_())
    return false;
  vTaskDelay(1);

  const int w = this->image_.width(), h = this->image_.height();
  if (!this->tmp_.allocate(w, h)) {
    this->error_ = "out of memory for the work image";
    return false;
  }

  if (this->rotation_ != 0 || this->flip_) {
    this->set_status_("rotating image");
    rotate_image(this->image_, this->tmp_, this->rotation_, w / 2.0f, h / 2.0f, this->antialiasing_, this->flip_);
    vTaskDelay(1);
  }

  this->alignment_ = AlignmentResult();
  if (this->align_algo_ != AlignmentAlgorithm::OFF && this->markers_[0].image.valid() &&
      this->markers_[1].image.valid()) {
    this->set_status_("aligning image");
    this->alignment_ = align_image(this->image_, this->tmp_, this->markers_[0], this->markers_[1], this->search_x_,
                                   this->search_y_, this->align_algo_, this->antialiasing_);
    ESP_LOGD(TAG, "Alignment: dx %d, dy %d, angle %.2f", this->alignment_.dx, this->alignment_.dy,
             this->alignment_.angle);
    vTaskDelay(1);
  }

  this->set_status_("encoding image");
  this->encode_debug_image_();
  vTaskDelay(1);

  this->set_status_("reading digits");
  if (!this->run_model_(this->digit_model_.get(), true))
    return false;
  this->set_status_("reading analog pointers");
  if (!this->run_model_(this->analog_model_.get(), false))
    return false;
  return true;
}

bool AiOnTheEdge::run_model_(CnnModel *model, bool digits) {
  if (model == nullptr)
    return true;
  bool any = false;
  for (auto *number : this->numbers_)
    any |= !(digits ? number->digits() : number->analogs()).empty();
  if (!any)
    return true;

  if (!model->load(this->arena_, this->arena_size_)) {
    this->error_ = digits ? "loading the digit model failed" : "loading the analog model failed";
    return false;
  }
  for (auto *number : this->numbers_) {
    for (auto &roi : (digits ? number->digits() : number->analogs())) {
      if (!roi->image.allocate(model->input_width(), model->input_height())) {
        model->unload();
        this->error_ = "out of memory for the ROI";
        return false;
      }
      cut_and_resize(this->image_, roi->x, roi->y, roi->width, roi->height, roi->image);
      roi->result = model->evaluate(roi->image, roi->ccw);
      vTaskDelay(1);
    }
  }
  model->unload();
  return true;
}

void AiOnTheEdge::encode_debug_image_() {
  // fmt2jpg expects BGR order: convert into the work buffer
  if (!this->tmp_.allocate(this->image_.width(), this->image_.height()))
    return;
  const uint8_t *src = this->image_.data();
  uint8_t *dst = this->tmp_.data();
  for (size_t i = 0; i < this->image_.size(); i += 3) {
    dst[i] = src[i + 2];
    dst[i + 1] = src[i + 1];
    dst[i + 2] = src[i];
  }
  uint8_t *out = nullptr;
  size_t out_len = 0;
  if (!fmt2jpg(dst, this->tmp_.size(), this->tmp_.width(), this->tmp_.height(), PIXFORMAT_RGB888,
               this->jpeg_quality_, &out, &out_len)) {
    ESP_LOGW(TAG, "Encoding the aligned image failed");
    return;
  }
  Lock lock(this->data_mutex_);
  free(this->aligned_jpeg_);
  this->aligned_jpeg_ = out;
  this->aligned_jpeg_len_ = out_len;
}

// ---------------------------------------------------------------------------------------------
// Status
// ---------------------------------------------------------------------------------------------

void AiOnTheEdge::update_status_json_() {
  JsonDocument doc;
  doc["status"] = this->status_.load();
  doc["busy"] = this->state_.load() != FlowState::IDLE;
  doc["rounds"] = this->rounds_;
  doc["duration_ms"] = this->duration_;
  // error_ is owned by the processing task while a picture is processed
  doc["error"] = this->state_.load() == FlowState::PROCESSING ? std::string() : this->error_;
  doc["image_width"] = this->image_.width();
  doc["image_height"] = this->image_.height();
  JsonObject align = doc["alignment"].to<JsonObject>();
  align["dx"] = this->alignment_.dx;
  align["dy"] = this->alignment_.dy;
  align["angle"] = this->alignment_.angle;
  align["algorithm"] = algo_to_string(this->align_algo_);

  JsonArray markers = doc["markers"].to<JsonArray>();
  for (auto &m : this->markers_) {
    if (m.image.valid()) {
      JsonObject o = markers.add<JsonObject>();
      o["x"] = m.target_x;
      o["y"] = m.target_y;
      o["w"] = m.image.width();
      o["h"] = m.image.height();
      o["found_x"] = m.found_x;
      o["found_y"] = m.found_y;
    } else {
      markers.add(nullptr);
    }
  }

  JsonObject models = doc["models"].to<JsonObject>();
  auto add_model = [&](const char *key, CnnModel *m) {
    if (m == nullptr)
      return;
    JsonObject o = models[key].to<JsonObject>();
    o["type"] = model_type_to_string(m->type());
    o["input_width"] = m->input_width();
    o["input_height"] = m->input_height();
    o["arena_used"] = m->arena_used();
  };
  add_model("digit", this->digit_model_.get());
  add_model("analog", this->analog_model_.get());

  JsonArray numbers = doc["numbers"].to<JsonArray>();
  for (auto *n : this->numbers_) {
    JsonObject o = numbers.add<JsonObject>();
    o["name"] = n->get_name();
    if (n->evaluator().has_previous_value())
      o["previous_value"] = n->evaluator().get_previous_value();
    if (n->has_result()) {
      const NumberResult &r = n->last_result();
      o["value"] = r.value_str;
      o["raw"] = r.raw;
      o["error"] = r.error;
      if (r.rate_valid)
        o["rate"] = r.rate;
    }
    JsonArray d = o["digits"].to<JsonArray>();
    for (auto &roi : n->digits())
      d.add(roi->result.value);
    JsonArray a = o["analogs"].to<JsonArray>();
    for (auto &roi : n->analogs())
      a.add(roi->result.value);
  }

  std::string out;
  serializeJson(doc, out);
  Lock lock(this->data_mutex_);
  this->status_json_ = std::move(out);
}

// ---------------------------------------------------------------------------------------------
// Web interface
// ---------------------------------------------------------------------------------------------

static bool get_path(AsyncWebServerRequest *request, char *buf, size_t size) {
  char url_buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(url_buf);
  size_t len = std::min(url.size(), size - 1);
  memcpy(buf, url.c_str(), len);
  buf[len] = '\0';
  return strncmp(buf, URL_PREFIX, strlen(URL_PREFIX)) == 0;
}

bool AiOnTheEdge::canHandle(AsyncWebServerRequest *request) const {
  char path[64];
  if (!get_path(request, path, sizeof(path)))
    return false;
  const char *rest = path + strlen(URL_PREFIX);
  return rest[0] == '\0' || rest[0] == '/';
}

void AiOnTheEdge::handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
  if (index == 0) {
    this->body_.clear();
    if (total <= MAX_BODY_SIZE)
      this->body_.reserve(total);
  }
  if (this->body_.size() + len <= MAX_BODY_SIZE)
    this->body_.insert(this->body_.end(), data, data + len);
}

void AiOnTheEdge::send_jpeg_(AsyncWebServerRequest *request, bool raw) {
  Lock lock(this->data_mutex_);
  const uint8_t *data = raw ? this->jpeg_ : this->aligned_jpeg_;
  size_t len = raw ? this->jpeg_len_ : this->aligned_jpeg_len_;
  if (data == nullptr || len == 0) {
    request->send(404, "text/plain", "No image yet, take a picture first");
    return;
  }
  auto *response = request->beginResponse(200, "image/jpeg", data, len);
  response->addHeader("Cache-Control", "no-store");
  request->send(response);
}

void AiOnTheEdge::handleRequest(AsyncWebServerRequest *request) {
  char path[64];
  get_path(request, path, sizeof(path));
  const char *route = path + strlen(URL_PREFIX);
  const bool post = request->method() == HTTP_POST;

  if (!post) {
    if (route[0] == '\0' || strcmp(route, "/") == 0) {
      request->send(request->beginResponse(200, "text/html", this->web_page_, this->web_page_size_));
    } else if (strcmp(route, "/status") == 0) {
      Lock lock(this->data_mutex_);
      request->send(200, "application/json", this->status_json_.c_str());
    } else if (strcmp(route, "/config") == 0) {
      Lock lock(this->data_mutex_);
      std::string cfg = this->has_pending_config_ ? this->pending_config_ : this->config_json_;
      request->send(200, "application/json", cfg.c_str());
    } else if (strcmp(route, "/image.jpg") == 0) {
      this->send_jpeg_(request, false);
    } else if (strcmp(route, "/raw.jpg") == 0) {
      this->send_jpeg_(request, true);
    } else if (strcmp(route, "/marker0") == 0 || strcmp(route, "/marker1") == 0) {
      int i = route[7] - '0';
      Lock lock(this->data_mutex_);
      ReferenceMarker &m = this->markers_[i];
      if (!m.image.valid()) {
        request->send(404, "text/plain", "No marker");
        return;
      }
      // binary: header + RGB data (rendered by the web page)
      std::string bin(sizeof(MarkerHeader) + m.image.size(), '\0');
      MarkerHeader hdr{(uint16_t) m.target_x, (uint16_t) m.target_y, (uint16_t) m.image.width(),
                       (uint16_t) m.image.height()};
      memcpy(&bin[0], &hdr, sizeof(hdr));
      memcpy(&bin[sizeof(hdr)], m.image.data(), m.image.size());
      request->send(request->beginResponse(200, "application/octet-stream", bin));
    } else {
      request->send(404, "text/plain", "Not found");
    }
    return;
  }

  std::vector<uint8_t> body;
  body.swap(this->body_);

  if (strcmp(route, "/config") == 0) {
    std::string json(body.begin(), body.end());
    ParsedConfig cfg;
    std::string error;
    if (!parse_config(json, cfg, &error)) {
      request->send(400, "text/plain", error.c_str());
      return;
    }
    Lock lock(this->data_mutex_);
    this->pending_config_ = std::move(json);
    this->has_pending_config_ = true;
    request->send(200, "application/json", "{\"ok\":true}");
  } else if (strcmp(route, "/marker0") == 0 || strcmp(route, "/marker1") == 0) {
    int i = route[7] - '0';
    MarkerHeader hdr{};
    if (body.size() >= sizeof(hdr))
      memcpy(&hdr, body.data(), sizeof(hdr));
    if (body.size() < sizeof(hdr) || hdr.width == 0 || hdr.height == 0 || hdr.width > MAX_MARKER_SIZE ||
        hdr.height > MAX_MARKER_SIZE || body.size() != sizeof(hdr) + (size_t) hdr.width * hdr.height * 3) {
      request->send(400, "text/plain", "Invalid marker (1..128 pixels, header + RGB data)");
      return;
    }
    Lock lock(this->data_mutex_);
    this->pending_marker_[i] = std::move(body);
    request->send(200, "application/json", "{\"ok\":true}");
  } else if (strcmp(route, "/trigger") == 0) {
    Lock lock(this->data_mutex_);
    this->pending_trigger_ = true;
    request->send(200, "application/json", "{\"ok\":true}");
  } else if (strcmp(route, "/previous_value") == 0) {
    JsonDocument doc = json::parse_json(body.data(), body.size());
    const char *name = doc["number"] | "";
    if (doc.isNull() || !doc["value"].is<double>() || this->get_number(name) == nullptr) {
      request->send(400, "text/plain", "Expected {\"number\": <name>, \"value\": <number>}");
      return;
    }
    Lock lock(this->data_mutex_);
    this->pending_prevalues_.emplace_back(name, doc["value"].as<double>());
    request->send(200, "application/json", "{\"ok\":true}");
  } else {
    request->send(404, "text/plain", "Not found");
  }
}

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
