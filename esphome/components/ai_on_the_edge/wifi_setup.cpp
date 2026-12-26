// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "wifi_setup.h"

#if defined(USE_ESP32) && defined(USE_WIFI)

#include <algorithm>
#include <cstring>
#include <vector>

#include <esp_event.h>
#include <esp_wifi.h>
#include <nvs.h>

#include "ai_on_the_edge.h"
#include "esphome/components/network/ip_address.h"
#include "esphome/components/wifi/scan_list.h"
#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/application.h"
#include "esphome/core/log.h"

namespace esphome::ai_on_the_edge {

static const char *const TAG = "ai_on_the_edge.wifi";
static const char *const NVS_NAMESPACE = "ai_on_the_edge";
static const char *const NVS_KEY = "wifi";
static const char *const NVS_KEY_HOSTNAME = "hostname";
static constexpr uint32_t JSON_INTERVAL_MS = 2000;
static constexpr uint32_t RESTART_DELAY_MS = 1500;
static constexpr size_t MAX_NETWORKS = 20;

struct WifiOptions {
  uint8_t version;
  uint8_t hidden;
  uint8_t min_auth;
  uint8_t reserved;
};

static const char *min_auth_name(uint8_t m) { return m == 0 ? "wpa" : m == 2 ? "wpa3" : "wpa2"; }

// Host name rules of ESPHome: lowercase letters, digits and '-', at most 31 characters
static bool valid_hostname(const std::string &name) {
  if (name.empty() || name.size() > 31 || name.front() == '-' || name.back() == '-')
    return false;
  return std::all_of(name.begin(), name.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'; });
}

static bool valid_password(const std::string &pw) {
  if (pw.empty())
    return true;  // open network
  if (pw.size() == 64)
    return std::all_of(pw.begin(), pw.end(), [](char c) { return isxdigit((unsigned char) c); });
  return pw.size() >= 8 && pw.size() <= 63 &&
         std::all_of(pw.begin(), pw.end(), [](char c) { return c >= 0x20 && c < 0x7f; });
}

// "{name}": name of the device in the YAML, "{mac}": last 3 bytes of the MAC address
std::string WifiSetup::expand_(const std::string &tmpl) const {
  uint8_t mac[6];
  get_mac_address_raw(mac);
  char suffix[7];
  snprintf(suffix, sizeof(suffix), "%02x%02x%02x", mac[3], mac[4], mac[5]);
  std::string out = tmpl;
  for (size_t pos; (pos = out.find("{name}")) != std::string::npos;)
    out.replace(pos, 6, this->yaml_name_);
  for (size_t pos; (pos = out.find("{mac}")) != std::string::npos;)
    out.replace(pos, 5, suffix);
  return out;
}

void WifiSetup::setup() {
  auto *wifi = wifi::global_wifi_component;

  // Host name: the one stored in the web interface, otherwise the template ("{name}-{mac}").
  // Set before WiFi (DHCP host name) and mDNS start, which take it from App.
  this->yaml_name_ = std::string(App.get_name().c_str(), App.get_name().size());
  this->default_name_ = this->expand_(this->hostname_template_);
  if (!valid_hostname(this->default_name_))
    this->default_name_ = this->yaml_name_;
  std::string name = this->default_name_;
  nvs_handle_t handle;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
    char stored[sizeof(this->hostname_buf_)];
    size_t hlen = sizeof(stored);
    if (nvs_get_str(handle, NVS_KEY_HOSTNAME, stored, &hlen) == ESP_OK && valid_hostname(stored)) {
      name = stored;
      ESP_LOGI(TAG, "Host name from the web interface: %s", stored);
    }
    WifiOptions opt{};
    size_t len = sizeof(opt);
    if (nvs_get_blob(handle, NVS_KEY, &opt, &len) == ESP_OK && len == sizeof(opt) && opt.version == 1) {
      this->has_options_ = true;
      this->hidden_ = opt.hidden != 0;
      this->min_auth_ = std::min<uint8_t>(opt.min_auth, 2);
    }
    nvs_close(handle);
  }
  if (name != this->yaml_name_) {
    snprintf(this->hostname_buf_, sizeof(this->hostname_buf_), "%s", name.c_str());
    const StringRef &friendly = App.get_friendly_name();
    App.pre_setup(this->hostname_buf_, strlen(this->hostname_buf_), friendly.c_str(), friendly.size());
  }
  if (this->has_options_)
    wifi->set_min_auth_mode(static_cast<wifi::WifiMinAuthMode>(this->min_auth_));

  this->ap_ssid_ = this->expand_(this->ap_ssid_template_);
  if (this->ap_ssid_.size() > 32)
    this->ap_ssid_.resize(32);
  if (wifi->has_ap()) {
    wifi::WiFiAP ap = wifi->get_ap();
    ap.set_ssid(this->ap_ssid_);
    wifi->set_ap(ap);
  }

  // Why connecting fails, for the web interface (wrong password and weak signal look alike in the log)
  esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &WifiSetup::on_disconnected_, this);
  esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, &WifiSetup::on_sta_start_, this);

  // Before the captive portal adds its handler (it answers every GET while the access point runs)
  this->web_base_->init();
  this->web_base_->add_handler(this);
}

// Station with 802.11b/g (see loop()): set when the driver starts, before the first attempt
void WifiSetup::on_sta_start_(void *arg, const char *base, int32_t id, void *data) {
  const esp_err_t err = esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Network protocol: %s", esp_err_to_name(err));
}

void WifiSetup::on_disconnected_(void *arg, const char *base, int32_t id, void *data) {
  auto *self = static_cast<WifiSetup *>(arg);
  const auto *ev = static_cast<const wifi_event_sta_disconnected_t *>(data);
  if (ev->reason == WIFI_REASON_ASSOC_LEAVE)
    return;  // disconnected on purpose (scan, restart)
  self->fail_reason_ = ev->reason;
  self->fail_rssi_ = ev->rssi;
  self->fail_count_++;
}

// The failure in words; wrong password and weak signal give the same reason codes
static const char *fail_text(uint8_t reason) {
  switch (reason) {
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
      return "key exchange failed: wrong password, or the signal is too weak";
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
      return "network not found (out of range, or the encryption setting does not match)";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_AUTH_EXPIRE:
    case WIFI_REASON_ASSOC_FAIL:
    case WIFI_REASON_CONNECTION_FAIL:
    case WIFI_REASON_BEACON_TIMEOUT:
      return "the router did not answer: the signal is too weak";
    case WIFI_REASON_ASSOC_TOOMANY:
      return "the router accepts no more devices";
    default:
      return "connection lost";
  }
}

void WifiSetup::dump_config() {
  ESP_LOGCONFIG(TAG,
                "WiFi setup:\n"
                "  Access point: %s\n"
                "  Stored options: %s (hidden %s, minimum %s)",
                this->ap_ssid_.c_str(), YESNO(this->has_options_), YESNO(this->hidden_),
                min_auth_name(this->min_auth_));
}

void WifiSetup::loop() {
  auto *wifi = wifi::global_wifi_component;

  // The WiFi component has loaded the stored network by now (its setup ran after ours)
  if (!this->hidden_applied_) {
    this->hidden_applied_ = true;
    if (this->hidden_ && wifi->has_sta()) {
      wifi::WiFiAP sta = wifi->get_sta();
      if (!sta.get_hidden()) {
        sta.set_hidden(true);
        wifi->set_sta(sta);
      }
    }
  }

  // 802.11b/g without n, on the access point and on the network: the fast HT rates fail first
  // under the camera's interference and with a weak signal; until the rate control had stepped down
  // the first seconds were lost (a new client on the access point got no DHCP answer for 10-60 s).
  // 54 Mbit/s are plenty for this device. Checked again whenever WiFi is (re)started; set on the
  // station when the driver starts, before it connects (on_sta_start_).
  const uint32_t now = millis();
  if (now - this->ap_protocol_check_ > 1000) {
    this->ap_protocol_check_ = now;
    wifi_mode_t mode;
    uint8_t protocol;
    constexpr uint8_t BG = WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G;
    if (esp_wifi_get_mode(&mode) == ESP_OK) {
      if ((mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA) && esp_wifi_get_protocol(WIFI_IF_AP, &protocol) == ESP_OK &&
          protocol != BG) {
        const esp_err_t err = esp_wifi_set_protocol(WIFI_IF_AP, BG);
        if (err != ESP_OK)
          ESP_LOGW(TAG, "Access point protocol: %s", esp_err_to_name(err));
      }
    }
  }

  bool apply = false, apply_hostname = false;
  WifiRequest req;
  std::string hostname;
  {
    LockGuard lock(this->mutex_);
    if (this->has_pending_hostname_) {
      this->has_pending_hostname_ = false;
      hostname = std::move(this->pending_hostname_);
      apply_hostname = true;
    }
    if (this->has_pending_) {
      this->has_pending_ = false;
      req = std::move(this->pending_);
      apply = true;
    }
  }
  if (apply)
    this->apply_(req);
  if (apply_hostname) {
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
      err = hostname.empty() ? nvs_erase_key(handle, NVS_KEY_HOSTNAME) : nvs_set_str(handle, NVS_KEY_HOSTNAME, hostname.c_str());
      if (err == ESP_ERR_NVS_NOT_FOUND)
        err = ESP_OK;
      if (err == ESP_OK)
        err = nvs_commit(handle);
      nvs_close(handle);
    }
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Could not store the host name: %s", esp_err_to_name(err));
    } else {
      ESP_LOGI(TAG, "Host name '%s', restarting", hostname.empty() ? this->default_name_.c_str() : hostname.c_str());
      this->restarting_ = true;
      this->set_timeout("restart", RESTART_DELAY_MS, []() { App.safe_reboot(); });
    }
    apply = true;  // update the JSON now
  }

  if (apply || this->last_json_ == 0 || now - this->last_json_ >= JSON_INTERVAL_MS) {
    this->last_json_ = now == 0 ? 1 : now;
    this->update_json_();
  }
}

void WifiSetup::apply_(const WifiRequest &req) {
  auto *wifi = wifi::global_wifi_component;
  std::string password = req.password;
  if (req.keep_password && wifi->has_sta()) {
    StringRef pw = wifi->get_sta().get_password();
    password.assign(pw.c_str(), pw.size());
  }
  ESP_LOGI(TAG, "New network " LOG_SECRET("'%s'") " (hidden %s, minimum %s), restarting", req.ssid.c_str(),
           YESNO(req.hidden), min_auth_name(req.min_auth));
  // Stored like the captive portal does it, so both ways of setting up agree
  wifi->save_wifi_sta(req.ssid, password);

  WifiOptions opt{1, (uint8_t) req.hidden, req.min_auth, 0};
  nvs_handle_t handle;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (err == ESP_OK) {
    err = nvs_set_blob(handle, NVS_KEY, &opt, sizeof(opt));
    if (err == ESP_OK)
      err = nvs_commit(handle);
    nvs_close(handle);
  }
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Could not store the WiFi options: %s", esp_err_to_name(err));

  // A restart starts cleanly with the new network (and the access point again if it fails)
  this->restarting_ = true;
  this->set_timeout("restart", RESTART_DELAY_MS, []() { App.safe_reboot(); });
}

void WifiSetup::update_json_() {
  auto *wifi = wifi::global_wifi_component;
  JsonDocument doc;
  char buf[network::IP_ADDRESS_BUFFER_SIZE > 33 ? network::IP_ADDRESS_BUFFER_SIZE : 33];

  const bool connected = wifi->is_connected();
  doc["connected"] = connected;
  doc["mode"] = connected ? "station" : wifi->is_ap_active() ? "access_point" : "connecting";
  if (connected) {
    doc["ssid"] = wifi->wifi_ssid_to(std::span<char, wifi::SSID_BUFFER_SIZE>(buf, wifi::SSID_BUFFER_SIZE));
    doc["rssi"] = wifi->wifi_rssi();
    doc["channel"] = wifi->get_wifi_channel();
    uint8_t protocol = 0;
    if (esp_wifi_get_protocol(WIFI_IF_STA, &protocol) == ESP_OK)
      doc["protocol"] = (protocol & WIFI_PROTOCOL_11N) ? "802.11b/g/n" : "802.11b/g";
  }
  doc["hostname"] = App.get_name();
  doc["hostname_default"] = this->default_name_;
  doc["ap_ssid"] = this->ap_ssid_;
  doc["ap_timeout_s"] = this->ap_timeout_s_;
  doc["ap_active"] = wifi->is_ap_active();
  if (wifi->is_ap_active())
    doc["ap_ip"] = wifi->wifi_soft_ap_ip().str_to(buf);

  JsonObject cfg = doc["configured"].to<JsonObject>();
  if (wifi->has_sta()) {
    wifi::WiFiAP sta = wifi->get_sta();
    cfg["ssid"] = std::string(sta.get_ssid().c_str(), sta.get_ssid().size());
    cfg["has_password"] = !sta.get_password().empty();
  } else {
    cfg["ssid"] = "";
    cfg["has_password"] = false;
  }
  cfg["hidden"] = this->hidden_;
  cfg["min_auth"] = min_auth_name(this->min_auth_);
  doc["restarting"] = this->restarting_;
  if (!connected && this->fail_count_.load() != 0) {
    JsonObject f = doc["last_failure"].to<JsonObject>();
    f["reason"] = fail_text(this->fail_reason_.load());
    f["code"] = this->fail_reason_.load();
    f["rssi"] = this->fail_rssi_.load();
    f["count"] = this->fail_count_.load();
  }

  // Networks of the last scan: each SSID once, strongest first
  struct Net {
    std::string ssid;
    int8_t rssi;
    bool lock;
  };
  std::vector<Net> nets;
  {
    wifi::ScanResultsLock lock(wifi);
    const auto &results = wifi->get_scan_result();
    for (const auto &scan : results) {
      bool with_auth;
      if (!wifi::should_show_scan_entry(results, scan, with_auth))
        continue;
      StringRef s = scan.get_ssid();
      nets.push_back({std::string(s.c_str(), s.size()), scan.get_rssi(), with_auth});
    }
  }
  std::sort(nets.begin(), nets.end(), [](const Net &a, const Net &b) { return a.rssi > b.rssi; });
  if (nets.size() > MAX_NETWORKS)
    nets.resize(MAX_NETWORKS);
  JsonArray arr = doc["networks"].to<JsonArray>();
  for (const auto &n : nets) {
    JsonObject o = arr.add<JsonObject>();
    o["ssid"] = n.ssid;
    o["rssi"] = n.rssi;
    o["lock"] = n.lock;
  }

  std::string json;
  serializeJson(doc, json);
  LockGuard lock(this->mutex_);
  this->json_ = std::move(json);
  this->configured_ssid_ = cfg["ssid"].as<std::string>();
}

std::string WifiSetup::json() const {
  LockGuard lock(this->mutex_);
  return this->json_;
}

bool WifiSetup::parse_(const uint8_t *data, size_t len, WifiRequest &out, std::string *error) {
  JsonDocument doc = json::parse_json(data, len);
  if (doc.isNull() || !doc["ssid"].is<const char *>()) {
    *error = "Expected {\"ssid\": ..., \"password\": ..., \"hidden\": ..., \"min_auth\": ...}";
    return false;
  }
  out.ssid = doc["ssid"].as<std::string>();
  if (out.ssid.empty() || out.ssid.size() > 32) {
    *error = "The network name (SSID) needs 1 to 32 characters";
    return false;
  }
  out.keep_password = !doc["password"].is<const char *>();
  if (!out.keep_password) {
    out.password = doc["password"].as<std::string>();
    if (!valid_password(out.password)) {
      *error = "The password needs 8 to 63 characters (or 64 hex digits; empty for an open network)";
      return false;
    }
  }
  out.hidden = doc["hidden"] | false;
  const std::string auth = doc["min_auth"] | "wpa2";
  if (auth == "wpa") {
    out.min_auth = 0;
  } else if (auth == "wpa2") {
    out.min_auth = 1;
  } else if (auth == "wpa3") {
    out.min_auth = 2;
  } else {
    *error = "min_auth: wpa, wpa2 or wpa3";
    return false;
  }
  return true;
}

bool WifiSetup::request(const uint8_t *data, size_t len, std::string *error) {
  WifiRequest req;
  if (!parse_(data, len, req, error))
    return false;
  LockGuard lock(this->mutex_);
  if (req.keep_password && req.ssid != this->configured_ssid_) {
    *error = "Enter the password of the new network";
    return false;
  }
  this->pending_ = std::move(req);
  this->has_pending_ = true;
  return true;
}

bool WifiSetup::request_hostname(const uint8_t *data, size_t len, std::string *error) {
  JsonDocument doc = json::parse_json(data, len);
  if (doc.isNull() || !doc["hostname"].is<const char *>()) {
    *error = "Expected {\"hostname\": ...}";
    return false;
  }
  std::string name = doc["hostname"].as<std::string>();
  if (name == this->default_name_)
    name.clear();
  if (!name.empty() && !valid_hostname(name)) {
    *error = "Host name: 1 to 31 lowercase letters, digits and '-' (not at the start or end)";
    return false;
  }
  LockGuard lock(this->mutex_);
  this->pending_hostname_ = std::move(name);
  this->has_pending_hostname_ = true;
  return true;
}

bool WifiSetup::captive_(AsyncWebServerRequest *request) const {
  // Only while the access point is up for the setup: phones then open the web interface by themselves
  auto *wifi = wifi::global_wifi_component;
  return request->method() == HTTP_GET && wifi->is_ap_active() && !wifi->is_connected();
}

bool WifiSetup::canHandle(AsyncWebServerRequest *request) const {
  return this->parent_->canHandle(request) || this->captive_(request);
}

void WifiSetup::handleRequest(AsyncWebServerRequest *request) {
  if (this->parent_->canHandle(request)) {
    if (!this->parent_->web_ready()) {
      request->send(503, "text/plain", "Starting, try again in a moment");
      return;
    }
    this->parent_->handleRequest(request);
    return;
  }
  char ip[network::IP_ADDRESS_BUFFER_SIZE];
  std::string url = "http://";
  url += wifi::global_wifi_component->wifi_soft_ap_ip().str_to(ip);
  url += "/setup/";
  request->redirect(url);
}

void WifiSetup::handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
  if (this->parent_->canHandle(request) && this->parent_->web_ready())
    this->parent_->handleBody(request, data, len, index, total);
}

}  // namespace esphome::ai_on_the_edge

#endif
