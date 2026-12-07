#pragma once

#include <stdint.h>
#include <optional>
#include "printer_state.h"

namespace creality_client {
struct Telemetry {
    creality::Heater pending_heater = creality::Heater::none;
    std::optional<double> nozzle, nozzle_target, bed, bed_target, chamber, chamber_target;
    std::optional<double> progress, remaining, elapsed, layer, total_layer, error_code, error_key;
    std::optional<double> start_time;
    bool filament_out = false;
    char filename[64]{};
    char model[32]{};
    char firmware[32]{};
    char offered_version[32]{};
};

struct Status {
    bool linked = false;
    uint32_t messages = 0, oversized = 0, reconnects = 0, json_errors = 0;
    uint64_t max_frame = 0;
    uint64_t retry_at_ms = 0;
    uint32_t failures = 0;
    creality::State logical_state{};
    char skipped_key[32]{};
    char state[16] = "OFFLINE";
    char sub[48]{};
    const char *reason = "";
    Telemetry telemetry;
};

void run(void *);
Status snapshot();
}