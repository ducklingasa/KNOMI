#include "store.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>

namespace {
bool alpha(char value)
{
    return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
}

bool digit(char value)
{
    return value >= '0' && value <= '9';
}

bool dns_label(std::string_view value)
{
    if (value.empty() || value.size() > 63 || value.front() == '-' || value.back() == '-') return false;
    for (char character : value) {
        if (!alpha(character) && !digit(character) && character != '-') return false;
    }
    return true;
}

bool printer_host(std::string_view value)
{
    if (value.empty()) return true;
    bool numeric = true;
    for (char character : value) {
        if (!digit(character) && character != '.') numeric = false;
    }
    unsigned labels = 0;
    while (!value.empty()) {
        size_t end = value.find('.');
        std::string_view label = value.substr(0, end);
        if (!dns_label(label)) return false;
        if (numeric) {
            unsigned number = 0;
            for (char character : label) number = number * 10 + character - '0';
            if (label.size() > 3 || number > 255) return false;
        }
        ++labels;
        if (end == std::string_view::npos) break;
        value.remove_prefix(end + 1);
        if (value.empty()) return false;
    }
    return !numeric || labels == 4;
}

bool passphrase(std::string_view value, bool raw_key)
{
    if (value.empty()) return true;
    if (value.size() == 64 && raw_key) {
        for (char character : value) {
            if (!digit(character) && !(character >= 'A' && character <= 'F')
                && !(character >= 'a' && character <= 'f')) return false;
        }
        return true;
    }
    if (value.size() < 8 || value.size() > 63) return false;
    for (unsigned char character : value) {
        if (character < 0x20 || character > 0x7E) return false;
    }
    return true;
}

class TimezoneParser {
public:
    explicit TimezoneParser(std::string_view input) : remaining(input) {}

    bool valid()
    {
        if (!name() || !time(24, true)) return false;
        if (remaining.empty()) return true;
        if (!name()) return false;
        if (!remaining.empty() && remaining.front() != ',' && !time(24, true)) return false;
        if (remaining.empty()) return true;
        return take(',') && rule() && take(',') && rule() && remaining.empty();
    }

private:
    std::string_view remaining;

    bool take(char character)
    {
        if (remaining.empty() || remaining.front() != character) return false;
        remaining.remove_prefix(1);
        return true;
    }

    bool number(unsigned minimum, unsigned maximum)
    {
        unsigned value = 0;
        size_t count = 0;
        while (!remaining.empty() && digit(remaining.front())) {
            if (++count > 3) return false;
            value = value * 10 + remaining.front() - '0';
            remaining.remove_prefix(1);
        }
        return count != 0 && value >= minimum && value <= maximum;
    }

    bool name()
    {
        bool quoted = take('<');
        size_t count = 0;
        while (!remaining.empty()) {
            char character = remaining.front();
            if (!alpha(character) && !(quoted && (digit(character) || character == '+' || character == '-'))) break;
            remaining.remove_prefix(1);
            ++count;
        }
        return count >= 3 && (!quoted || take('>'));
    }

    bool time(unsigned maximum, bool signed_time)
    {
        if (signed_time && !remaining.empty() && (remaining.front() == '+' || remaining.front() == '-')) {
            remaining.remove_prefix(1);
        }
        if (!number(0, maximum)) return false;
        if (take(':')) {
            if (!number(0, 59)) return false;
            if (take(':') && !number(0, 59)) return false;
        }
        return true;
    }

    bool rule()
    {
        if (take('M')) {
            if (!number(1, 12) || !take('.') || !number(1, 5) || !take('.') || !number(0, 6)) return false;
        } else if (take('J')) {
            if (!number(1, 365)) return false;
        } else if (!number(0, 365)) {
            return false;
        }
        return !take('/') || time(24, false);
    }
};

template<size_t Capacity>
bool string_field(JsonObjectConst object, const char *key, char (&output)[Capacity])
{
    if (!object[key].is<const char *>()) return false;
    JsonString value = object[key].as<JsonString>();
    if (value.c_str() == nullptr || value.size() >= Capacity
        || memchr(value.c_str(), '\0', value.size()) != nullptr) return false;
    memcpy(output, value.c_str(), value.size());
    output[value.size()] = '\0';
    return true;
}

struct Reader {
    std::string_view remaining;
    int read()
    {
        if (remaining.empty()) return -1;
        unsigned char result = remaining.front();
        remaining.remove_prefix(1);
        return result;
    }
    size_t readBytes(char *buffer, size_t length)
    {
        size_t count = length < remaining.size() ? length : remaining.size();
        memcpy(buffer, remaining.data(), count);
        remaining.remove_prefix(count);
        return count;
    }
};
}

settings::Config settings::defaults(uint16_t device_suffix)
{
    Config result;
    snprintf(result.hostname, sizeof(result.hostname), "knomi-%04X", static_cast<unsigned>(device_suffix));
    snprintf(result.ap_ssid, sizeof(result.ap_ssid), "KNOMI-%04X", static_cast<unsigned>(device_suffix));
    return result;
}

settings::Result settings::validate(const Config &config)
{
    const struct { const char *key; const char *value; size_t capacity; } strings[] = {
        {"wifi_ssid", config.wifi_ssid, sizeof(config.wifi_ssid)},
        {"wifi_pass", config.wifi_pass, sizeof(config.wifi_pass)},
        {"hostname", config.hostname, sizeof(config.hostname)},
        {"printer_host", config.printer_host, sizeof(config.printer_host)},
        {"ap_ssid", config.ap_ssid, sizeof(config.ap_ssid)},
        {"ap_pass", config.ap_pass, sizeof(config.ap_pass)},
        {"tz", config.tz, sizeof(config.tz)},
    };
    for (const auto &field : strings) {
        const char *end = static_cast<const char *>(memchr(field.value, '\0', field.capacity));
        if (end == nullptr) return {Code::invalid_field, field.key};
        for (const char *position = field.value; position != end; ++position) {
            if (static_cast<unsigned char>(*position) < 0x20 || *position == 0x7F) {
                return {Code::invalid_field, field.key};
            }
        }
    }
    if (!dns_label(config.hostname)) return {Code::invalid_field, "hostname"};
    if (!printer_host(config.printer_host)) return {Code::invalid_field, "printer_host"};
    if (!passphrase(config.wifi_pass, true)) return {Code::invalid_field, "wifi_pass"};
    if (!passphrase(config.ap_pass, false)) return {Code::invalid_field, "ap_pass"};
    if (config.ap_ssid[0] == '\0') return {Code::invalid_field, "ap_ssid"};
    if (config.printer_port == 0) return {Code::invalid_field, "printer_port"};
    if (config.rotation > 3) return {Code::invalid_field, "rotation"};
    if (config.page_secs < 3 || config.page_secs > 60) return {Code::invalid_field, "page_secs"};
    if (config.result_min > 1440) return {Code::invalid_field, "result_min"};
    if (!TimezoneParser(config.tz).valid()) return {Code::invalid_field, "tz"};
    return {};
}

settings::Result settings::encode(const Config &config, char *output, size_t capacity)
{
    Result result = validate(config);
    if (!result) return result;
    JsonDocument document;
    document["schema"] = schema_version;
    document["wifi_ssid"] = config.wifi_ssid;
    document["wifi_pass"] = config.wifi_pass;
    document["hostname"] = config.hostname;
    document["printer_host"] = config.printer_host;
    document["printer_port"] = config.printer_port;
    document["ap_ssid"] = config.ap_ssid;
    document["ap_pass"] = config.ap_pass;
    document["rotation"] = config.rotation;
    document["page_secs"] = config.page_secs;
    document["result_min"] = config.result_min;
    document["tz"] = config.tz;
    if (document.overflowed()) return {Code::invalid_json, ""};
    if (output == nullptr || measureJson(document) >= capacity) return {Code::buffer_too_small, ""};
    serializeJson(document, output, capacity);
    return {};
}

settings::Result settings::decode(std::string_view input, Config &output)
{
    if (input.empty() || input.size() >= encoded_capacity) return {Code::invalid_json, ""};
    Reader reader{input};
    JsonDocument document;
    if (deserializeJson(document, reader, DeserializationOption::NestingLimit(2))) return {Code::invalid_json, ""};
    for (char character : reader.remaining) {
        if (character != ' ' && character != '\n' && character != '\r' && character != '\t') {
            return {Code::invalid_json, ""};
        }
    }
    if (!document.is<JsonObject>()) return {Code::invalid_json, ""};
    JsonObjectConst object = document.as<JsonObjectConst>();
    if (!object["schema"].is<uint8_t>()) return {Code::invalid_field, "schema"};
    if (object["schema"].as<uint8_t>() != schema_version) return {Code::unsupported_schema, "schema"};
    if (object.size() != 12) return {Code::invalid_json, ""};
    Config candidate;
    if (!string_field(object, "wifi_ssid", candidate.wifi_ssid)) return {Code::invalid_field, "wifi_ssid"};
    if (!string_field(object, "wifi_pass", candidate.wifi_pass)) return {Code::invalid_field, "wifi_pass"};
    if (!string_field(object, "hostname", candidate.hostname)) return {Code::invalid_field, "hostname"};
    if (!string_field(object, "printer_host", candidate.printer_host)) return {Code::invalid_field, "printer_host"};
    if (!string_field(object, "ap_ssid", candidate.ap_ssid)) return {Code::invalid_field, "ap_ssid"};
    if (!string_field(object, "ap_pass", candidate.ap_pass)) return {Code::invalid_field, "ap_pass"};
    if (!string_field(object, "tz", candidate.tz)) return {Code::invalid_field, "tz"};
    if (!object["printer_port"].is<uint16_t>()) return {Code::invalid_field, "printer_port"};
    if (!object["rotation"].is<uint8_t>()) return {Code::invalid_field, "rotation"};
    if (!object["page_secs"].is<uint8_t>()) return {Code::invalid_field, "page_secs"};
    if (!object["result_min"].is<uint16_t>()) return {Code::invalid_field, "result_min"};
    candidate.printer_port = object["printer_port"].as<uint16_t>();
    candidate.rotation = object["rotation"].as<uint8_t>();
    candidate.page_secs = object["page_secs"].as<uint8_t>();
    candidate.result_min = object["result_min"].as<uint16_t>();
    Result result = validate(candidate);
    if (!result) return result;
    output = candidate;
    return {};
}

settings::Result settings::decode_change(std::string_view input, const Snapshot &base, Change &output)
{
    if (input.empty() || input.size() >= encoded_capacity) return {Code::invalid_json};
    Reader reader{input};
    JsonDocument document;
    if (deserializeJson(document, reader, DeserializationOption::NestingLimit(2)) || !document.is<JsonObject>()) {
        return {Code::invalid_json};
    }
    if (reader.remaining.find_first_not_of(" \r\n\t") != std::string_view::npos) return {Code::invalid_json};
    const auto object = document.as<JsonObjectConst>();
    if (!object["revision"].is<uint32_t>() || object.size() < 2) return {Code::invalid_field, "revision"};
    Change change;
    static_cast<Values &>(change.values) = base.values;
    change.expected_revision = object["revision"].as<uint32_t>();
    size_t fields = 1;
    const auto text = [&](const char *key, auto &destination) {
        if (object[key].isUnbound()) return true;
        ++fields;
        return string_field(object, key, destination);
    };
    const auto number = [&](const char *key, auto &destination) {
        if (object[key].isUnbound()) return true;
        ++fields;
        using Value = decltype(+destination);
        if (!object[key].template is<Value>()) return false;
        const auto value = object[key].template as<Value>();
        const auto narrowed = static_cast<std::remove_reference_t<decltype(destination)>>(value);
        if (narrowed != value) return false;
        destination = narrowed;
        return true;
    };
    if (!text("wifi_ssid", change.values.wifi_ssid)) return {Code::invalid_field, "wifi_ssid"};
    if (!text("wifi_pass", change.values.wifi_pass)) return {Code::invalid_field, "wifi_pass"};
    if (!text("hostname", change.values.hostname)) return {Code::invalid_field, "hostname"};
    if (!text("printer_host", change.values.printer_host)) return {Code::invalid_field, "printer_host"};
    if (!number("printer_port", change.values.printer_port)) return {Code::invalid_field, "printer_port"};
    if (!text("ap_ssid", change.values.ap_ssid)) return {Code::invalid_field, "ap_ssid"};
    if (!text("ap_pass", change.values.ap_pass)) return {Code::invalid_field, "ap_pass"};
    if (!number("rotation", change.values.rotation)) return {Code::invalid_field, "rotation"};
    if (!number("page_secs", change.values.page_secs)) return {Code::invalid_field, "page_secs"};
    if (!number("result_min", change.values.result_min)) return {Code::invalid_field, "result_min"};
    if (!text("tz", change.values.tz)) return {Code::invalid_field, "tz"};
    if (fields != object.size()) return {Code::invalid_json};
    change.replace_wifi_password = !object["wifi_pass"].isUnbound();
    change.replace_ap_password = !object["ap_pass"].isUnbound();
    Result result = validate(change.values);
    if (result) output = change;
    return result;
}