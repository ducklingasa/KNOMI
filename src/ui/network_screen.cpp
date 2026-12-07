#include "network_screen.h"
#include "reset_reason.h"
#include "setup_hold.h"

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>
#include <lvgl.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>
#include <cstdio>
#include <cstring>

#include "network/wifi_manager.h"
#include "network/creality_client.h"
#include "settings/config.h"
#include "page_rotation.h"
#include "printer_transition.h"
#include "printer_screen.h"

LV_IMG_DECLARE(gif_welcome);
LV_FONT_DECLARE(ui_font_InterSemiBold18);

namespace {
constexpr uint32_t network_green = 0x329A40;
constexpr uint32_t wifi_blue = 0x4082F4;
constexpr uint32_t reset_red = 0xE05252;
constexpr uint64_t info_duration_ms = 30000;
constexpr int qr_top = 66;
constexpr int qr_size = 104;
constexpr int qr_border = 8;
constexpr int qr_footer_top = qr_top + qr_size + 2 * qr_border + 6;
constexpr int qr_footer_width = 144;
constexpr int button_heading_top = 54, button_action_top = 83;
constexpr int button_detail_top = 145, button_countdown_top = 167;
enum class Page { waiting, setup, setup_qr, connecting, reconnecting, printer, printer_offline, telemetry, info,
                  setup_hold, reset_hold, reset_ready, reset_result };

bool is_reset_page(Page page)
{
    return page == Page::reset_hold || page == Page::reset_ready || page == Page::reset_result;
}

lv_obj_t *screen = nullptr;
lv_obj_t *elapsed = nullptr;
lv_obj_t *printer_spinner = nullptr;
uint32_t page_accent = network_green;
Page shown = Page::waiting;
network_screen::ResetFeedback previous_feedback = network_screen::ResetFeedback::none;
network::DisplayWifiStatus previous;
printer_ui::Transition transition;
char previous_host[sizeof(settings::Values::printer_host)]{};
uint16_t previous_port = 0;
uint64_t info_until_ms = 0;
printer_ui::PageRotation setup_rotation;
uint64_t setup_epoch = UINT64_MAX;

Page select_page(const network::DisplayWifiStatus &wifi, uint64_t now_ms, bool next_page)
{
    using network::WifiState;
    if (wifi.ap_active) {
        if (setup_epoch != wifi.changed_at_ms) {
            setup_epoch = wifi.changed_at_ms;
            setup_rotation.reset(setup_epoch);
        }
        return setup_rotation.slot(now_ms, 8000, next_page) % 2 ? Page::setup_qr : Page::setup;
    }
    setup_epoch = UINT64_MAX;
    if (wifi.sta_ip) return Page::printer;
    if (wifi.state == WifiState::sta_connecting) return Page::connecting;
    if (wifi.state == WifiState::sta_reconnecting) return Page::reconnecting;
    return Page::waiting;
}

lv_obj_t *label(const char *text, int top, int width, int height, const lv_font_t *font = LV_FONT_DEFAULT)
{
    auto *object = lv_label_create(screen);
    lv_obj_set_style_text_color(object, lv_color_hex(page_accent), 0);
    lv_obj_set_style_text_align(object, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(object, font, 0);
    lv_obj_set_size(object, width, height);
    lv_label_set_long_mode(object, LV_LABEL_LONG_WRAP);
    lv_label_set_text(object, text);
    lv_obj_align(object, LV_ALIGN_TOP_MID, 0, top);
    return object;
}

void scrolling_label(const char *text, int top, int width)
{
    lv_label_set_long_mode(label(text, top, width, 20), LV_LABEL_LONG_SCROLL_CIRCULAR);
}

void qr(const char *text)
{
    auto *object = lv_qrcode_create(screen, qr_size, lv_color_black(), lv_color_white());
    lv_obj_set_style_border_width(object, qr_border, 0);
    lv_obj_set_style_border_color(object, lv_color_white(), 0);
    lv_obj_align(object, LV_ALIGN_TOP_MID, 0, qr_top);
    if (lv_qrcode_update(object, text, strlen(text)) != LV_RES_OK) lv_obj_del(object);
}

void append_wifi_field(char *&out, const char *value)
{
    for (; *value; ++value) {
        if (strchr("\\;,:\"", *value)) *out++ = '\\';
        *out++ = *value;
    }
}

void render(Page page, const network::DisplayWifiStatus &wifi, const settings::Values &config,
            const creality_client::Status &printer, network_screen::ResetFeedback feedback)
{
    lv_obj_clean(screen);
    printer_screen::reset();
    elapsed = nullptr;
    printer_spinner = nullptr;
    const bool reset_page = is_reset_page(page);
    const bool wifi_page = page == Page::waiting || page == Page::setup || page == Page::setup_qr
                           || page == Page::connecting || page == Page::reconnecting
                           || ((page == Page::setup_hold || reset_page) && wifi.manual_setup);
    page_accent = reset_page ? reset_red : wifi_page ? wifi_blue : network_green;
    lv_obj_set_style_bg_color(screen, wifi_page ? lv_color_white() : lv_color_black(), 0);
    switch (page) {
    case Page::waiting:
        label("Starting setup Wi-Fi", 110, 200, 22);
        break;
    case Page::setup: {
        auto *animation = lv_gif_create(screen);
        lv_gif_set_src(animation, &gif_welcome);
        lv_obj_align(animation, LV_ALIGN_TOP_MID, 0, 12);
        label("Join Wi-Fi", 115, 205, 20, &lv_font_montserrat_16);
        scrolling_label(wifi.ap_ssid, 138, 216);
        label(wifi.ap_password[0] ? "Password" : "Open network", 164, 180, 18);
        if (wifi.ap_password[0]) scrolling_label(wifi.ap_password, 185, 166);
        break;
    }
    case Page::setup_qr: {
        char payload[2 * (sizeof(wifi.ap_ssid) + sizeof(wifi.ap_password)) + 32];
        const char *prefix = wifi.ap_password[0] ? "WIFI:T:WPA;S:" : "WIFI:T:nopass;S:";
        char *end = strcpy(payload, prefix) + strlen(prefix);
        append_wifi_field(end, wifi.ap_ssid);
        if (wifi.ap_password[0]) {
            memcpy(end, ";P:", 3);
            end += 3;
            append_wifi_field(end, wifi.ap_password);
        }
        strcpy(end, ";;");
        label("Scan to join Wi-Fi", 34, 178, 20);
        qr(payload);
        label("http://192.168.4.1", qr_footer_top, qr_footer_width, 22);
        break;
    }
    case Page::connecting: {
        auto *spinner = lv_spinner_create(screen, 1000, 70);
        lv_obj_set_size(spinner, 74, 74);
        lv_obj_set_style_arc_color(spinner, lv_color_hex(wifi_blue), LV_PART_INDICATOR);
        lv_obj_align(spinner, LV_ALIGN_TOP_MID, 0, 39);
        label("Connecting to", 135, 205, 20, &lv_font_montserrat_16);
        scrolling_label(wifi.wifi_ssid, 161, 195);
        break;
    }
    case Page::reconnecting: {
        label(LV_SYMBOL_WIFI, 62, 100, 26, &lv_font_montserrat_16);
        label("Wi-Fi lost - retrying", 102, 220, 22, &lv_font_montserrat_16);
        scrolling_label(wifi.wifi_ssid, 132, 205);
        elapsed = label("", 175, 150, 22);
        break;
    }
    case Page::printer: {
        const in_addr address{wifi.sta_ip};
        char ip[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &address, ip, sizeof(ip));
        char url[sizeof("http://") + INET_ADDRSTRLEN];
        snprintf(url, sizeof(url), "http://%s", ip);
        label("Configure printer", 34, 170, 23, &ui_font_InterSemiBold18);
        qr(url);
        auto *address_label = label(ip, qr_footer_top, qr_footer_width, 22);
        lv_obj_set_style_text_color(address_label, lv_color_white(), 0);
        break;
    }
    case Page::printer_offline: {
        printer_spinner = lv_spinner_create(screen, 1000, 70);
        lv_obj_set_size(printer_spinner, 60, 60);
        lv_obj_align(printer_spinner, LV_ALIGN_TOP_MID, 0, 34);
        label("Printer", 106, 170, 20, &lv_font_montserrat_16);
        char endpoint[sizeof(config.printer_host) + sizeof(":65535")];
        snprintf(endpoint, sizeof(endpoint), "%s:%u", config.printer_host, static_cast<unsigned>(config.printer_port));
        scrolling_label(endpoint, 130, 194);
        elapsed = label("", 156, 185, 22);
        const in_addr address{wifi.sta_ip};
        char ip[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &address, ip, sizeof(ip));
        label(ip, 187, 142, 20);
        break;
    }
    case Page::info: {
        label("Info", 18, 128, 23, &ui_font_InterSemiBold18);
        char line[sizeof(config.printer_host) + sizeof(":65535")];
        scrolling_label(wifi.hostname, 41, 154);
        const in_addr address{wifi.sta_ip};
        char ip[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &address, ip, sizeof(ip));
        wifi_ap_record_t access_point{};
        if (esp_wifi_sta_get_ap_info(&access_point) == ESP_OK) {
            snprintf(line, sizeof(line), "%s  %d dBm", ip, static_cast<int>(access_point.rssi));
        } else snprintf(line, sizeof(line), "%s", ip);
        scrolling_label(line, 59, 180);
        if (config.printer_host[0]) {
            snprintf(line, sizeof(line), "%s:%u", config.printer_host, static_cast<unsigned>(config.printer_port));
        } else snprintf(line, sizeof(line), "Printer not configured");
        scrolling_label(line, 77, 194);
        snprintf(line, sizeof(line), "%s%s%s", printer.linked ? "Linked" : "Offline",
                 printer.telemetry.model[0] ? "  " : "", printer.telemetry.model);
        scrolling_label(line, 95, 198);
        if (printer.telemetry.firmware[0]) {
            snprintf(line, sizeof(line), "Printer FW %s", printer.telemetry.firmware);
            scrolling_label(line, 113, 198);
        }
        if (printer.telemetry.offered_version[0]) {
            snprintf(line, sizeof(line), "Update available %s", printer.telemetry.offered_version);
            scrolling_label(line, 131, 194);
        }
        snprintf(line, sizeof(line), "KNOMI %s", esp_app_get_description()->version);
        scrolling_label(line, 149, 188);
        snprintf(line, sizeof(line), "Reset: %s", knomi::reset_reason_name(esp_reset_reason()));
        scrolling_label(line, 167, 174);
        constexpr auto heap_caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        snprintf(line, sizeof(line), "Heap %u / %u KiB",
                 static_cast<unsigned>(heap_caps_get_free_size(heap_caps) / 1024),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(heap_caps) / 1024));
        scrolling_label(line, 185, 148);
        break;
    }
    case Page::setup_hold:
        label(wifi.manual_setup ? "Close Wi-Fi setup" : "Open Wi-Fi setup",
              button_action_top, 192, 23, &ui_font_InterSemiBold18);
        elapsed = label("", button_countdown_top, 158, 22);
        break;
    case Page::reset_hold: {
        auto *instruction = label(wifi.manual_setup ? "Release to exit\nWi-Fi setup" : "Release to open\nWi-Fi setup",
                                  button_action_top, 192, 48, &ui_font_InterSemiBold18);
        lv_obj_set_style_text_color(instruction, lv_color_hex(wifi.manual_setup ? wifi_blue : network_green), 0);
        label("Factory-reset KNOMI", button_detail_top, 190, 22, &lv_font_montserrat_16);
        elapsed = label("", button_countdown_top, 158, 22);
        break;
    }
    case Page::reset_ready: {
        const auto context_color = lv_color_hex(wifi_page ? 0x444444 : 0xB0B0B0);
        auto *heading = label("Factory reset", button_heading_top, 180, 20);
        auto *instruction = label("Release to erase", button_action_top, 192, 23, &ui_font_InterSemiBold18);
        auto *scope = label("KNOMI settings", button_detail_top, 180, 20);
        lv_obj_set_style_text_color(heading, context_color, 0);
        lv_obj_set_style_text_color(scope, context_color, 0);
        if (wifi_page) lv_obj_set_style_text_color(instruction, lv_color_hex(0xA52C2C), 0);
        break;
    }
    case Page::reset_result:
        using network_screen::ResetFeedback;
        label(feedback == ResetFeedback::saved ? "Settings erased" : feedback == ResetFeedback::failed
              ? "Factory reset failed" : "Erasing settings...", button_action_top, 192, 23, &ui_font_InterSemiBold18);
          if (feedback == ResetFeedback::saved) label("Restarting...", button_detail_top, 180, 22);
          if (feedback == ResetFeedback::failed) label("Hold BOOT to retry", button_detail_top, 180, 22);
        break;
    case Page::telemetry:
        break;
    }
}
}

void network_screen::update(const network::DisplayWifiStatus &wifi, const settings::Values &config, uint64_t now_ms,
                            ButtonAction action, uint64_t hold_ms, ResetFeedback feedback)
{
    const uint64_t age = now_ms >= wifi.changed_at_ms ? now_ms - wifi.changed_at_ms : 0;
    const bool next_page = action == ButtonAction::next_page;
    auto page = select_page(wifi, now_ms, next_page);
    const auto printer = creality_client::snapshot();
    const auto state = transition.update(page == Page::printer ? printer.logical_state : creality::State::offline, now_ms);
    if (page != Page::printer || state == creality::State::error || info_until_ms <= now_ms) info_until_ms = 0;
    if (action == ButtonAction::info && page == Page::printer && state != creality::State::error) {
        info_until_ms = info_until_ms ? 0 : now_ms + info_duration_ms;
    }
    if (page == Page::printer && config.printer_host[0] && strcmp(printer.reason, "non_local_address") != 0
        && (state == creality::State::offline || state == creality::State::not_ready)) {
        page = Page::printer_offline;
    } else if (page == Page::printer && config.printer_host[0] && state != creality::State::offline) {
        page = Page::telemetry;
    }
    if (info_until_ms) page = Page::info;
    if (feedback != ResetFeedback::none) page = Page::reset_result;
    else if (hold_ms >= SetupHold::reset_ms) page = Page::reset_ready;
    else if (hold_ms >= SetupHold::ready_ms) page = Page::reset_hold;
    else if (hold_ms >= SetupHold::show_ms) page = Page::setup_hold;
    const bool first_frame = !screen;
    if (first_frame) {
        screen = lv_obj_create(nullptr);
        lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
        lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
        lv_scr_load(screen);
    }
    if (first_frame || page != shown || wifi.sta_ip != previous.sta_ip || wifi.mdns_active != previous.mdns_active
        || ((page == Page::setup_hold || is_reset_page(page)) && wifi.manual_setup != previous.manual_setup)
        || feedback != previous_feedback
        || strcmp(wifi.ap_ssid, previous.ap_ssid) != 0 || strcmp(wifi.ap_password, previous.ap_password) != 0
        || strcmp(wifi.wifi_ssid, previous.wifi_ssid) != 0 || strcmp(wifi.hostname, previous.hostname) != 0
        || (page == Page::printer_offline && (strcmp(config.printer_host, previous_host) != 0
            || config.printer_port != previous_port))) {
        render(page, wifi, config, printer, feedback);
        shown = page;
        previous_feedback = feedback;
        previous = wifi;
        memcpy(previous_host, config.printer_host, sizeof(previous_host));
        previous_port = config.printer_port;
    }
    if (page == Page::telemetry) {
        printer_screen::update(screen, state, printer, config.page_secs, config.result_min, now_ms, next_page);
    }
    if (elapsed) {
        char duration[24];
        if (page == Page::setup_hold) {
            snprintf(duration, sizeof(duration), "%lu s remaining",
                     static_cast<unsigned long>((SetupHold::ready_ms - hold_ms + 999) / 1000));
        } else if (page == Page::reset_hold) {
            snprintf(duration, sizeof(duration), "%lu s remaining",
                     static_cast<unsigned long>((SetupHold::reset_ms - hold_ms + 999) / 1000));
        } else if (page == Page::printer_offline) {
            if (state == creality::State::not_ready) snprintf(duration, sizeof(duration), "Printer starting...");
            else if (printer.retry_at_ms > now_ms) {
                const auto seconds = static_cast<unsigned long>((printer.retry_at_ms - now_ms + 999) / 1000);
                snprintf(duration, sizeof(duration), "Unreachable, retry %lus", seconds);
            } else snprintf(duration, sizeof(duration), "Connecting...");
            lv_obj_set_style_arc_color(printer_spinner, lv_color_hex(printer.failures >= 3 ? 0xE05252 : network_green),
                                       LV_PART_INDICATOR);
        } else {
            const auto seconds = static_cast<unsigned long>(age / 1000);
            snprintf(duration, sizeof(duration), "%lu:%02lu", seconds / 60, seconds % 60);
        }
        if (strcmp(duration, lv_label_get_text(elapsed)) != 0) lv_label_set_text(elapsed, duration);
    }
}