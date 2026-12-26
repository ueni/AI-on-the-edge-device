/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

// WiFi setup from the web interface: network (SSID, password, hidden, minimum encryption) and the
// access point for the first setup.
//
// Without a stored network ESPHome starts the access point "<name>-<mac>". This component
// runs before the WiFi component: it names the access point, applies the stored options and puts
// the web interface in front of the captive portal, so that every page a phone opens on the access
// point leads to /setup. The network itself is stored where the captive portal stores it
// (wifi::save_wifi_sta), the options in the NVS of this component.

#include "esphome/core/defines.h"

#if defined(USE_ESP32) && defined(USE_WIFI)

#include <atomic>
#include <string>

#include "esphome/components/json/json_util.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/core/component.h"
#include "esphome/core/helpers.h"

namespace esphome::ai_on_the_edge {

class AiOnTheEdge;

struct WifiRequest {
  std::string ssid;
  std::string password;
  bool keep_password{false};  // no password given: keep the stored one (same network)
  bool hidden{false};
  uint8_t min_auth{1};  // wifi::WifiMinAuthMode: 0 WPA, 1 WPA2, 2 WPA3
};

class WifiSetup : public Component, public AsyncWebHandler {
 public:
  float get_setup_priority() const override { return setup_priority::WIFI + 0.5f; }
  void setup() override;
  void loop() override;
  void dump_config() override;

  // AsyncWebHandler: in front of the captive portal, hands /setup to the main component
  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;
  void handleBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) override;

  void set_parent(AiOnTheEdge *parent) { this->parent_ = parent; }
  void set_web_base(web_server_base::WebServerBase *base) { this->web_base_ = base; }
  void set_ap_ssid(const std::string &tmpl) { this->ap_ssid_template_ = tmpl; }
  void set_hostname(const std::string &tmpl) { this->hostname_template_ = tmpl; }
  /// ap_timeout of the WiFi component (0: no access point), shown in the web interface
  void set_ap_timeout_s(uint32_t s) { this->ap_timeout_s_ = s; }

  /// Status for the web interface (built in the main loop, any task may read it)
  std::string json() const;
  /// Checks a POST /setup/wifi body; on success the network is stored and the device restarts
  bool request(const uint8_t *data, size_t len, std::string *error);
  /// POST /setup/hostname {"hostname": "..."} ("" = name from the YAML); restarts the device
  bool request_hostname(const uint8_t *data, size_t len, std::string *error);

 protected:
  static bool parse_(const uint8_t *data, size_t len, WifiRequest &out, std::string *error);
  void apply_(const WifiRequest &req);
  void update_json_();
  bool captive_(AsyncWebServerRequest *request) const;
  static void on_disconnected_(void *arg, const char *base, int32_t id, void *data);
  static void on_sta_start_(void *arg, const char *base, int32_t id, void *data);

  AiOnTheEdge *parent_{nullptr};
  web_server_base::WebServerBase *web_base_{nullptr};
  std::string ap_ssid_template_{"{name}-{mac}"};
  std::string hostname_template_{"{name}-{mac}"};
  std::string expand_(const std::string &tmpl) const;
  std::string yaml_name_;
  std::string ap_ssid_;
  bool hidden_{false};
  bool has_options_{false};
  uint8_t min_auth_{1};
  bool hidden_applied_{false};
  uint32_t ap_protocol_check_{0};
  // why the last connection attempt failed (WiFi event task writes, main loop reads)
  std::atomic<uint8_t> fail_reason_{0};
  std::atomic<int8_t> fail_rssi_{0};
  std::atomic<uint32_t> fail_count_{0};
  bool restarting_{false};
  uint32_t ap_timeout_s_{0};
  uint32_t last_json_{0};

  mutable Mutex mutex_;  // guards json_ and pending_
  std::string json_{"{}"};
  std::string configured_ssid_;
  bool has_pending_hostname_{false};
  std::string pending_hostname_;
  std::string default_name_;  ///< name from the YAML
  char hostname_buf_[32]{};   ///< name from the web interface (App keeps a reference)
  bool has_pending_{false};
  WifiRequest pending_;
};

}  // namespace esphome::ai_on_the_edge

#endif
