#pragma once

#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string_view>

#include "printer_state.h"

namespace creality {
constexpr size_t max_message = 4096;
using Number = std::optional<double>;

inline Number coerce_number(JsonVariantConst value)
{
    double number;
    if (value.is<const char *>()) {
        const char *text = value.as<const char *>();
        char *end;
        number = std::strtod(text, &end);
        if (end == text) return {};
        while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
        if (*end) return {};
    } else if (value.is<double>() && !value.is<bool>()) {
        number = value.as<double>();
    } else {
        return {};
    }
    return std::isfinite(number) ? Number{number} : Number{};
}

inline const char *state_name(State state)
{
    constexpr const char *names[] = {"OFFLINE", "NOT_READY", "IDLE", "PROCESSING", "SELF_TESTING",
                                     "PRINTING", "PAUSED", "COMPLETED", "STOPPED", "ERROR"};
    return names[static_cast<unsigned>(state)];
}

struct PrinterModel {
    Number connect, state, device_state, self_test, progress, layer, total_layer, start_time;
    Number nozzle, nozzle_target, bed, bed_target, chamber, chamber_max, chamber_target;
    Number remaining, elapsed, fan, speed, error_code, error_key, filament_sensor;
    char filename[64]{}, model[32]{}, hostname[64]{}, firmware[32]{}, offered_version[32]{}, leveling[32]{};
    bool chamber_present = false;
    State derived = State::offline;
    creality::Heater pending_heater = creality::Heater::none;
    char sub[48]{};
    uint64_t updated_ms = 0;

    void reset() { *this = {}; }
    bool fresh(uint64_t now) const { return derived != State::offline && now - updated_ms < 30000; }
    // materialDetector1 is 1 with no filament at the sensor; verified on the K1 Max only.
    bool filament_out() const
    {
        return connect == 1 && filament_sensor == 1 && std::string_view(model).substr(0, 2) == "K1";
    }

    bool ingest(std::string_view text, uint64_t now)
    {
        if (text.size() > max_message) return false;
        JsonDocument doc;
        if (deserializeJson(doc, text.data(), text.size()) || !doc.is<JsonObjectConst>()) return false;
        auto object = doc.as<JsonObjectConst>();
        if (!object["ModeCode"].isUnbound()) return false;
        merge(object, now);
        return true;
    }

    void merge(JsonObjectConst object, uint64_t now)
    {
        const std::pair<const char *, Number PrinterModel::*> fields[] = {
            {"connect", &PrinterModel::connect}, {"state", &PrinterModel::state},
            {"deviceState", &PrinterModel::device_state}, {"withSelfTest", &PrinterModel::self_test},
            {"printProgress", &PrinterModel::progress}, {"layer", &PrinterModel::layer},
            {"TotalLayer", &PrinterModel::total_layer}, {"printStartTime", &PrinterModel::start_time},
            {"nozzleTemp", &PrinterModel::nozzle}, {"targetNozzleTemp", &PrinterModel::nozzle_target},
            {"bedTemp0", &PrinterModel::bed}, {"targetBedTemp0", &PrinterModel::bed_target},
            {"boxTemp", &PrinterModel::chamber}, {"maxBoxTemp", &PrinterModel::chamber_max},
            {"targetBoxTemp", &PrinterModel::chamber_target}, {"printLeftTime", &PrinterModel::remaining},
            {"printJobTime", &PrinterModel::elapsed}, {"modelFanPct", &PrinterModel::fan},
            {"curFeedratePct", &PrinterModel::speed}, {"materialDetector1", &PrinterModel::filament_sensor},
        };
        for (const auto &field : fields) {
            auto value = object[field.first];
            if (!value.isUnbound()) this->*field.second = coerce_number(value);
        }
        if (!object["maxBoxTemp"].isUnbound()) chamber_max_seen = true;
        if (connect == 1 && !object["boxTemp"].isUnbound()) chamber_seen_ready = true;
        chamber_present = connect != 0 && (chamber_max_seen ? chamber_max.value_or(0) > 0 : chamber_seen_ready);
        if (!object["err"].isUnbound()) {
            error_code = coerce_number(object["err"]["errcode"]);
            error_key = coerce_number(object["err"]["key"]);
        }
        if (!object["printFileName"].isUnbound()) {
            std::string_view path = object["printFileName"] | "";
            const auto separator = path.find_last_of("/\\");
            auto basename = separator == path.npos ? path : path.substr(separator + 1);
            if (basename.size() >= 6 && basename.substr(basename.size() - 6) == ".gcode") {
                basename.remove_suffix(6);
            }
            copy(filename, basename);
            path_id = 2166136261u;
            for (unsigned char byte : path) path_id = (path_id ^ byte) * 16777619u;
            has_path = !path.empty();
        }
        if (!object["model"].isUnbound()) {
            std::string_view name = object["model"] | "";
            copy(model, name == "F021" ? "K2" : name == "F012" ? "K2 Pro" : name == "F008" ? "K2 Plus" : name);
        }
        if (!object["hostname"].isUnbound()) copy(hostname, object["hostname"] | "");
        if (!object["autoLevelResult"].isUnbound()) copy(leveling, object["autoLevelResult"] | "");
        if (!object["linuxOtaInfo"].isUnbound()) copy(offered_version, object["linuxOtaInfo"]["version"] | "");
        if (!object["modelVersion"].isUnbound()) {
            const std::string_view versions = object["modelVersion"] | "";
            auto version = version_field(versions, "printer sw ver:");
            if (version.empty()) version = version_field(versions, "DWIN sw ver:");
            copy(firmware, version);
        }
        updated_ms = now;
        derived = derive();
    }

private:
    struct Heater {
        Number target;
        bool reached = false;
        bool update(Number actual, Number next)
        {
            if (!next || *next <= 0) { *this = {}; return false; }
            if (target != next) reached = false;
            target = next;
            if (actual && *actual >= *next) reached = true;
            return actual && !reached;
        }
    } nozzle_heat, bed_heat;
    bool chamber_max_seen = false, chamber_seen_ready = false, has_path = false, has_job = false;
    uint32_t path_id = 0, job_path_id = 0;
    Number job_start;
    State result = State::offline, transition = State::offline;

    template <size_t Capacity>
    static void copy(char (&out)[Capacity], std::string_view text)
    {
        auto count = text.size() < Capacity ? text.size() : Capacity - 1;
        while (count && count < text.size() && (static_cast<unsigned char>(text[count]) & 0xC0) == 0x80) --count;
        if (count) std::memcpy(out, text.data(), count);
        out[count] = '\0';
    }

    static std::string_view version_field(std::string_view text, std::string_view key)
    {
        while (!text.empty()) {
            const auto end = text.find(';');
            const auto field = text.substr(0, end);
            if (field.substr(0, key.size()) == key) return field.substr(key.size());
            if (end == text.npos) break;
            text.remove_prefix(end + 1);
        }
        return {};
    }

    void label(const char *text, const char *heat = "")
    {
        std::snprintf(sub, sizeof(sub), "%s%s%s", text, *text && *heat ? "; " : "", heat);
    }

    State derive()
    {
        if (has_path && (!has_job || path_id != job_path_id || start_time != job_start)) {
            if (has_job) { result = State::offline; nozzle_heat = {}; bed_heat = {}; }
            has_job = true;
            job_path_id = path_id;
            job_start = start_time;
        }
        sub[0] = '\0';
        pending_heater = creality::Heater::none;
        if (state != 0) transition = State::offline;
        if (connect == 0) return State::not_ready;
        const bool nozzle_pending = nozzle_heat.update(nozzle, nozzle_target);
        const bool bed_pending = bed_heat.update(bed, bed_target);
        pending_heater = nozzle_pending ? creality::Heater::nozzle
                        : bed_pending ? creality::Heater::bed : creality::Heater::none;
        const char *heat = nozzle_pending ? "Nozzle heating" : bed_pending ? "Bed heating" : "";
        if (error_code.value_or(0) != 0) return State::error;
        const bool busy = derived == State::printing || derived == State::paused
                       || derived == State::processing || derived == State::self_testing;
        const auto device = device_state.value_or(0);
        if (state == 1) {
            if (self_test && *self_test >= 1 && *self_test <= 99) {
                char step[16];
                std::snprintf(step, sizeof(step), "step %u", static_cast<unsigned>(*self_test));
                label(step, heat);
                return State::self_testing;
            }
            result = State::offline;
            if (layer.value_or(0) == 0 && progress.value_or(0) == 0) {
                label(*heat ? heat : "Preparing");
                return State::processing;
            }
            label(heat);
            return State::printing;
        }
        if (state == 5 || state == 6) {
            result = State::offline;
            if (state == 6) label("Pausing");
            return State::paused;
        }
        if (state == 2) return result = State::completed;
        if (state == 3 || state == 4) {
            if (busy || result == State::stopped) return result = State::stopped;
            return State::idle;
        }
        if (state == 7 || state == 8) {
            label(state == 7 ? "Stopping" : "Resuming", state == 8 ? heat : "");
            return State::processing;
        }
        if (state == 0 && (device == 3 || device == 4 || device == 7)) {
            result = State::offline;
            label(device == 3 ? "Bed leveling" : device == 4 ? "Input shaping" : "Homing", heat);
            return State::processing;
        }
        if (result != State::offline) return result;
        if (has_path && progress.value_or(0) < 100) {
            if (device == 1 && (transition != State::offline || busy)) {
                if (transition == State::offline) transition = derived == State::paused ? State::paused : State::printing;
                label(transition == State::paused ? "Resuming" : "Pausing/stopping");
                return transition == State::paused ? State::processing : State::printing;
            }
            if (device == 0 && layer.value_or(0) == 0 && total_layer.value_or(0) == 0 && busy) {
                return result = State::stopped;
            }
        }
        if (device == 7 || device == 3) {
            label(device == 7 ? "Homing" : "Bed leveling");
            return State::processing;
        }
        label(heat);
        return State::idle;
    }
};
}