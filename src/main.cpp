#include <Arduino.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_psram.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <lvgl.h>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "ui/display_hal.h"
#include "ui/network_screen.h"
#include "ui/setup_hold.h"
#include "ui/splash.h"
#include "app_config.h"
#include "board_pins.h"
#include "button.h"
#include "settings/runtime.h"
#include "network/wifi_manager.h"
#include "network/portal.h"
#include "network/creality_client.h"

namespace {
using network_screen::ResetFeedback;
std::atomic<ResetFeedback> reset_feedback{ResetFeedback::none};

void reset_complete(uint32_t, settings::CommitResult result)
{
    reset_feedback.store(result.status == settings::CommitStatus::saved ? ResetFeedback::saved : ResetFeedback::failed);
}

#if KNOMI_HEAP_OVERLAY
unsigned rendered_frames = 0;

void count_refresh(lv_disp_drv_t *, uint32_t, uint32_t pixels)
{
    if (pixels != 0) ++rendered_frames;
}

lv_obj_t *create_heap_overlay()
{
    lv_disp_get_default()->driver->monitor_cb = count_refresh;
    auto *label = lv_label_create(lv_layer_top());
    lv_obj_clear_flag(label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_set_style_bg_color(label, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(label, LV_OPA_80, 0);
    lv_obj_set_style_pad_hor(label, 3, 0);
    lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, -23);
    lv_label_set_text(label, "");
    return label;
}
#endif

bool watch_current_task(const char *task)
{
    const auto result = esp_task_wdt_add(nullptr);
    if (result != ESP_OK) ESP_LOGW("knomi", "%s watchdog subscription failed: %s", task, esp_err_to_name(result));
    return result == ESP_OK;
}

void net_task(void *)
{
    if (!settings::initialize_owner()) {
        ESP_LOGE("knomi", "Settings owner initialization failed");
        vTaskDelete(nullptr);
        return;
    }
    portal::start();
    const bool watched = watch_current_task("network");
    while (true) {
        settings::process_changes();
        network::poll_wifi();
        portal::poll();
        if (watched) esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void ui_task(void *)
{
    if (!settings::wait_ready()) {
        ESP_LOGE("knomi", "Settings runtime unavailable");
        vTaskDelete(nullptr);
        return;
    }
    settings::Snapshot config = settings::snapshot();
    if (!display_hal::initialize(config.values.rotation)) {
        ESP_LOGE("knomi", "Display initialization failed");
        vTaskDelete(nullptr);
        return;
    }
    lv_obj_t *splash = knomi_splash_create();
    lv_scr_load(splash);
    const int64_t splash_started = esp_timer_get_time();
    Button_Init(board::button);
    using network_screen::ButtonAction;
    auto action = ButtonAction::none;
    network_screen::SetupHold setup_hold;
    bool suppress_click = false;
    bool button_armed = false;
    uint64_t reset_message_until = 0;
    uint32_t logged_seconds = UINT32_MAX;
    uint32_t checked_settings = UINT32_MAX;
    const bool watched = watch_current_task("UI");
#if KNOMI_HEAP_OVERLAY
    lv_obj_t *heap_overlay = nullptr;
    int64_t heap_sample_at = 0;
#endif
    while (true) {
        display_hal::poll();
        bool pressed = false;
        const auto button = Button_GetAction(board::button, &pressed);
        const int64_t now = esp_timer_get_time();
        const auto now_ms = static_cast<uint64_t>(now / 1000);
        auto feedback = reset_feedback.load();
        if (feedback == ResetFeedback::saved || feedback == ResetFeedback::failed) {
            if (!reset_message_until) reset_message_until = now_ms + (feedback == ResetFeedback::saved ? 500 : 2500);
            if (now_ms >= reset_message_until) {
                if (feedback == ResetFeedback::saved) esp_restart();
                reset_feedback.store(ResetFeedback::none);
                feedback = ResetFeedback::none;
                reset_message_until = 0;
            }
        }
        if (button_armed && feedback == ResetFeedback::none) {
            using network_screen::HoldAction;
            const auto released = setup_hold.update(pressed, now_ms);
            if (released != HoldAction::none) {
                if (released == HoldAction::toggle_setup) network::request_setup();
                else {
                    settings::Change change;
                    change.expected_revision = settings::snapshot().revision;
                    change.factory_reset = true;
                    feedback = ResetFeedback::pending;
                    reset_feedback.store(feedback);
                    if (settings::submit(change, reset_complete).status != settings::SubmitStatus::queued) {
                        feedback = ResetFeedback::failed;
                        reset_feedback.store(feedback);
                    }
                    button_armed = false;
                }
                action = ButtonAction::none;
                suppress_click = button != BTN_LONG_RELEASE;
            } else if (button != BTN_IDLE && button != BTN_LONG_CLICK) {
                if (!suppress_click && button == BTN_CLICK) action = ButtonAction::next_page;
                if (!suppress_click && button == BTN_DOUBLE_CLICK) action = ButtonAction::info;
                suppress_click = false;
            }
        } else if (!splash && feedback == ResetFeedback::none && !pressed) {
            button_armed = true;
        }
        const uint32_t settings_tick = now / 100000;
        if (settings_tick != checked_settings) {
            settings::Snapshot next = settings::snapshot();
            if (next.revision != config.revision) {
                if (display_hal::set_rotation(next.values.rotation)) config = next;
            }
            if (!splash || now - splash_started >= KNOMI_SPLASH_MS * 1000LL) {
                network_screen::update(network::display_wifi_status(), config.values, now_ms, action,
                                       setup_hold.duration(now_ms), feedback);
                action = ButtonAction::none;
                if (splash) {
                    lv_obj_del(splash);
                    splash = nullptr;
                }
            }
            checked_settings = settings_tick;
        }
        const uint32_t seconds = now / 1000000;
#if KNOMI_HEAP_OVERLAY
        if (!splash && !heap_overlay) {
            heap_overlay = create_heap_overlay();
            heap_sample_at = now;
        } else if (heap_overlay && now - heap_sample_at >= 1000000) {
            const auto fps = static_cast<unsigned>(rendered_frames * 1000000LL / (now - heap_sample_at));
            const auto free_kib = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024;
            char stats[32];
            std::snprintf(stats, sizeof(stats), "%u KiB | %u FPS", static_cast<unsigned>(free_kib), fps);
            if (std::strcmp(stats, lv_label_get_text(heap_overlay)) != 0) lv_label_set_text(heap_overlay, stats);
            rendered_frames = 0;
            heap_sample_at = now;
        }
#endif
        lv_timer_handler();
        if (seconds / 5 != logged_seconds) {
            ESP_LOGI("knomi", "uptime=%lu internal_free=%u psram_free=%u psram_largest=%u",
                     static_cast<unsigned long>(seconds),
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
            logged_seconds = seconds / 5;
        }
        if (watched) esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
}

extern "C" void app_main()
{
    initArduino();
    uint32_t flash_size = 0;
    if (esp_flash_get_size(nullptr, &flash_size) != ESP_OK || flash_size != 4 * 1024 * 1024
        || !esp_psram_is_initialized() || esp_psram_get_size() != 2 * 1024 * 1024) {
        ESP_LOGE("knomi", "Expected ESP32-S3-Zero with 4 MiB flash and 2 MiB initialized PSRAM");
        return;
    }
    uint8_t mac[6];
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK
        || !settings::initialize_runtime(static_cast<uint16_t>((mac[4] << 8) | mac[5]))) {
        ESP_LOGE("knomi", "Settings runtime initialization failed");
        return;
    }
    ESP_LOGI("knomi", "IDF %s, reset=%d; settings/display/Wi-Fi boot; read-only printer client",
             esp_get_idf_version(), static_cast<int>(esp_reset_reason()));
    if (xTaskCreatePinnedToCore(net_task, "knomi_net", 6144, nullptr, 5, nullptr, 0) != pdPASS) {
        ESP_LOGE("knomi", "Settings owner task creation failed");
        return;
    }
    if (xTaskCreatePinnedToCore(ui_task, "knomi_ui", 8192, nullptr, 4, nullptr, 1) != pdPASS) {
        ESP_LOGE("knomi", "UI task creation failed");
    }
    if (xTaskCreatePinnedToCore(creality_client::run, "knomi_printer", 8192, nullptr, 4, nullptr, 0) != pdPASS) {
        ESP_LOGE("knomi", "Printer task creation failed");
    }
}