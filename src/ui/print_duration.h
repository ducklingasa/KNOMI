#pragma once

#include <cmath>
#include <cstdio>
#include <ctime>
#include <limits>
#include <optional>

namespace printer_ui {
inline void format_eta(char *out, size_t capacity, std::time_t now, std::optional<double> remaining)
{
    if (!capacity) return;
    out[0] = '\0';
    if (now <= 1735689600 || !remaining || !std::isfinite(*remaining) || *remaining < 1
        || *remaining >= 3600000 || *remaining > std::difftime(std::numeric_limits<std::time_t>::max(), now)) return;
    const auto finish = now + static_cast<std::time_t>(*remaining);
    const auto *local = std::localtime(&finish);
    if (!local || !std::strftime(out, capacity, "Done ~%H:%M", local)) out[0] = '\0';
}

inline void format_duration(char *out, size_t capacity, std::optional<double> value)
{
    if (!value || !std::isfinite(*value) || *value < 0 || *value >= 3600000) {
        std::snprintf(out, capacity, "--");
        return;
    }
    const auto seconds = static_cast<unsigned long>(*value);
    if (seconds >= 3600) {
        std::snprintf(out, capacity, "%luh %02lum %02lus", seconds / 3600, seconds / 60 % 60, seconds % 60);
    } else if (seconds >= 60) {
        std::snprintf(out, capacity, "%lum %02lus", seconds / 60, seconds % 60);
    } else {
        std::snprintf(out, capacity, "%lus", seconds);
    }
}
}