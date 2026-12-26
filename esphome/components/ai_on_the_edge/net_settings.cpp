// SPDX-FileCopyrightText: 2026 Nico Ueberfeldt
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef USE_ESP32

#include "net_settings.h"

#include <algorithm>
#include <cstring>
#include <utility>
#include <ctime>

#include <esp_netif.h>
#include <lwip/dns.h>
#include <lwip/tcpip.h>
#include <esp_sntp.h>
#include <nvs.h>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome::ai_on_the_edge {

static const char *const TAG = "ai_on_the_edge.network";
static const char *const NVS_NAMESPACE = "ai_on_the_edge";
static const char *const NVS_KEY = "network";
static constexpr uint32_t CHECK_INTERVAL_MS = 250;
#ifdef CONFIG_LWIP_SNTP_MAX_SERVERS
static constexpr int MAX_NTP = CONFIG_LWIP_SNTP_MAX_SERVERS < 3 ? CONFIG_LWIP_SNTP_MAX_SERVERS : 3;
#else
static constexpr int MAX_NTP = 1;
#endif

static bool parse_ip(const std::string &s, esp_ip4_addr_t *out) {
  return !s.empty() && esp_netif_str_to_ip4(s.c_str(), out) == ESP_OK;
}

static std::string ip_to_string(uint32_t addr) {
  esp_ip4_addr_t ip{addr};
  char buf[16];
  esp_ip4addr_ntoa(&ip, buf, sizeof(buf));
  return buf;
}

bool NetworkManager::parse(const std::string &json, NetworkSettings &out, std::string *error) const {
  // start from the YAML defaults, then the given keys
  JsonDocument defaults = json::parse_json((const uint8_t *) this->defaults_json_, strlen(this->defaults_json_));
  JsonDocument doc = json::parse_json((const uint8_t *) json.data(), json.size());
  if (doc.isNull() || !doc.is<JsonObject>()) {
    *error = "invalid JSON";
    return false;
  }
  out = NetworkSettings{};
  for (JsonObjectConst src : {defaults.as<JsonObjectConst>(), doc.as<JsonObjectConst>()}) {
    if (src.isNull())
      continue;
    // older settings may still have mode, ip, subnet, gateway and fallback: ignored (always DHCP)
    for (auto [key, field] : {std::pair<const char *, std::string *>{"dns1", &out.dns1}, {"dns2", &out.dns2}}) {
      if (src[key].is<const char *>())
        *field = src[key].as<const char *>();
    }
    if (src["dhcp_dns_override"].is<bool>())
      out.dhcp_dns_override = src["dhcp_dns_override"];
    if (src["ntp"].is<JsonArrayConst>()) {
      out.ntp.clear();
      for (JsonVariantConst v : src["ntp"].as<JsonArrayConst>()) {
        std::string s = v | "";
        if (!s.empty() && out.ntp.size() < (size_t) MAX_NTP)
          out.ntp.push_back(s);
      }
    }
  }

  esp_ip4_addr_t dns;
  if (out.dhcp_dns_override && !parse_ip(out.dns1, &dns)) {
    *error = "own DNS servers: the first one is missing";
    return false;
  }
  for (const std::string *d : {&out.dns1, &out.dns2}) {
    if (!d->empty() && !parse_ip(*d, &dns)) {
      *error = "invalid DNS server";
      return false;
    }
  }
  for (const auto &s : out.ntp) {
    if (s.size() > 63 || s.find_first_of(" /\\\"") != std::string::npos) {
      *error = "invalid NTP server name";
      return false;
    }
  }
  return true;
}

void NetworkManager::setup() {
  std::string json = "{}";
  nvs_handle_t handle;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
    size_t len = 0;
    if (nvs_get_blob(handle, NVS_KEY, nullptr, &len) == ESP_OK && len > 0 && len < 2048) {
      json.resize(len);
      if (nvs_get_blob(handle, NVS_KEY, &json[0], &len) != ESP_OK)
        json = "{}";
    }
    nvs_close(handle);
  }
  std::string error;
  if (!this->parse(json, this->settings_, &error)) {
    ESP_LOGE(TAG, "Stored network settings invalid (%s), using the defaults", error.c_str());
    this->parse("{}", this->settings_, &error);
  }
  // sntp (setup priority BEFORE_CONNECTION) has set its servers already
  for (int i = 0; i < MAX_NTP; i++) {
    const char *name = esp_sntp_getservername(i);
    if (name != nullptr && name[0] != '\0')
      this->yaml_ntp_.emplace_back(name);
  }
  ESP_LOGCONFIG(TAG, "Network: DHCP%s%s", this->settings_.dhcp_dns_override ? ", DNS " : "",
                this->settings_.dhcp_dns_override ? this->settings_.dns1.c_str() : "");
  this->apply_ntp_();
}

void NetworkManager::set(const NetworkSettings &settings, const std::string &json) {
  nvs_handle_t handle;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (err == ESP_OK) {
    err = nvs_set_blob(handle, NVS_KEY, json.data(), json.size());
    if (err == ESP_OK)
      err = nvs_commit(handle);
    nvs_close(handle);
  }
  if (err != ESP_OK)
    ESP_LOGE(TAG, "Storing the network settings failed: %s", esp_err_to_name(err));
  this->settings_ = settings;
  this->apply_ntp_();
  // applied a moment later, so that the answer to the web request still leaves with the old address
  this->reapply_ = true;
  this->reapply_at_ = millis() + 1000;
}

esp_netif_obj *NetworkManager::netif_() const {
  esp_netif_t *n = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  if (n == nullptr)
    n = esp_netif_get_handle_from_ifkey("ETH_DEF");
  return n;
}

void NetworkManager::apply_dns_(esp_netif_obj *netif) {
  const esp_netif_dns_type_t types[2] = {ESP_NETIF_DNS_MAIN, ESP_NETIF_DNS_BACKUP};
  const std::string *own[2] = {&this->settings_.dns1, &this->settings_.dns2};
  for (int i = 0; i < 2; i++) {
    esp_netif_dns_info_t cur{}, want{};
    esp_netif_get_dns_info(netif, types[i], &cur);
    if (!this->dns_applied_)
      this->dhcp_dns_[i] = cur.ip.u_addr.ip4.addr;  // from DHCP: restored when switched off
    want.ip.type = ESP_IPADDR_TYPE_V4;
    if (this->settings_.dhcp_dns_override) {
      if (!parse_ip(*own[i], &want.ip.u_addr.ip4))
        continue;  // no second own server: the one from DHCP stays
    } else {
      want.ip.u_addr.ip4.addr = this->dhcp_dns_[i];
    }
    if (cur.ip.u_addr.ip4.addr == want.ip.u_addr.ip4.addr)
      continue;
    if (want.ip.u_addr.ip4.addr != 0) {
      esp_netif_set_dns_info(netif, types[i], &want);
    } else {
      // DHCP had no such server: esp_netif refuses 0.0.0.0, lwIP clears it
#if LWIP_TCPIP_CORE_LOCKING
      LOCK_TCPIP_CORE();
      dns_setserver(i, nullptr);
      UNLOCK_TCPIP_CORE();
#endif
    }
  }
  this->dns_applied_ = this->settings_.dhcp_dns_override;
}

void NetworkManager::apply_ntp_() {
  const bool custom = !this->settings_.ntp.empty();
  if (!custom && !this->ntp_custom_)
    return;  // the servers of the sntp time source (YAML) stay
  const std::vector<std::string> &servers = custom ? this->settings_.ntp : this->yaml_ntp_;
  this->ntp_custom_ = custom;
  if (servers.empty()) {
    esp_sntp_stop();
    return;
  }
  esp_sntp_stop();
  if (esp_sntp_getoperatingmode() != ESP_SNTP_OPMODE_POLL)
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
  for (int i = 0; i < MAX_NTP; i++) {
    this->ntp_names_[i] = i < (int) servers.size() ? servers[i] : "";
    esp_sntp_setservername(i, this->ntp_names_[i].empty() ? nullptr : this->ntp_names_[i].c_str());
  }
  esp_sntp_init();
  ESP_LOGI(TAG, "NTP server: %s", this->ntp_names_[0].c_str());
}

void NetworkManager::loop() {
  const uint32_t now = millis();
  if (now - this->last_check_ < CHECK_INTERVAL_MS)
    return;
  this->last_check_ = now;
  esp_netif_t *netif = this->netif_();
  if (netif == nullptr)
    return;

  if (!esp_netif_is_netif_up(netif)) {
    this->dns_applied_ = false;  // a new lease brings the DHCP servers again
    return;
  }
  if (this->reapply_ && (int32_t) (now - this->reapply_at_) < 0)
    return;  // new settings: wait until the answer to the web request has left
  esp_netif_ip_info_t info{};
  esp_netif_get_ip_info(netif, &info);
  if (info.ip.addr == 0)
    return;  // no DHCP answer yet (without one, the WiFi component opens the access point)
  if (this->reapply_) {
    this->reapply_ = false;
    if (this->dns_applied_ || this->settings_.dhcp_dns_override)
      this->apply_dns_(netif);  // own servers changed, or switched off: the DHCP ones again
    return;
  }
  if (this->settings_.dhcp_dns_override) {
    // DHCP (also a lease renewal) may set its own DNS servers again
    esp_netif_dns_info_t cur{}, want{};
    esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &cur);
    if (!this->dns_applied_ ||
        (parse_ip(this->settings_.dns1, &want.ip.u_addr.ip4) && cur.ip.u_addr.ip4.addr != want.ip.u_addr.ip4.addr)) {
      this->dns_applied_ = false;  // the servers present now are the DHCP ones
      this->apply_dns_(netif);
    }
  }
}

void NetworkManager::status_json(JsonObject o) const {
  esp_netif_t *netif = this->netif_();
  esp_netif_ip_info_t info{};
  if (netif != nullptr)
    esp_netif_get_ip_info(netif, &info);
  o["ip"] = ip_to_string(info.ip.addr);
  o["source"] = info.ip.addr == 0 ? "none" : "dhcp";
}

void NetworkManager::to_json(JsonObject root) const {
  const NetworkSettings &s = this->settings_;
  JsonObject st = root["settings"].to<JsonObject>();
  st["dns1"] = s.dns1;
  st["dns2"] = s.dns2;
  st["dhcp_dns_override"] = s.dhcp_dns_override;
  JsonArray ntp = st["ntp"].to<JsonArray>();
  for (const auto &n : s.ntp)
    ntp.add(n);

  JsonObject cur = root["current"].to<JsonObject>();
  this->status_json(cur);
  esp_netif_t *netif = this->netif_();
  esp_netif_ip_info_t info{};
  if (netif != nullptr) {
    esp_netif_get_ip_info(netif, &info);
    cur["interface"] = esp_netif_get_desc(netif);
    cur["link"] = esp_netif_is_netif_up(netif);
    JsonArray dns = cur["dns"].to<JsonArray>();
    for (auto type : {ESP_NETIF_DNS_MAIN, ESP_NETIF_DNS_BACKUP}) {
      esp_netif_dns_info_t d{};
      if (esp_netif_get_dns_info(netif, type, &d) == ESP_OK && d.ip.u_addr.ip4.addr != 0)
        dns.add(ip_to_string(d.ip.u_addr.ip4.addr));
    }
  }
  cur["subnet"] = ip_to_string(info.netmask.addr);
  cur["gateway"] = ip_to_string(info.gw.addr);

  JsonObject t = root["time"].to<JsonObject>();
  const time_t now = ::time(nullptr);
  t["valid"] = now > 1600000000;
  t["now"] = (int64_t) now;
  t["sntp"] = esp_sntp_enabled();
  JsonArray servers = t["servers"].to<JsonArray>();
  for (int i = 0; i < MAX_NTP; i++) {
    const char *name = esp_sntp_getservername(i);
    if (name != nullptr && name[0] != '\0')
      servers.add(name);
  }
  t["max_servers"] = MAX_NTP;
}

}  // namespace esphome::ai_on_the_edge

#endif  // USE_ESP32
