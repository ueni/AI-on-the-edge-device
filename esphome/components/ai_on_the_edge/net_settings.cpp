#ifdef USE_ESP32

#include "net_settings.h"

#include <algorithm>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <ctime>

#include <esp_netif.h>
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

static bool valid_mask(uint32_t mask_host_order) {
  // contiguous ones from the top, not 0
  return mask_host_order != 0 && ((~mask_host_order + 1) & ~mask_host_order) == 0;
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
    if (src["mode"].is<const char *>())
      out.dhcp = strcmp(src["mode"].as<const char *>(), "static") != 0;
    if (src["fallback"].is<bool>())
      out.fallback = src["fallback"];
    if (src["fallback_timeout"].is<int>())
      out.fallback_timeout_s = std::max(5, std::min(40, src["fallback_timeout"].as<int>()));  // WiFi gives up after 46 s
    const std::initializer_list<std::pair<const char *, std::string *>> fields = {
        {"ip", &out.ip}, {"subnet", &out.subnet}, {"gateway", &out.gateway}, {"dns1", &out.dns1}, {"dns2", &out.dns2}};
    for (auto [key, field] : fields) {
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

  esp_ip4_addr_t ip, mask, gw, dns;
  const bool needs_address = !out.dhcp || out.fallback;
  if (needs_address) {
    if (!parse_ip(out.ip, &ip) || ip.addr == 0) {
      *error = "invalid IP address";
      return false;
    }
    if (!parse_ip(out.subnet, &mask) || !valid_mask(__builtin_bswap32(mask.addr))) {
      *error = "invalid subnet mask";
      return false;
    }
    if (!out.gateway.empty()) {
      if (!parse_ip(out.gateway, &gw) || (gw.addr & mask.addr) != (ip.addr & mask.addr)) {
        *error = "the gateway must be in the subnet of the IP address";
        return false;
      }
    }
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
  ESP_LOGCONFIG(TAG, "Network: %s%s%s", this->settings_.dhcp ? "DHCP" : "static ",
                this->settings_.dhcp ? (this->settings_.fallback ? ", fallback " : "") : "",
                (!this->settings_.dhcp || this->settings_.fallback) ? this->settings_.ip.c_str() : "");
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

void NetworkManager::apply_static_(esp_netif_obj *netif) {
  esp_netif_ip_info_t info{};
  parse_ip(this->settings_.ip, &info.ip);
  parse_ip(this->settings_.subnet, &info.netmask);
  parse_ip(this->settings_.gateway, &info.gw);
  esp_err_t err = esp_netif_dhcpc_stop(netif);
  if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED)
    ESP_LOGW(TAG, "Stopping DHCP failed: %s", esp_err_to_name(err));
  // posts the GOT_IP event, so the network components see the address
  err = esp_netif_set_ip_info(netif, &info);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Setting the address failed: %s", esp_err_to_name(err));
    return;
  }
  this->static_active_ = true;
  this->apply_dns_(netif);
}

void NetworkManager::apply_dns_(esp_netif_obj *netif) {
  esp_netif_dns_info_t dns{};
  dns.ip.type = ESP_IPADDR_TYPE_V4;
  if (parse_ip(this->settings_.dns1, &dns.ip.u_addr.ip4))
    esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns);
  if (parse_ip(this->settings_.dns2, &dns.ip.u_addr.ip4))
    esp_netif_set_dns_info(netif, ESP_NETIF_DNS_BACKUP, &dns);
}

void NetworkManager::start_dhcp_(esp_netif_obj *netif) {
  esp_netif_dhcp_status_t status;
  if (esp_netif_dhcpc_get_status(netif, &status) == ESP_OK && status != ESP_NETIF_DHCP_STARTED) {
    esp_err_t err = esp_netif_dhcpc_start(netif);
    if (err != ESP_OK)
      ESP_LOGW(TAG, "Starting DHCP failed: %s", esp_err_to_name(err));
  }
  this->static_active_ = false;
  this->fallback_active_ = false;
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

  const bool up = esp_netif_is_netif_up(netif);
  if (!up) {
    if (this->link_up_)
      ESP_LOGD(TAG, "Link down");
    this->link_up_ = false;
    this->static_active_ = false;
    this->fallback_active_ = false;
    return;
  }
  if (!this->link_up_) {
    this->link_up_ = true;
    this->link_since_ = now;
    // DHCP mode: the client may still be stopped from a static address before the reconnect
    if (this->settings_.dhcp)
      this->start_dhcp_(netif);
  }
  if (this->reapply_ && (int32_t) (now - this->reapply_at_) < 0)
    return;  // new settings: wait until the answer to the web request has left
  if (this->reapply_) {
    this->reapply_ = false;
    if (this->settings_.dhcp && this->static_active_) {
      ESP_LOGI(TAG, "Switching to DHCP");
      this->start_dhcp_(netif);
      this->link_since_ = now;  // the fallback waits again
    }
    this->static_active_ = false;  // static mode: set again below with the new values
  }

  esp_netif_ip_info_t info{};
  esp_netif_get_ip_info(netif, &info);
  if (!this->settings_.dhcp) {
    if (!this->static_active_) {
      ESP_LOGI(TAG, "Using the static address %s", this->settings_.ip.c_str());
      this->apply_static_(netif);
    }
    return;
  }
  if (info.ip.addr == 0) {
    if (this->settings_.fallback && !this->fallback_active_ &&
        now - this->link_since_ > this->settings_.fallback_timeout_s * 1000) {
      ESP_LOGW(TAG, "No answer from a DHCP server in %u s, using the fallback address %s",
               (unsigned) this->settings_.fallback_timeout_s, this->settings_.ip.c_str());
      this->apply_static_(netif);
      this->fallback_active_ = this->static_active_;
    }
    return;
  }
  if (this->settings_.dhcp_dns_override && !this->static_active_) {
    // DHCP (also a lease renewal) may set its own DNS servers again
    esp_netif_dns_info_t cur{}, want{};
    esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &cur);
    if (parse_ip(this->settings_.dns1, &want.ip.u_addr.ip4) && cur.ip.u_addr.ip4.addr != want.ip.u_addr.ip4.addr)
      this->apply_dns_(netif);
  }
}

void NetworkManager::status_json(JsonObject o) const {
  esp_netif_t *netif = this->netif_();
  esp_netif_ip_info_t info{};
  if (netif != nullptr)
    esp_netif_get_ip_info(netif, &info);
  o["ip"] = ip_to_string(info.ip.addr);
  o["source"] = info.ip.addr == 0 ? "none"
                : this->fallback_active_ ? "fallback"
                : this->static_active_   ? "static"
                                         : "dhcp";
}

void NetworkManager::to_json(JsonObject root) const {
  const NetworkSettings &s = this->settings_;
  JsonObject st = root["settings"].to<JsonObject>();
  st["mode"] = s.dhcp ? "dhcp" : "static";
  st["fallback"] = s.fallback;
  st["fallback_timeout"] = s.fallback_timeout_s;
  st["ip"] = s.ip;
  st["subnet"] = s.subnet;
  st["gateway"] = s.gateway;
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
