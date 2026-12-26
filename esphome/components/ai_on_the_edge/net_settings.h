/*
 * SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#ifdef USE_ESP32

#include <cstdint>
#include <string>
#include <vector>

#include "esphome/components/json/json_util.h"

struct esp_netif_obj;

namespace esphome::ai_on_the_edge {

/// DNS and time server settings of the web interface (stored in NVS as JSON). The address always comes
/// from DHCP; without an answer the WiFi component opens the access point after its ap_timeout.
struct NetworkSettings {
  std::string dns1;
  std::string dns2;
  /// use dns1/dns2 instead of the DNS servers from DHCP
  bool dhcp_dns_override{false};
  /// NTP servers; empty: the servers from the YAML configuration (sntp)
  std::vector<std::string> ntp;
};

/// Applies the network settings to the station (WiFi) or Ethernet interface: own DNS servers instead of
/// the ones from DHCP (set again after every lease, the DHCP ones restored when switched off).
/// The NTP servers are set in lwIP SNTP (started here if no sntp time source is configured).
class NetworkManager {
 public:
  void set_defaults_json(const char *json) { this->defaults_json_ = json; }
  void setup();
  void loop();

  /// Parse and check settings (unset keys: defaults). False with an error message if invalid.
  bool parse(const std::string &json, NetworkSettings &out, std::string *error) const;
  /// Store and apply (from the main loop)
  void set(const NetworkSettings &settings, const std::string &json);

  /// settings, current address and time state for GET /network
  void to_json(JsonObject root) const;
  /// short form for the status: address and its source
  void status_json(JsonObject o) const;

 protected:
  esp_netif_obj *netif_() const;
  void apply_dns_(esp_netif_obj *netif);
  void apply_ntp_();

  const char *defaults_json_{"{}"};
  NetworkSettings settings_;
  std::string ntp_names_[3];  ///< lwIP keeps the pointers
  std::vector<std::string> yaml_ntp_;  ///< servers of the sntp time source, restored when the list is cleared
  bool ntp_custom_{false};
  uint32_t last_check_{0};
  bool dns_applied_{false};   ///< own DNS servers set (DHCP ones saved below)
  uint32_t dhcp_dns_[2]{};    ///< DNS servers from DHCP, restored when the own ones are switched off
  bool reapply_{false};       ///< settings changed: apply on the next check
  uint32_t reapply_at_{0};
};

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
