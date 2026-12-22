#pragma once

#ifdef USE_ESP32

#include <cstdint>
#include <string>
#include <vector>

#include "esphome/components/json/json_util.h"

struct esp_netif_obj;

namespace esphome::ai_on_the_edge {

/// IP and time server settings of the web interface (stored in NVS as JSON).
struct NetworkSettings {
  bool dhcp{true};
  /// DHCP mode: use the fixed address below when no DHCP server answers
  bool fallback{true};
  uint32_t fallback_timeout_s{20};
  std::string ip{"192.168.1.200"};
  std::string subnet{"255.255.255.0"};
  std::string gateway{"192.168.1.1"};
  std::string dns1{"192.168.1.1"};
  std::string dns2;
  /// DHCP mode: use dns1/dns2 instead of the DNS servers from DHCP
  bool dhcp_dns_override{false};
  /// NTP servers; empty: the servers from the YAML configuration (sntp)
  std::vector<std::string> ntp;
};

/// Applies the network settings to the station (WiFi) or Ethernet interface:
///  - static: fixed address as soon as the link is up (the DHCP client is stopped)
///  - DHCP: if no address arrives within fallback_timeout_s, the fixed address is used (until the next reconnect)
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
  void apply_static_(esp_netif_obj *netif);
  void apply_dns_(esp_netif_obj *netif);
  void apply_ntp_();
  void start_dhcp_(esp_netif_obj *netif);

  const char *defaults_json_{"{}"};
  NetworkSettings settings_;
  std::string ntp_names_[3];  ///< lwIP keeps the pointers
  std::vector<std::string> yaml_ntp_;  ///< servers of the sntp time source, restored when the list is cleared
  bool ntp_custom_{false};
  bool link_up_{false};
  uint32_t link_since_{0};
  uint32_t last_check_{0};
  bool static_active_{false};    ///< fixed address set by us (static mode or fallback)
  bool fallback_active_{false};  ///< ... because DHCP did not answer
  bool reapply_{false};          ///< settings changed: apply on the next check
  uint32_t reapply_at_{0};
};

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
