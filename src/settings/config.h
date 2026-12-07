#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string_view>

namespace settings {
constexpr uint8_t schema_version = 1;
constexpr size_t encoded_capacity = 1536;

struct Values {
    char wifi_ssid[33]{};
    char hostname[32]{};
    char printer_host[64]{};
    uint16_t printer_port = 9999;
    char ap_ssid[33]{};
    uint8_t rotation = 0;
    uint8_t page_secs = 6;
    uint16_t result_min = 2;
    char tz[48] = "UTC0";
};

struct Config : Values {
    char wifi_pass[65]{};
    char ap_pass[64]{};
};

enum class Code { ok, invalid_field, invalid_json, unsupported_schema, buffer_too_small };

struct Result {
    Code code = Code::ok;
    const char *field = "";
    explicit operator bool() const { return code == Code::ok; }
};

Config defaults(uint16_t device_suffix);
Result validate(const Config &config);
Result encode(const Config &config, char *output, size_t capacity);
Result decode(std::string_view input, Config &output);
}