#pragma once

#include <optional>
#include <string_view>
#include "printer_state.h"

namespace printer_ui {
using creality::Heater;

inline Heater selected_heater(std::string_view operation)
{
    if (operation.find("Nozzle heating") != operation.npos) return Heater::nozzle;
    if (operation.find("Bed heating") != operation.npos) return Heater::bed;
    return Heater::none;
}

inline int heater_fill(std::optional<double> actual, std::optional<double> target)
{
    if (!actual || !target || !(*actual > 0) || !(*target > 0)) return 0;
    if (*actual >= *target) return 100;
    return static_cast<int>(*actual / *target * 100);
}

inline Heater display_heater(creality::State state, Heater pending, std::string_view operation)
{
    using creality::State;
    switch (state) {
    case State::idle:
    case State::completed:
    case State::stopped:
        return pending;
    case State::processing:
        return operation == "Preparing" ? pending : selected_heater(operation);
    case State::self_testing:
        return operation.substr(0, operation.find(';')) == "step 3" ? Heater::nozzle : Heater::none;
    default:
        return Heater::none;
    }
}
}