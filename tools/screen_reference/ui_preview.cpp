#include <cstdlib>
#include <cstring>
#include <string_view>

#include "network/creality_client.h"
#include "network/wifi_manager.h"
#include "network_screen.h"
#include "preview_platform.h"
#include "printer_screen.h"
#include "settings/config.h"
#include "splash.h"

PreviewApp preview_app{};
int preview_rssi;
unsigned preview_heap_free, preview_heap_largest;
static creality_client::Status printer;
creality_client::Status creality_client::snapshot() { return printer; }

static void discard_flush(lv_disp_drv_t *driver, const lv_area_t *, lv_color_t *)
{
    lv_disp_flush_ready(driver);
}

int main(int argc, char **argv)
{
    if (argc != 27) return 1;
    const std::string_view view = argv[1];
    const auto number = [&](int index) { return std::strtod(argv[index], nullptr); };
    preview_app.version = argv[17];
    preview_rssi = static_cast<int>(number(18));
    preview_heap_free = static_cast<unsigned>(number(19));
    preview_heap_largest = static_cast<unsigned>(number(20));
    auto &data = printer.telemetry;
    std::snprintf(data.filename, sizeof(data.filename), "%s", argv[3]);
    data.progress = number(4);
    data.elapsed = number(5);
    data.remaining = number(6);
    data.nozzle = number(7);
    data.nozzle_target = number(8);
    data.bed = number(9);
    data.bed_target = number(10);
    data.chamber = number(11);
    data.layer = number(12);
    data.total_layer = number(13);
    std::snprintf(data.model, sizeof(data.model), "%s", argv[14]);
    std::snprintf(data.firmware, sizeof(data.firmware), "%s", argv[15]);
    std::snprintf(data.offered_version, sizeof(data.offered_version), "%s", argv[16]);
    data.error_code = number(23);
    data.error_key = number(24);

    lv_init();
    static lv_color_t buffer[240 * 24];
    lv_disp_draw_buf_t buffers;
    lv_disp_draw_buf_init(&buffers, buffer, nullptr, 240 * 24);
    lv_disp_drv_t driver;
    lv_disp_drv_init(&driver);
    driver.hor_res = driver.ver_res = 240;
    driver.draw_buf = &buffers;
    driver.flush_cb = discard_flush;
    lv_disp_drv_register(&driver);

    using creality::Heater;
    using creality::State;
    using network::WifiState;
    using network_screen::ButtonAction;
    using network_screen::ResetFeedback;
    constexpr uint64_t start = 30000;
    lv_obj_t *screen = nullptr;
    if (view == "splash") {
        screen = knomi_splash_create();
        lv_scr_load(screen);
    } else if (view == "network") {
        network::DisplayWifiStatus wifi;
        settings::Values config;
        std::snprintf(wifi.ap_ssid, sizeof(wifi.ap_ssid), "%s", argv[21]);
        std::snprintf(wifi.wifi_ssid, sizeof(wifi.wifi_ssid), "%s", argv[22]);
        std::snprintf(wifi.hostname, sizeof(wifi.hostname), "%s", argv[21]);
        wifi.state = WifiState::sta_connected;
        wifi.sta_ip = inet_addr("192.168.0.74");
        std::snprintf(config.printer_host, sizeof(config.printer_host), "192.168.0.55");
        wifi.mdns_active = true;
        printer.retry_at_ms = start + 12000;
        const std::string_view page = argv[25];
        auto action = ButtonAction::none;
        auto feedback = ResetFeedback::none;
        uint64_t hold = 0;
        if (page == "setup" || page == "setup-qr") {
            wifi.ap_active = true;
            wifi.sta_ip = 0;
            wifi.changed_at_ms = start - (page == "setup-qr" ? 8000 : 0);
        } else if (page == "connecting" || page == "reconnecting" || page == "waiting") {
            wifi.sta_ip = 0;
            wifi.state = page == "connecting" ? WifiState::sta_connecting : page == "reconnecting"
                         ? WifiState::sta_reconnecting : WifiState::ap_setup;
            wifi.changed_at_ms = start - 7000;
        } else if (page == "printer-setup") config.printer_host[0] = '\0';
        else if (page == "printer-starting") printer.logical_state = State::not_ready;
        else if (page == "info") {
            printer.logical_state = State::idle;
            printer.linked = true;
            action = ButtonAction::info;
        } else if (page == "setup-hold") hold = 3000;
        else if (page == "reset-hold") hold = 12000;
        else if (page == "reset-ready") hold = 20000;
        else if (page == "reset-result") feedback = ResetFeedback::saved;
        network_screen::update(wifi, config, start, ButtonAction::none, hold, feedback);
        network_screen::update(wifi, config, start + 700, action, hold, feedback);
        screen = lv_scr_act();
    } else {
        screen = lv_obj_create(nullptr);
        lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
        lv_scr_load(screen);
        const std::string_view mode = argv[25];
        std::snprintf(printer.sub, sizeof(printer.sub), "%s", argv[26]);
        const auto show = [&](State state, uint64_t time, bool next = false) {
            printer.logical_state = state;
            printer_screen::update(screen, state, printer, 8, 2, time, next);
        };
        if (mode == "idle") {
            if (view == "last-print") {
                data.progress = 100;
                data.elapsed = number(5) + number(6);
                show(State::printing, start - 3000);
                show(State::completed, start - 2000);
            }
            if (view == "idle-nozzle-heating") data.pending_heater = Heater::nozzle;
            if (view == "idle-bed-heating") data.pending_heater = Heater::bed;
            if (data.pending_heater != Heater::nozzle) data.nozzle_target = 0;
            if (data.pending_heater != Heater::bed) data.bed_target = 0;
            show(State::idle, start);
            if (view == "last-print" || view == "temperatures")
                show(State::idle, start + (view == "last-print" ? 8000 : 16000));
        } else if (mode == "printing") {
            show(State::printing, start);
            if (view == "print-details") show(State::printing, start + 8000);
        } else if (mode == "paused") {
            data.filament_out = view == "paused-runout";
            show(State::paused, start);
        } else if (mode == "completed" || mode == "stopped") {
            show(State::printing, start - 1000);
            if (mode == "completed") {
                data.progress = 100;
                data.elapsed = number(5) + number(6);
                show(State::completed, start);
                if (view == "print-completed") show(State::completed, start + 10000);
            } else show(State::stopped, start);
        } else if (mode == "error") show(State::error, start);
        else {
            if (view == "nozzle-heating" || view == "self-test-3") data.pending_heater = Heater::nozzle;
            if (view == "bed-heating") data.pending_heater = Heater::bed;
            show(mode == "self-test" ? State::self_testing : State::processing, start);
        }
    }
    lv_obj_update_layout(screen);
    const unsigned timer_steps = view == "idle-logo" ? 0 : 30;
    for (unsigned frame = 0; frame < timer_steps; ++frame) {
        lv_tick_inc(20);
        lv_timer_handler();
    }
    auto *image = lv_snapshot_take(screen, LV_IMG_CF_TRUE_COLOR);
    if (!image || image->header.w != 240 || image->header.h != 240) return 2;
    auto *output = std::fopen(argv[2], "wb");
    if (!output) return 3;
    std::fprintf(output, "P6\n240 240\n255\n");
    const auto *pixels = reinterpret_cast<const lv_color_t *>(image->data);
    for (unsigned index = 0; index < 240 * 240; ++index) {
        lv_color32_t color;
        color.full = lv_color_to32(pixels[index]);
        const unsigned char rgb[] = {color.ch.red, color.ch.green, color.ch.blue};
        if (std::fwrite(rgb, sizeof(rgb), 1, output) != 1) return 4;
    }
    lv_snapshot_free(image);
    return std::fclose(output) != 0;
}