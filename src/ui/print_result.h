#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string_view>

#include "printer_state.h"

namespace printer_ui {
enum class CompletionStage { checkmark, summary };
inline constexpr uint32_t checkmark_loop_ms = 1800;

class PrintResult {
public:
    creality::State update(creality::State state, const char *filename, std::optional<double> started,
                           std::optional<double> elapsed, uint16_t minutes, uint64_t now,
                           std::optional<double> reported_progress = std::nullopt)
    {
        using creality::State;
        if (state == State::printing || state == State::paused) {
            if (started != active_start || std::string_view(filename) != active_name) {
                active_progress.reset();
                active_start = started;
                std::strncpy(active_name, filename, sizeof(active_name) - 1);
            }
            if (reported_progress) active_progress = reported_progress;
        }
        if (state != State::completed && state != State::stopped) return state;
        if (state != outcome || started != job_start || std::strcmp(filename, name) != 0) {
            outcome = state;
            job_start = started;
            since = now;
            animation_since = now;
            std::strncpy(name, filename, sizeof(name) - 1);
            duration = elapsed;
            progress.reset();
            if (state == State::stopped) {
                if (active_progress && started == active_start && std::string_view(filename) == active_name
                    && (!reported_progress || *reported_progress == 0)) reported_progress = active_progress;
                if (reported_progress) progress = std::clamp(*reported_progress, 0.0, 100.0);
            }
            active_progress.reset();
        } else if (elapsed && *elapsed > 0) {
            duration = elapsed;
        }
        return minutes && now - since >= uint64_t{minutes} * 60000 ? State::idle : state;
    }

    CompletionStage completion_stage(uint64_t now) const
    {
        if (outcome != creality::State::completed) return CompletionStage::summary;
        constexpr uint64_t checkmark_loops = 5;
        const auto age = now - animation_since;
        if (age < checkmark_loop_ms * checkmark_loops) return CompletionStage::checkmark;
        return CompletionStage::summary;
    }

    bool replay_completion(uint64_t now)
    {
        if (outcome != creality::State::completed || completion_stage(now) != CompletionStage::summary) return false;
        animation_since = now;
        return true;
    }

    creality::State outcome = creality::State::offline;
    char name[64]{};
    std::optional<double> duration;
    std::optional<double> progress;

private:
    uint64_t since = 0;
    uint64_t animation_since = 0;
    std::optional<double> job_start;
    char active_name[64]{};
    std::optional<double> active_start, active_progress;
};
}