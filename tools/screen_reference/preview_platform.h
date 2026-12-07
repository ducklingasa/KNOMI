#pragma once

#include <cstdint>
#include <cstdio>

struct in_addr { uint32_t s_addr; };
constexpr int AF_INET = 2, INET_ADDRSTRLEN = 16;
inline uint32_t inet_addr(const char *text)
{
    unsigned first, second, third, fourth;
    if (std::sscanf(text, "%u.%u.%u.%u", &first, &second, &third, &fourth) != 4) return 0;
    return first << 24 | second << 16 | third << 8 | fourth;
}
inline const char *inet_ntop(int, const in_addr *address, char *out, unsigned size)
{
    const auto value = address->s_addr;
    std::snprintf(out, size, "%u.%u.%u.%u", value >> 24, value >> 16 & 255, value >> 8 & 255, value & 255);
    return out;
}

enum esp_reset_reason_t { ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT,
                          ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT,
                          ESP_RST_SDIO, ESP_RST_USB, ESP_RST_JTAG };
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_POWERON; }
struct PreviewApp { const char *version; };
extern PreviewApp preview_app;
inline const PreviewApp *esp_app_get_description() { return &preview_app; }
struct wifi_ap_record_t { int rssi; };
extern int preview_rssi;
constexpr int ESP_OK = 0, MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_8BIT = 2;
inline int esp_wifi_sta_get_ap_info(wifi_ap_record_t *info) { info->rssi = preview_rssi; return ESP_OK; }
extern unsigned preview_heap_free, preview_heap_largest;
inline unsigned heap_caps_get_free_size(int) { return preview_heap_free * 1024; }
inline unsigned heap_caps_get_largest_free_block(int) { return preview_heap_largest * 1024; }