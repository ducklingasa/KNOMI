#include "runtime.h"
#include "network/wifi_manager.h"

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <nvs.h>
#include <string.h>
#include <type_traits>

namespace {
class NvsBackend : public settings::Backend {
public:
    bool open()
    {
        return nvs_open("knomi", NVS_READWRITE, &handle) == ESP_OK;
    }

    settings::ReadStatus read(char *output, size_t capacity) override
    {
        if (handle == 0) return settings::ReadStatus::failed;
        size_t length = 0;
        esp_err_t result = nvs_get_str(handle, "config", nullptr, &length);
        if (result == ESP_ERR_NVS_NOT_FOUND) return settings::ReadStatus::missing;
        if (result != ESP_OK || length == 0 || length > capacity) return settings::ReadStatus::failed;
        return nvs_get_str(handle, "config", output, &length) == ESP_OK
            ? settings::ReadStatus::found : settings::ReadStatus::failed;
    }

    bool write(const char *encoded) override
    {
        return handle != 0 && nvs_set_str(handle, "config", encoded) == ESP_OK && nvs_commit(handle) == ESP_OK;
    }

    bool clear() override
    {
        return handle != 0 && nvs_erase_all(handle) == ESP_OK && nvs_commit(handle) == ESP_OK;
    }

private:
    nvs_handle_t handle = 0;
};

struct Request {
    settings::Change change;
    settings::CommitCallback callback;
    uint32_t id;
};
static_assert(std::is_trivially_copyable<Request>::value, "Queue items must own fixed-size data");
SemaphoreHandle_t snapshot_mutex = nullptr;
QueueHandle_t changes = nullptr;
EventGroupHandle_t readiness = nullptr;
TaskHandle_t owner_task = nullptr;
constexpr EventBits_t ready_bit = 1;
uint16_t device_suffix = 0;
settings::Snapshot published;
settings::Store *owner_store = nullptr;
int64_t wifi_apply_at = 0;

void publish()
{
    settings::Snapshot next = owner_store->snapshot();
    xSemaphoreTake(snapshot_mutex, portMAX_DELAY);
    published = next;
    xSemaphoreGive(snapshot_mutex);
}
}

bool settings::initialize_runtime(uint16_t suffix)
{
    if (snapshot_mutex != nullptr || changes != nullptr || readiness != nullptr) return false;
    snapshot_mutex = xSemaphoreCreateMutex();
    changes = xQueueCreate(4, sizeof(Request));
    readiness = xEventGroupCreate();
    if (snapshot_mutex == nullptr || changes == nullptr || readiness == nullptr) {
        if (snapshot_mutex != nullptr) vSemaphoreDelete(snapshot_mutex);
        if (changes != nullptr) vQueueDelete(changes);
        if (readiness != nullptr) vEventGroupDelete(readiness);
        snapshot_mutex = nullptr;
        changes = nullptr;
        readiness = nullptr;
        return false;
    }
    device_suffix = suffix;
    return true;
}

bool settings::initialize_owner()
{
    if (readiness == nullptr || owner_task != nullptr) return false;
    owner_task = xTaskGetCurrentTaskHandle();
    static NvsBackend backend;
    static Store store(backend, device_suffix);
    owner_store = &store;
    bool opened = backend.open();
    LoadStatus status = store.load();
    publish();
    xEventGroupSetBits(readiness, ready_bit);
    ESP_LOGI("settings", "load_status=%u persistence=%s revision=%lu; no credential values logged",
             static_cast<unsigned>(status), opened ? "available" : "unavailable",
             static_cast<unsigned long>(published.revision));
    network::configure_wifi(store.owner_config());
    return true;
}

bool settings::wait_ready()
{
    return readiness != nullptr
        && (xEventGroupWaitBits(readiness, ready_bit, pdFALSE, pdTRUE, portMAX_DELAY) & ready_bit) != 0;
}

settings::Snapshot settings::snapshot()
{
    Snapshot result;
    if (snapshot_mutex == nullptr) return result;
    xSemaphoreTake(snapshot_mutex, portMAX_DELAY);
    result = published;
    xSemaphoreGive(snapshot_mutex);
    return result;
}

settings::SubmitResult settings::submit(const Change &change, CommitCallback callback, uint32_t request_id)
{
    if (readiness == nullptr || (xEventGroupGetBits(readiness) & ready_bit) == 0) return {SubmitStatus::not_ready};
    if (change.expected_revision != snapshot().revision) return {SubmitStatus::conflict};
    Request request{change, callback, request_id};
    Change &queued = request.change;
    if (!queued.replace_wifi_password) memset(queued.values.wifi_pass, 0, sizeof(queued.values.wifi_pass));
    if (!queued.replace_ap_password) memset(queued.values.ap_pass, 0, sizeof(queued.values.ap_pass));
    if (!queued.factory_reset) {
        Result result = validate(queued.values);
        if (!result) return {SubmitStatus::invalid, result.field};
    }
    return {xQueueSend(changes, &request, 0) == pdPASS ? SubmitStatus::queued : SubmitStatus::busy};
}

void settings::process_changes()
{
    if (xTaskGetCurrentTaskHandle() != owner_task || owner_store == nullptr) return;
    Request request;
    Change &change = request.change;
    for (unsigned processed = 0; processed < 4 && xQueueReceive(changes, &request, 0) == pdPASS; ++processed) {
        CommitResult result = owner_store->apply(change);
        memset(change.values.wifi_pass, 0, sizeof(change.values.wifi_pass));
        memset(change.values.ap_pass, 0, sizeof(change.values.ap_pass));
        if (result.status == CommitStatus::saved) {
            publish();
            wifi_apply_at = esp_timer_get_time() + (request.callback ? 750000 : 0);
        }
        if (request.callback) request.callback(request.id, result);
        ESP_LOGI("settings", "change_status=%u field=%s revision=%lu",
                 static_cast<unsigned>(result.status), result.field,
                 static_cast<unsigned long>(owner_store->snapshot().revision));
    }
    if (wifi_apply_at && esp_timer_get_time() >= wifi_apply_at) {
        wifi_apply_at = 0;
        network::configure_wifi(owner_store->owner_config());
    }
}