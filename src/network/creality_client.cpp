#include "creality_client.h"

#include <Arduino.h>
#include <Network.h>
#include <NetworkClient.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <mbedtls/base64.h>
#include <mbedtls/sha1.h>
#include <mutex>
#include <strings.h>

#include "printer_model.h"
#include "settings/runtime.h"
#include "wifi_manager.h"
#include "ws_stream.h"

namespace {
NetworkClient socket_client;
ws_stream::Reader reader;
creality::PrinterModel model;
creality_client::Status current, published;
std::mutex status_mutex;
bool received = false;

class Arena : public ArduinoJson::Allocator {
public:
    void reset() { used = 0; }
    void *allocate(size_t size) override
    {
        const auto start = (used + alignment - 1) & ~(alignment - 1);
        if (start + alignment > sizeof(bytes) || size > sizeof(bytes) - start - alignment) return nullptr;
        auto *block = bytes + start;
        std::memcpy(block, &size, sizeof(size));
        used = start + alignment + size;
        return block + alignment;
    }
    void deallocate(void *) override {}
    void *reallocate(void *ptr, size_t size) override
    {
        if (!ptr) return allocate(size);
        size_t old;
        std::memcpy(&old, static_cast<uint8_t *>(ptr) - alignment, sizeof(old));
        if (size <= old) return ptr;
        auto *next = allocate(size);
        if (next) std::memcpy(next, ptr, old);
        return next;
    }
private:
    static constexpr size_t alignment = alignof(std::max_align_t);
    alignas(alignment) uint8_t bytes[8192]{};
    size_t used = 0;
};

Arena arena;

uint64_t clock_ms() { return esp_timer_get_time() / 1000; }

void publish()
{
    current.max_frame = reader.largest_frame();
    const auto state = model.fresh(clock_ms()) ? model.derived : creality::State::offline;
    current.logical_state = state;
    snprintf(current.state, sizeof(current.state), "%s", creality::state_name(state));
    snprintf(current.sub, sizeof(current.sub), "%s", state == creality::State::offline ? "" : model.sub);
    if (state == creality::State::offline || state == creality::State::not_ready) {
        current.telemetry = {};
    } else {
        auto &data = current.telemetry;
        data.pending_heater = model.pending_heater;
        data.nozzle = model.nozzle;
        data.nozzle_target = model.nozzle_target;
        data.bed = model.bed;
        data.bed_target = model.bed_target;
        data.chamber = model.chamber_present ? model.chamber : std::nullopt;
        data.chamber_target = model.chamber_present ? model.chamber_target : std::nullopt;
        data.progress = model.progress;
        data.remaining = model.remaining;
        data.elapsed = model.elapsed;
        data.start_time = model.start_time;
        data.layer = model.layer;
        data.total_layer = model.total_layer;
        data.error_code = model.error_code;
        data.error_key = model.error_key;
        data.filament_out = model.filament_out();
        memcpy(data.filename, model.filename, sizeof(data.filename));
        memcpy(data.model, model.model, sizeof(data.model));
        memcpy(data.firmware, model.firmware, sizeof(data.firmware));
        memcpy(data.offered_version, model.offered_version, sizeof(data.offered_version));
    }
    std::lock_guard lock(status_mutex);
    published = current;
}

bool read_line(char (&line)[256], uint32_t started)
{
    size_t used = 0;
    while (used < sizeof(line) - 1 && millis() - started < 2500) {
        const int byte = socket_client.read();
        if (byte < 0) {
            if (!socket_client.connected()) return false;
            vTaskDelay(pdMS_TO_TICKS(10));
        } else if (byte == '\n') {
            if (!used || line[used - 1] != '\r') return false;
            line[used - 1] = '\0';
            return true;
        } else {
            line[used++] = static_cast<char>(byte);
        }
    }
    return false;
}

bool has_upgrade(std::string_view value)
{
    while (!value.empty()) {
        const auto comma = value.find(',');
        auto token = value.substr(0, comma);
        const auto first = token.find_first_not_of(" \t");
        if (first != token.npos) {
            token = token.substr(first, token.find_last_not_of(" \t") - first + 1);
            if (token.size() == 7 && strncasecmp(token.data(), "upgrade", 7) == 0) return true;
        }
        if (comma == value.npos) break;
        value.remove_prefix(comma + 1);
    }
    return false;
}

bool handshake(const char *host, uint16_t port)
{
    IPAddress address;
    if (!address.fromString(host) && !Network.hostByName(host, address)) {
        current.reason = "resolve_failed";
        return false;
    }
    const bool local = address.type() == IPv4 && (address[0] == 10
        || (address[0] == 172 && address[1] >= 16 && address[1] <= 31)
        || (address[0] == 192 && address[1] == 168) || (address[0] == 169 && address[1] == 254));
    if (!local) {
        current.reason = "non_local_address";
        return false;
    }
    current.reason = "connect_failed";
    if (!socket_client.connect(address, port, 2500)) return false;
    current.reason = "handshake_failed";
    socket_client.setNoDelay(true);
    uint8_t nonce[16], digest[20], key[25]{}, expected[29]{};
    esp_fill_random(nonce, sizeof(nonce));
    size_t written = 0;
    if (mbedtls_base64_encode(key, sizeof(key), &written, nonce, sizeof(nonce))) return false;
    char challenge[61];
    snprintf(challenge, sizeof(challenge), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    if (mbedtls_sha1(reinterpret_cast<const uint8_t *>(challenge), strlen(challenge), digest)
        || mbedtls_base64_encode(expected, sizeof(expected), &written, digest, sizeof(digest))) return false;
    char request[256];
    const int size = snprintf(request, sizeof(request), "GET / HTTP/1.1\r\nHost: %s:%u\r\nUpgrade: websocket\r\n"
                              "Connection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n",
                              host, static_cast<unsigned>(port), key);
    if (size <= 0 || size >= sizeof(request)
        || socket_client.write(reinterpret_cast<const uint8_t *>(request), size) != static_cast<size_t>(size)) return false;
    const auto started = millis();
    char line[256];
    if (!read_line(line, started) || strncmp(line, "HTTP/1.1 101 ", 13)) return false;
    bool accept = false, upgrade = false, connection = false;
    for (unsigned index = 0; index < 32 && read_line(line, started); ++index) {
        if (!line[0]) return accept && upgrade && connection;
        auto *value = strchr(line, ':');
        if (!value) return false;
        *value++ = '\0';
        while (*value == ' ' || *value == '\t') ++value;
        auto *end = value + strlen(value);
        while (end > value && (end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
        if (!strcasecmp(line, "Sec-WebSocket-Accept")) accept = !strcmp(value, reinterpret_cast<const char *>(expected));
        if (!strcasecmp(line, "Upgrade")) upgrade = !strcasecmp(value, "websocket");
        if (!strcasecmp(line, "Connection")) connection |= has_upgrade(value);
        if (*value && (!strcasecmp(line, "Sec-WebSocket-Extensions") || !strcasecmp(line, "Sec-WebSocket-Protocol"))) return false;
    }
    return false;
}

bool send_frame(uint8_t opcode, std::string_view payload)
{
    uint8_t mask[4], packet[131];
    esp_fill_random(mask, sizeof(mask));
    const auto size = ws_stream::encode(opcode, payload, mask, packet);
    return size && socket_client.write(packet, size) == size;
}

void record_skip(std::string_view payload)
{
    ++current.oversized;
    current.skipped_key[0] = '\0';
    const auto start = payload.find_first_not_of(" \t\r\n");
    if (start == payload.npos || payload[start] != '{') return;
    const auto quote = payload.find_first_not_of(" \t\r\n", start + 1);
    if (quote == payload.npos || payload[quote] != '"') return;
    size_t used = 0;
    for (size_t index = quote + 1; index < payload.size() && used + 1 < sizeof(current.skipped_key); ++index) {
        const char ch = payload[index];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) break;
        current.skipped_key[used++] = ch;
    }
    current.skipped_key[used] = '\0';
}

bool on_event(ws_stream::Event event)
{
    static const JsonDocument filter = [] {
        JsonDocument fields;
        for (const char *key : {"ModeCode", "state", "deviceState", "withSelfTest", "printProgress",
                 "printLeftTime", "printJobTime", "printStartTime", "printFileName", "nozzleTemp", "targetNozzleTemp",
                 "bedTemp0", "targetBedTemp0", "boxTemp", "maxBoxTemp", "targetBoxTemp", "connect", "layer", "TotalLayer",
                 "model", "hostname", "modelVersion", "modelFanPct", "curFeedratePct", "autoLevelResult", "materialDetector1"}) {
            fields[key] = true;
        }
        fields["err"]["errcode"] = true;
        fields["err"]["key"] = true;
        fields["linuxOtaInfo"]["version"] = true;
        return fields;
    }();
    received = true;
    if (event.opcode == 8) { send_frame(8, event.payload); return false; }
    if (event.opcode == 9) return send_frame(10, event.payload);
    if (event.opcode != 1) return true;
    ++current.messages;
    if (event.oversized) { record_skip(event.payload); return true; }
    if (event.payload == "ok") return true;
    arena.reset();
    JsonDocument doc(&arena);
    if (filter.overflowed() || deserializeJson(doc, event.payload.data(), event.payload.size(), DeserializationOption::Filter(filter))
        || !doc.is<JsonObjectConst>()) {
        ++current.json_errors;
        return true;
    }
    auto object = doc.as<JsonObjectConst>();
    if (!object["ModeCode"].isUnbound()) {
        return strcmp(object["ModeCode"] | "", "heart_beat") != 0 || send_frame(1, "ok");
    }
    model.merge(object, clock_ms());
    return true;
}

void disconnect()
{
    socket_client.stop();
    reader.reset();
    model.reset();
    current.linked = false;
    publish();
}
}

creality_client::Status creality_client::snapshot()
{
    std::lock_guard lock(status_mutex);
    return published;
}

void creality_client::run(void *)
{
    if (!settings::wait_ready()) { vTaskDelete(nullptr); return; }
    char host[sizeof(settings::Values::printer_host)]{};
    uint16_t port = 0;
    uint32_t due = millis(), backoff = 1000, last_rx = due;
    bool probe_sent = false, attempted = false;
    auto retry = [&] {
        const uint32_t spread = backoff / 5;
        const uint32_t delay = backoff - spread + esp_random() % (2 * spread + 1);
        due = millis() + delay;
        current.retry_at_ms = clock_ms() + delay;
        ++current.failures;
        backoff = std::min(backoff * 18 / 10, uint32_t{60000});
        disconnect();
    };
    uint8_t chunk[768];
    while (true) {
        const auto config = settings::snapshot();
        const auto now = millis();
        const bool online = network::display_wifi_status().sta_ip != 0;
        const bool changed = strcmp(host, config.values.printer_host) || port != config.values.printer_port;
        if (changed || !online) {
            if (current.linked || changed || *current.reason) {
                current.reason = "";
                current.failures = 0;
                current.retry_at_ms = 0;
                disconnect();
            }
            memcpy(host, config.values.printer_host, sizeof(host));
            port = config.values.printer_port;
            backoff = 1000;
            due = now;
            attempted = false;
        }
        if (*host && online) {
            if (!current.linked && static_cast<int32_t>(now - due) >= 0) {
                if (attempted) ++current.reconnects;
                attempted = true;
                current.retry_at_ms = 0;
                publish();
                if (handshake(host, port)) {
                    current.linked = true;
                    current.reason = "";
                    last_rx = millis();
                    probe_sent = false;
                    publish();
                } else retry();
            } else if (current.linked) {
                received = false;
                bool valid = true;
                for (size_t total = 0; valid && total < 8192;) {
                    const int size = socket_client.read(chunk, sizeof(chunk));
                    if (size <= 0) break;
                    total += size;
                    valid = reader.feed(chunk, size, on_event);
                }
                if (!valid) { retry(); continue; }
                if (received) {
                    last_rx = now;
                    probe_sent = false;
                    backoff = 1000;
                    current.failures = 0;
                }
                const auto silence = now - last_rx;
                if (!socket_client.connected() || silence >= 30000) retry();
                else if (silence >= 10000 && !probe_sent) {
                    probe_sent = true;
                    if (!send_frame(1, R"({"method":"get","params":{"ReqPrinterPara":1}})")) retry();
                }
                publish();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}