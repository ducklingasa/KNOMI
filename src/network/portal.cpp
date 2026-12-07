#include "portal.h"
#include "reset_reason.h"
#include "creality_client.h"

#include <ArduinoJson.h>
#include <Network.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <lwip/sockets.h>
#include <memory>
#include <mutex>
#include <new>
#include <string_view>

#include "app_config.h"
#include "settings/runtime.h"
#include "wifi_manager.h"

extern const char portal_start[] asm("_binary_knomi_portal_gz_start");
extern const char portal_end[] asm("_binary_knomi_portal_gz_end");

namespace {
constexpr char tag[] = "portal";
constexpr char ap_address[] = "192.168.4.1";
constexpr char ap_url[] = "http://192.168.4.1/";
constexpr unsigned scan_limit = 16;
struct ScanEntry { char ssid[33]; int32_t rssi; bool secure; };
enum class ScanState { idle, pending, ready, failed };
struct WifiStatus {
    const char *mode = "AP_SETUP";
    uint32_t sta_ip = 0;
    uint32_t ap_ip = 0;
    int32_t rssi = 0;
};
struct Completion { uint32_t id; settings::CommitResult result; };
std::mutex mutex;
httpd_handle_t server = nullptr;
QueueHandle_t completion_queue = nullptr;
uint32_t request_id = 0;
int64_t restart_at = 0;
WifiStatus wifi_status;
ScanState scan_state = ScanState::idle;
ScanEntry scan_entries[scan_limit];
unsigned scan_count = 0;
int64_t scan_expires = 0;
int64_t scan_started = 0;
int64_t status_at = 0;

std::string_view header(httpd_req_t *request, const char *name, char *buffer, size_t size)
{
    const size_t length = httpd_req_get_hdr_value_len(request, name);
    if (!length) return {};
    if (length >= size || httpd_req_get_hdr_value_str(request, name, buffer, size) != ESP_OK) return "!";
    return {buffer, length};
}

uint32_t local_address(httpd_req_t *request)
{
    sockaddr_storage local{};
    socklen_t size = sizeof(local);
    if (getsockname(httpd_req_to_sockfd(request), reinterpret_cast<sockaddr *>(&local), &size) != 0) return 0;
    if (local.ss_family == AF_INET && size >= sizeof(sockaddr_in)) {
        return reinterpret_cast<const sockaddr_in &>(local).sin_addr.s_addr;
    }
#if CONFIG_LWIP_IPV6
    if (local.ss_family == AF_INET6 && size >= sizeof(sockaddr_in6)) {
        const auto &address = reinterpret_cast<const sockaddr_in6 &>(local).sin6_addr;
        if (IN6_IS_ADDR_V4MAPPED(&address)) {
            uint32_t ipv4;
            memcpy(&ipv4, address.s6_addr + 12, sizeof(ipv4));
            return ipv4;
        }
    }
#endif
    return 0;
}

bool from_ap(httpd_req_t *request)
{
    std::lock_guard lock(mutex);
    return wifi_status.ap_ip && local_address(request) == wifi_status.ap_ip;
}

bool allowed_host(httpd_req_t *request, std::string_view host, const settings::Snapshot &config)
{
    const auto port = host.find(':');
    if (port != std::string_view::npos) {
        if (host.substr(port) != ":80") return false;
        host = host.substr(0, port);
    }
    const in_addr ip{local_address(request)};
    char address[INET_ADDRSTRLEN];
    if (!ip.s_addr || !inet_ntop(AF_INET, &ip, address, sizeof(address))) return false;
    if (host == address) return true;
    char mdns[sizeof(config.values.hostname) + sizeof(".local")];
    snprintf(mdns, sizeof(mdns), "%s.local", config.values.hostname);
    return host.size() == strlen(mdns) && strncasecmp(mdns, host.data(), host.size()) == 0;
}

void response_headers(httpd_req_t *request, const char *type)
{
    httpd_resp_set_type(request, type);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
}

esp_err_t send_json(httpd_req_t *request, const char *status, const JsonDocument &json)
{
    const size_t length = measureJson(json);
    if (json.overflowed() || length > 4096) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Response too large");
    }
    std::unique_ptr<char[]> body(new (std::nothrow) char[length + 1]);
    if (!body) return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Allocation failed");
    serializeJson(json, body.get(), length + 1);
    response_headers(request, "application/json");
    httpd_resp_set_status(request, status);
    return httpd_resp_send(request, body.get(), length);
}

esp_err_t error(httpd_req_t *request, const char *status, const char *reason, const char *field = "")
{
    JsonDocument json;
    json["error"] = reason;
    if (*field) json["field"] = field;
    return send_json(request, status, json);
}

esp_err_t redirect(httpd_req_t *request)
{
    response_headers(request, "text/plain");
    httpd_resp_set_status(request, "302 Found");
    httpd_resp_set_hdr(request, "Location", ap_url);
    return httpd_resp_sendstr(request, "KNOMI Setup");
}

void public_config(JsonDocument &json, const settings::Snapshot &config)
{
    const auto &value = config.values;
    json["revision"] = config.revision;
    json["wifi_ssid"] = value.wifi_ssid;
    json["hostname"] = value.hostname;
    json["ap_ssid"] = value.ap_ssid;
    json["printer_host"] = value.printer_host;
    json["printer_port"] = value.printer_port;
    json["rotation"] = value.rotation;
    json["page_secs"] = value.page_secs;
    json["result_min"] = value.result_min;
    json["tz"] = value.tz;
    json["wifi_pass_set"] = config.wifi_password_set;
    json["ap_pass_set"] = config.ap_password_set;
}

esp_err_t send_status(httpd_req_t *request, const settings::Snapshot &config)
{
    WifiStatus current;
    {
        std::lock_guard lock(mutex);
        current = wifi_status;
    }
    const bool ap = current.ap_ip && local_address(request) == current.ap_ip;
    const in_addr ip{ap ? current.ap_ip : current.sta_ip};
    char address[INET_ADDRSTRLEN]{};
    if (ip.s_addr) inet_ntop(AF_INET, &ip, address, sizeof(address));
    JsonDocument json;
    json["fw"] = KNOMI_FW_VERSION;
    json["uptime"] = esp_timer_get_time() / 1000000;
    const auto reset_reason = esp_reset_reason();
    json["reset_reason"] = knomi::reset_reason_name(reset_reason);
    json["reset_reason_code"] = static_cast<int>(reset_reason);
    constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    json["heap"]["free"] = heap_caps_get_free_size(caps);
    json["heap"]["min"] = heap_caps_get_minimum_free_size(caps);
    json["heap"]["largest"] = heap_caps_get_largest_free_block(caps);
    for (const char *task : {"knomi_net", "knomi_ui", "knomi_printer"}) {
        const auto handle = xTaskGetHandle(task);
        if (handle) json["stack_free"][task] = uxTaskGetStackHighWaterMark(handle);
    }
    json["wifi"]["mode"] = current.mode;
    json["wifi"]["ip"] = address;
    json["wifi"]["ssid"] = ap ? config.values.ap_ssid : config.values.wifi_ssid;
    if (!ap && current.sta_ip) json["wifi"]["rssi"] = current.rssi;
    else json["wifi"]["rssi"] = nullptr;
    const auto printer = creality_client::snapshot();
    json["printer"]["link"] = printer.linked;
    json["printer"]["state"] = printer.state;
    json["printer"]["sub"] = printer.sub;
    json["printer"]["reason"] = printer.reason;
    json["printer"]["messages"] = printer.messages;
    json["printer"]["oversized"] = printer.oversized;
    json["printer"]["reconnects"] = printer.reconnects;
    json["printer"]["json_errors"] = printer.json_errors;
    json["printer"]["max_frame"] = printer.max_frame;
    json["printer"]["skipped_key"] = printer.skipped_key;
    json["printer"]["host"] = config.values.printer_host;
    json["printer"]["port"] = config.values.printer_port;
    return send_json(request, "200 OK", json);
}

esp_err_t send_scan(httpd_req_t *request)
{
    ScanEntry entries[scan_limit];
    unsigned count = 0;
    ScanState state;
    {
        std::lock_guard lock(mutex);
        if (scan_state == ScanState::idle || (scan_state != ScanState::pending && esp_timer_get_time() >= scan_expires)) {
            scan_state = ScanState::pending;
        }
        state = scan_state;
        if (state == ScanState::ready) {
            count = scan_count;
            memcpy(entries, scan_entries, count * sizeof(ScanEntry));
        }
    }
    if (state == ScanState::failed) return error(request, "503 Service Unavailable", "Scan failed");
    JsonDocument json;
    JsonArray array = json.to<JsonArray>();
    for (unsigned index = 0; index < count; ++index) {
        auto item = array.add<JsonObject>();
        item["ssid"] = entries[index].ssid;
        item["rssi"] = entries[index].rssi;
        item["secure"] = entries[index].secure;
    }
    return send_json(request, state == ScanState::pending ? "202 Accepted" : "200 OK", json);
}

void acknowledge(uint32_t id, settings::CommitResult result)
{
    const Completion completion{id, result};
    xQueueOverwrite(completion_queue, &completion);
}

esp_err_t persist(httpd_req_t *request, const settings::Change &change)
{
    const uint32_t id = ++request_id;
    const auto submitted = settings::submit(change, acknowledge, id);
    switch (submitted.status) {
    case settings::SubmitStatus::conflict: return error(request, "409 Conflict", "Reload settings and try again");
    case settings::SubmitStatus::invalid: return error(request, "400 Bad Request", "Invalid setting", submitted.field);
    case settings::SubmitStatus::busy:
    case settings::SubmitStatus::not_ready: return error(request, "503 Service Unavailable", "Settings unavailable");
    case settings::SubmitStatus::queued: break;
    }
    const int64_t deadline = esp_timer_get_time() + 2000000;
    do {
        Completion completion;
        if (xQueueReceive(completion_queue, &completion, pdMS_TO_TICKS(50)) != pdPASS || completion.id != id) continue;
        switch (completion.result.status) {
        case settings::CommitStatus::conflict: return error(request, "409 Conflict", "Reload settings and try again");
        case settings::CommitStatus::invalid: return error(request, "400 Bad Request", "Invalid setting", completion.result.field);
        case settings::CommitStatus::storage_error: return error(request, "500 Internal Server Error", "Settings could not be saved");
        case settings::CommitStatus::saved:
            {
                JsonDocument json;
                json["ok"] = true;
                json["restart"] = change.factory_reset;
                json["revision"] = change.expected_revision + 1;
                const esp_err_t sent = send_json(request, "200 OK", json);
                if (change.factory_reset) {
                    std::lock_guard lock(mutex);
                    restart_at = esp_timer_get_time() + 500000;
                }
                return sent;
            }
        }
    } while (esp_timer_get_time() < deadline);
    return error(request, "503 Service Unavailable", "Save not confirmed; reload settings");
}

esp_err_t post(httpd_req_t *request, std::string_view path, std::string_view host, const settings::Snapshot &config)
{
    char origin_buffer[80], fetch_buffer[20], type_buffer[80];
    const auto origin = header(request, "Origin", origin_buffer, sizeof(origin_buffer));
    const auto site = header(request, "Sec-Fetch-Site", fetch_buffer, sizeof(fetch_buffer));
    const auto type = header(request, "Content-Type", type_buffer, sizeof(type_buffer));
    if ((!origin.empty() && (!origin.starts_with("http://") || origin.substr(7) != host)) || site == "cross-site") {
        error(request, "403 Forbidden", "Same-origin request required");
        return ESP_FAIL;
    }
    if (type.substr(0, type.find(';')) != "application/json") {
        error(request, "415 Unsupported Media Type", "Expected application/json");
        return ESP_FAIL;
    }
    char body[settings::encoded_capacity];
    if (!request->content_len || request->content_len >= sizeof(body)) {
        error(request, request->content_len ? "413 Payload Too Large" : "400 Bad Request", "Invalid body size");
        return ESP_FAIL;
    }
    size_t read = 0;
    const int64_t deadline = esp_timer_get_time() + 2000000;
    while (read < request->content_len && esp_timer_get_time() < deadline) {
        const int length = httpd_req_recv(request, body + read, request->content_len - read);
        if (length <= 0) break;
        read += length;
    }
    if (read != request->content_len) {
        memset(body, 0, sizeof(body));
        error(request, "400 Bad Request", "Incomplete request");
        return ESP_FAIL;
    }
    if (path == "/api/config") {
        settings::Change change;
        const auto result = settings::decode_change({body, read}, config, change);
        memset(body, 0, sizeof(body));
        if (!result) return error(request, "400 Bad Request", "Invalid setting or JSON", result.field);
        const auto sent = persist(request, change);
        memset(change.values.wifi_pass, 0, sizeof(change.values.wifi_pass));
        memset(change.values.ap_pass, 0, sizeof(change.values.ap_pass));
        return sent;
    }
    JsonDocument json;
    const auto invalid = deserializeJson(json, body, read, DeserializationOption::NestingLimit(2));
    memset(body, 0, sizeof(body));
    if (invalid || !json.is<JsonObject>()) return error(request, "400 Bad Request", "Invalid JSON object");
    if (path == "/api/factory-reset") {
        if (json.size() != 2 || !json["confirm"].is<bool>() || !json["confirm"].as<bool>() || !json["revision"].is<uint32_t>()) {
            return error(request, "400 Bad Request", "Explicit reset confirmation and revision required");
        }
        settings::Change change;
        change.expected_revision = json["revision"].as<uint32_t>();
        change.factory_reset = true;
        return persist(request, change);
    }
    if (json.size() != 0) return error(request, "400 Bad Request", "Expected an empty JSON object");
    json["ok"] = true;
    json["restart"] = true;
    const esp_err_t sent = send_json(request, "200 OK", json);
    std::lock_guard lock(mutex);
    restart_at = esp_timer_get_time() + 500000;
    return sent;
}

esp_err_t route(httpd_req_t *request)
{
    auto path = std::string_view(request->uri);
    path = path.substr(0, path.find('?'));
    const bool ap = from_ap(request);
    char host_buffer[48];
    const auto host = header(request, "Host", host_buffer, sizeof(host_buffer));
    const auto config = settings::snapshot();
    if (!allowed_host(request, host, config)) {
        if (ap && request->method == HTTP_GET) return redirect(request);
        error(request, "403 Forbidden", "Invalid Host");
        return request->method == HTTP_POST ? ESP_FAIL : ESP_OK;
    }
    if (request->method == HTTP_POST) {
        if (path == "/api/config" || path == "/api/restart" || path == "/api/factory-reset") return post(request, path, host, config);
        error(request, "404 Not Found", "Unknown route");
        return ESP_FAIL;
    }
    if (path == "/") {
        response_headers(request, "text/html; charset=utf-8");
        httpd_resp_set_hdr(request, "Content-Encoding", "gzip");
        httpd_resp_set_hdr(request, "Content-Security-Policy", "default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'");
        return httpd_resp_send(request, portal_start, portal_end - portal_start);
    }
    if (path == "/api/status") return send_status(request, config);
    if (path == "/api/scan") return send_scan(request);
    if (path == "/api/config") {
        JsonDocument json;
        public_config(json, config);
        return send_json(request, "200 OK", json);
    }
    if (ap && (path == "/generate_204" || path == "/hotspot-detect.html" || path == "/connecttest.txt" || path == "/ncsi.txt")) {
        return redirect(request);
    }
    return error(request, "404 Not Found", "Unknown route");
}

void poll_scan(int64_t now)
{
    {
        std::lock_guard lock(mutex);
        if (scan_state != ScanState::pending) return;
    }
    if (!scan_started) {
        WiFi.scanNetworks(true);
        scan_started = now;
    }
    const int count = WiFi.scanComplete();
    if (count == WIFI_SCAN_RUNNING && now - scan_started < 12000000) return;
    if (count == WIFI_SCAN_RUNNING) esp_wifi_scan_stop();
    ScanEntry entries[scan_limit];
    unsigned found = 0;
    for (int index = 0; index < count && found < scan_limit; ++index) {
        const String ssid = WiFi.SSID(index);
        if (ssid.isEmpty()) continue;
        ssid.toCharArray(entries[found].ssid, sizeof(entries[found].ssid));
        entries[found].rssi = WiFi.RSSI(index);
        entries[found].secure = WiFi.encryptionType(index) != WIFI_AUTH_OPEN;
        ++found;
    }
    WiFi.scanDelete();
    if (strcmp(network::wifi_mode(), "AP_SETUP") == 0) WiFi.enableSTA(false);
    scan_started = 0;
    std::lock_guard lock(mutex);
    memcpy(scan_entries, entries, found * sizeof(ScanEntry));
    scan_count = found;
    scan_state = count < 0 ? ScanState::failed : ScanState::ready;
    scan_expires = now + (count < 0 ? 3000000 : 30000000);
}
}

void portal::start()
{
    if (!Network.begin()) {
        ESP_LOGE(tag, "Network initialization failed; settings HTTP server unavailable");
        return;
    }
    completion_queue = xQueueCreate(1, sizeof(Completion));
    if (!completion_queue) return;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.stack_size = 8192;
    config.max_open_sockets = 4;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 2;
    config.send_wait_timeout = 2;
    config.core_id = 0;
    if (httpd_start(&server, &config) == ESP_OK) {
        const httpd_uri_t get{"/*", HTTP_GET, route, nullptr};
        const httpd_uri_t post_any{"/*", HTTP_POST, route, nullptr};
        if (httpd_register_uri_handler(server, &get) == ESP_OK && httpd_register_uri_handler(server, &post_any) == ESP_OK) {
            ESP_LOGI(tag, "Settings HTTP server ready on port 80");
            return;
        }
        httpd_stop(server);
        server = nullptr;
    }
    vQueueDelete(completion_queue);
    completion_queue = nullptr;
    ESP_LOGE(tag, "Settings HTTP server start failed");
}

bool portal::running()
{
    return server != nullptr;
}

void portal::poll()
{
    if (!server) return;
    const int64_t now = esp_timer_get_time();
    bool restart = false;
    {
        std::lock_guard lock(mutex);
        restart = restart_at && now >= restart_at;
    }
    if (restart) esp_restart();
    if (now >= status_at) {
        status_at = now + 250000;
        const bool online = WiFi.status() == WL_CONNECTED;
        const WifiStatus next{network::wifi_mode(), online ? static_cast<uint32_t>(WiFi.localIP()) : 0,
                              (WiFi.getMode() & WIFI_AP) ? static_cast<uint32_t>(WiFi.softAPIP()) : 0,
                              online ? WiFi.RSSI() : 0};
        std::lock_guard lock(mutex);
        wifi_status = next;
    }
    poll_scan(now);
}