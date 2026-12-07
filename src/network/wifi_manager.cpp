#include "wifi_manager.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <lwip/sockets.h>
#include <net/if.h>
#include <unistd.h>
#include <atomic>
#include <mutex>

#include "captive_dns.h"
#include "portal.h"
#include "settings/config.h"
#include "wifi_policy.h"

namespace {
constexpr char tag[] = "wifi";
const IPAddress setup_ip(192, 168, 4, 1);
const IPAddress setup_mask(255, 255, 255, 0);
network::WifiPolicy policy;
settings::Config active;
bool initialized = false;
bool ap_active = false;
bool mdns_active = false;
bool sta_online = false;
bool clock_valid = false;
std::atomic<bool> setup_requested{false};
bool manual_setup = false;
int dns_socket = -1;
uint64_t ap_retry_at = 0;
uint64_t mdns_retry_at = 0;
uint64_t state_changed_at = 0;
std::mutex display_mutex;
network::DisplayWifiStatus display_status;

uint64_t now_ms()
{
    return esp_timer_get_time() / 1000;
}

const char *mode_name()
{
    using network::WifiState;
    switch (policy.current()) {
    case WifiState::ap_setup: return "AP_SETUP";
    case WifiState::sta_connecting: return "STA_CONNECTING";
    case WifiState::sta_connected: return "STA_CONNECTED";
    case WifiState::sta_reconnecting: return "STA_RECONNECTING";
    case WifiState::ap_fallback: return "AP_FALLBACK";
    }
    return "UNKNOWN";
}

void log_state()
{
    ESP_LOGI(tag, "state=%s", mode_name());
}

void stop_ap()
{
    if (dns_socket >= 0) close(dns_socket);
    dns_socket = -1;
    if (ap_active) WiFi.softAPdisconnect(true);
    ap_active = false;
    ap_retry_at = 0;
}

void stop_mdns()
{
    if (mdns_active) MDNS.end();
    mdns_active = false;
    mdns_retry_at = 0;
}

void start_dns()
{
    auto *netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    struct ifreq iface{};
    if (!netif || esp_netif_get_netif_impl_name(netif, iface.ifr_name) != ESP_OK) return;
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(53);
    local.sin_addr.s_addr = static_cast<uint32_t>(setup_ip);
    if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, &iface, sizeof(iface)) != 0
        || bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof(local)) != 0) {
        close(fd);
        return;
    }
    dns_socket = fd;
    ESP_LOGI(tag, "Setup AP captive DNS ready at 192.168.4.1");
}

void poll_dns()
{
    uint8_t packet[network::dns_packet_capacity + 1];
    for (unsigned processed = 0; processed < 4; ++processed) {
        sockaddr_in remote{};
        socklen_t address_length = sizeof(remote);
        const int length = recvfrom(dns_socket, packet, sizeof(packet), MSG_DONTWAIT,
                                    reinterpret_cast<sockaddr *>(&remote), &address_length);
        if (length <= 0) break;
        const size_t reply = network::captive_dns_reply(packet, length);
        if (reply > 0) {
            sendto(dns_socket, packet, reply, MSG_DONTWAIT,
                   reinterpret_cast<sockaddr *>(&remote), address_length);
        }
    }
}

void poll_ap(uint64_t now)
{
    if (!manual_setup && !policy.wants_ap()) {
        if (ap_active) stop_ap();
        return;
    }
    if (dns_socket < 0 && now >= ap_retry_at) {
        ap_retry_at = now + 5000;
        if (!ap_active) {
            ap_active = WiFi.softAP(active.ap_ssid, active.ap_pass[0] ? active.ap_pass : nullptr)
                && WiFi.softAPConfig(setup_ip, setup_ip, setup_mask, IPAddress(), setup_ip);
            if (!ap_active) WiFi.softAPdisconnect(true);
        }
        if (ap_active) start_dns();
        if (dns_socket < 0) ESP_LOGW(tag, "Setup AP or captive DNS start failed; retrying");
    }
    if (dns_socket >= 0) poll_dns();
}
}

const char *network::wifi_mode()
{
    return mode_name();
}

network::DisplayWifiStatus network::display_wifi_status()
{
    std::lock_guard lock(display_mutex);
    return display_status;
}

void network::configure_wifi(const settings::Config &config)
{
    const bool station_changed = !initialized || strcmp(config.wifi_ssid, active.wifi_ssid) != 0
        || strcmp(config.wifi_pass, active.wifi_pass) != 0 || strcmp(config.hostname, active.hostname) != 0;
    const bool ap_changed = strcmp(config.ap_ssid, active.ap_ssid) != 0 || strcmp(config.ap_pass, active.ap_pass) != 0;
    const bool timezone_changed = strcmp(config.tz, active.tz) != 0;
    active = config;

    if (station_changed) {
        stop_mdns();
        stop_ap();
        sta_online = false;
        WiFi.persistent(false);
        if (initialized) WiFi.mode(WIFI_OFF);
        initialized = true;
        WiFi.setHostname(active.hostname);
        const bool configured = active.wifi_ssid[0] != '\0';
        state_changed_at = now_ms();
        policy.reset(configured, state_changed_at);
        if (configured) {
            WiFi.setAutoReconnect(true);
            WiFi.begin(active.wifi_ssid, active.wifi_pass);
        }
        log_state();
    } else {
        if (ap_changed) stop_ap();
        if (timezone_changed && sta_online) configTzTime(active.tz, "pool.ntp.org", "time.google.com");
    }
}

void network::poll_wifi()
{
    const uint64_t now = now_ms();
    if (setup_requested.exchange(false)) {
        manual_setup = !manual_setup;
        state_changed_at = now;
    }
    const bool online = WiFi.status() == WL_CONNECTED;
    if (online != sta_online) {
        sta_online = online;
        if (online) configTzTime(active.tz, "pool.ntp.org", "time.google.com");
        else stop_mdns();
    }
    if (online && !mdns_active && now >= mdns_retry_at) {
        mdns_retry_at = now + 5000;
        mdns_active = MDNS.begin(active.hostname);
        if (!mdns_active) ESP_LOGW(tag, "mDNS start failed; retrying");
        else if (portal::running()) MDNS.addService("http", "tcp", 80);
    }
    const bool valid = time(nullptr) > 1735689600;
    if (valid != clock_valid) {
        clock_valid = valid;
        ESP_LOGI(tag, "clock_valid=%u", static_cast<unsigned>(valid));
    }
    const auto previous = policy.current();
    // Retrying scans other channels and drops phones on the setup AP, so wait until none are connected.
    if (policy.update(online, now) && WiFi.softAPgetStationNum() == 0) WiFi.reconnect();
    if (previous != policy.current()) {
        state_changed_at = now;
        // In fallback, only the 30-second policy retries run; Arduino's auto-reconnect would rescan continuously.
        WiFi.setAutoReconnect(policy.current() != WifiState::ap_fallback);
        log_state();
    }
    poll_ap(now);
    DisplayWifiStatus next;
    next.state = policy.current();
    next.changed_at_ms = state_changed_at;
    next.sta_ip = online ? static_cast<uint32_t>(WiFi.localIP()) : 0;
    next.ap_active = ap_active;
    next.manual_setup = manual_setup;
    next.mdns_active = mdns_active;
    if (ap_active) {
        memcpy(next.ap_ssid, active.ap_ssid, sizeof(next.ap_ssid));
        memcpy(next.ap_password, active.ap_pass, sizeof(next.ap_password));
    }
    memcpy(next.wifi_ssid, active.wifi_ssid, sizeof(next.wifi_ssid));
    memcpy(next.hostname, active.hostname, sizeof(next.hostname));
    std::lock_guard lock(display_mutex);
    display_status = next;
}

void network::request_setup()
{
    setup_requested.store(true);
}