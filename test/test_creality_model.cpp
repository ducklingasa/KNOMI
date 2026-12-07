#include "printer_model.h"
#include "ui/printer_transition.h"
#include "ui/page_rotation.h"
#include "ui/setup_hold.h"
#include "ui/print_duration.h"
#include "ui/print_result.h"
#include "ui/heater_fill.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
bool model_rules()
{
    using printer_ui::Heater;
    using creality::State;
    for (const char *step : {"step 1", "step 2", "step 4", "step 5", "step 30"}) {
        const auto operation = std::string(step) + "; Nozzle heating";
        if (printer_ui::display_heater(State::self_testing, Heater::nozzle, operation) != Heater::none) return false;
    }
    if (printer_ui::display_heater(State::self_testing, Heater::nozzle, "step 3; Nozzle heating") != Heater::nozzle
        || printer_ui::display_heater(State::self_testing, Heater::bed, "step 3; Bed heating") != Heater::nozzle
        || printer_ui::display_heater(State::self_testing, Heater::none, "step 3") != Heater::nozzle
        || printer_ui::display_heater(State::processing, Heater::nozzle, "Nozzle heating") != Heater::nozzle
        || printer_ui::display_heater(State::processing, Heater::nozzle, "Preparing") != Heater::nozzle
        || printer_ui::display_heater(State::processing, Heater::bed, "Preparing") != Heater::bed
        || printer_ui::display_heater(State::processing, Heater::none, "Preparing") != Heater::none
        || printer_ui::display_heater(State::paused, Heater::nozzle, "Pausing") != Heater::none) return false;
    if (printer_ui::selected_heater("step 2; Nozzle heating") != Heater::nozzle
        || printer_ui::selected_heater("Bed leveling; Bed heating") != Heater::bed
        || printer_ui::selected_heater("Bed leveling") != Heater::none
        || printer_ui::heater_fill(std::nullopt, 100) != 0 || printer_ui::heater_fill(50, 0) != 0
        || printer_ui::heater_fill(-1, 100) != 0 || printer_ui::heater_fill(50, 100) != 50
        || printer_ui::heater_fill(101, 100) != 100) return false;
    const std::pair<creality::Number, std::string_view> durations[] = {
        {std::nullopt, "--"}, {-1, "--"}, {0, "0s"}, {59, "59s"}, {60, "1m 00s"},
        {139, "2m 19s"}, {3599, "59m 59s"}, {3600, "1h 00m 00s"}, {3661, "1h 01m 01s"},
        {3599999, "999h 59m 59s"},
    };
    for (const auto &entry : durations) {
        char formatted[14];
        printer_ui::format_duration(formatted, sizeof(formatted), entry.first);
        if (formatted != entry.second) {
            std::cerr << "Expected duration " << entry.second << ", got " << formatted << '\n';
            return false;
        }
    }
    using creality::State;
    creality::PrinterModel manual;
    if (!manual.ingest(R"({"state":0,"nozzleTemp":23,"targetNozzleTemp":220,"bedTemp0":24,"targetBedTemp0":60})", 0)
        || manual.derived != State::idle
        || printer_ui::display_heater(manual.derived, manual.pending_heater, manual.sub) != Heater::nozzle
        || !manual.ingest(R"({"state":2,"nozzleTemp":220})", 100)
        || manual.derived != State::completed
        || printer_ui::display_heater(manual.derived, manual.pending_heater, manual.sub) != Heater::bed
        || !manual.ingest(R"({"state":0,"nozzleTemp":217,"bedTemp0":60})", 200)
        || manual.derived != State::completed || manual.pending_heater != Heater::none
        || !manual.ingest(R"({"targetNozzleTemp":230,"err":{"errcode":101}})", 300)
        || manual.pending_heater != Heater::nozzle
        || printer_ui::display_heater(manual.derived, manual.pending_heater, manual.sub) != Heater::none) return false;
    printer_ui::PrintResult result;
    using printer_ui::CompletionStage;
    if (result.update(State::completed, "part", 1000, 139, 2, 100) != State::completed
        || result.replay_completion(100)
        || result.completion_stage(1899) != CompletionStage::checkmark
        || result.update(State::completed, "part", 1000, 0, 2, 1900) != State::completed
        || result.completion_stage(1900) != CompletionStage::checkmark
        || result.completion_stage(9099) != CompletionStage::checkmark
        || result.completion_stage(9100) != CompletionStage::summary
        || !result.replay_completion(119000)
        || result.completion_stage(119000) != CompletionStage::checkmark
        || result.replay_completion(119001)
        || result.update(State::completed, "part", 1000, 0, 2, 120099) != State::completed
        || result.update(State::completed, "part", 1000, 0, 2, 120100) != State::idle
        || result.duration != 139 || std::string_view(result.name) != "part"
        || result.update(State::error, "part", 1000, 0, 2, 120101) != State::error
        || result.update(State::completed, "part", 1000, 0, 2, 120102) != State::idle
        || result.update(State::completed, "part", 2000, 45, 2, 120103) != State::completed
        || result.completion_stage(120103) != CompletionStage::checkmark
        || result.update(State::completed, "part", 2000, 45, 0, 999999) != State::completed
        || result.completion_stage(999999) != CompletionStage::summary
        || result.update(State::stopped, "part", 3000, 40, 2, 1000000) != State::stopped
        || result.replay_completion(1000000)
        || result.completion_stage(1000000) != CompletionStage::summary || result.progress) return false;
    result.update(State::printing, "part", 4000, 81, 2, 1000100, 57);
    if (result.update(State::stopped, "part", 4000, 81, 2, 1000200, 0) != State::stopped
        || result.progress != 57
        || result.update(State::stopped, "part", 4000, 0, 2, 1120200, 0) != State::idle
        || result.progress != 57) return false;
    result.update(State::printing, "part", 5000, 44, 2, 1120300, 22);
    result.update(State::stopped, "part", 6000, 0, 2, 1120400);
    if (result.progress) return false;
    creality::PrinterModel model;
    if (!model.ingest(R"({"connect":0,"state":0,"boxTemp":0,"nozzleTemp":"007"})", 0)
        || model.derived != State::not_ready || model.nozzle != 7 || model.chamber_present) return false;
    if (!model.ingest(R"({"connect":1,"boxTemp":27,"nozzleTemp":"","model":"F012","modelVersion":"printer sw ver:;DWIN sw ver:1.3.5.19;"})", 100)
        || model.derived != State::idle || model.nozzle || !model.chamber_present || model.chamber != 27
        || std::string_view(model.model) != "K2 Pro" || std::string_view(model.firmware) != "1.3.5.19") return false;
    if (!model.ingest(R"({"maxBoxTemp":0,"err":{"errcode":101,"key":104},"printFileName":"/printer/example.gcode","layer":null})", 200)
        || model.derived != State::error || model.chamber_present || model.layer || std::string_view(model.filename) != "example") return false;
    if (!model.ingest(R"({"state":5,"layer":"bad"})", 300) || model.derived != State::error
        || model.layer || !model.fresh(30299) || model.fresh(30300)) return false;
    if (!model.ingest(R"({"err": {}})", 400) || model.derived != State::paused) return false;
    creality::PrinterModel sensor;
    if (!sensor.ingest(R"({"connect":0,"materialDetector1":1,"model":"K1 Max"})", 0)
        || sensor.filament_out()
        || !sensor.ingest(R"({"connect":1})", 100) || !sensor.filament_out()
        || !sensor.ingest(R"({"materialDetector1":0})", 200) || sensor.filament_out()
        || !sensor.ingest(R"({"materialDetector1":"1"})", 300) || !sensor.filament_out()
        || !sensor.ingest(R"({"model":"F021"})", 400) || sensor.filament_out()) return false;

    printer_ui::Transition transition;
    return transition.update(State::not_ready, 0) == State::offline
        && transition.update(State::not_ready, 700) == State::not_ready
        && transition.update(State::idle, 701) == State::idle
        && transition.update(State::printing, 800) == State::idle
        && transition.update(State::printing, 1499) == State::idle
        && transition.update(State::printing, 1500) == State::printing
        && transition.update(State::error, 1501) == State::error
        && transition.update(State::paused, 1502) == State::error
        && transition.update(State::offline, 1503) == State::offline;
}

bool replay(const std::filesystem::path &path)
{
    auto expected_path = path;
    expected_path.replace_extension(".expected.txt");
    std::ifstream input(path), baseline(expected_path);
    if (!input || !baseline) return false;
    creality::PrinterModel model;
    std::ostringstream actual;
    std::string line, last;
    unsigned frame = 0, line_number = 0;
    auto emit = [&](const std::string &key) {
        if (key == last) return;
        if (!last.empty()) actual << " -> ";
        actual << '#' << frame << ':' << key;
        last = key;
    };
    while (std::getline(input, line)) {
        ++line_number;
        if (line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
        if (line.empty()) continue;
        JsonDocument event;
        if (const auto error = deserializeJson(event, line)) {
            std::cerr << path.filename() << ':' << line_number << ": " << error.c_str() << '\n';
            return false;
        }
        std::string_view type = event["type"] | "";
        if (type == "close") {
            if (!last.empty()) emit("OFFLINE");
            model.reset();
        } else if (type == "rx") {
            std::string_view body = event["data"] | "";
            const auto first = body.find_first_not_of(" \t\r\n");
            if (first == body.npos || body[first] != '{') continue;
            body = body.substr(first, body.find_last_not_of(" \t\r\n") - first + 1);
            ++frame;
            if (model.ingest(body, static_cast<uint64_t>(event["t"].as<double>()))) {
                std::string key = creality::state_name(model.derived);
                if (*model.sub) key += std::string("(") + model.sub + ')';
                emit(key);
            }
        }
    }
    std::string expected;
    std::getline(baseline, expected);
    if (!expected.empty() && expected.back() == '\r') expected.pop_back();
    if (expected == actual.str()) return true;
    std::cerr << path.filename() << "\nExpected: " << expected << "\nActual:   " << actual.str() << '\n';
    return false;
}
}

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    size_t count = 0;
    bool passed = model_rules();
    if (!passed) std::cerr << "Model rule or transition check failed\n";
    constexpr std::time_t clock = 1764662100;
    const auto finish = clock + 90;
    char eta[24], expected_eta[24];
    const auto *local = std::localtime(&finish);
    bool eta_ok = local && std::strftime(expected_eta, sizeof(expected_eta), "Done ~%H:%M", local);
    printer_ui::format_eta(eta, sizeof(eta), clock, 90);
    eta_ok = eta_ok && std::string_view(eta) == expected_eta;
    printer_ui::format_eta(eta, sizeof(eta), 1735689600, 90);
    eta_ok &= eta[0] == '\0';
    for (const auto remaining : {std::optional<double>{}, std::optional<double>{0},
                                std::optional<double>{-1}, std::optional<double>{3600000}}) {
        printer_ui::format_eta(eta, sizeof(eta), clock, remaining);
        eta_ok &= eta[0] == '\0';
    }
    if (!eta_ok) std::cerr << "Print ETA check failed\n";
    passed &= eta_ok;
    printer_ui::PageRotation rotation;
    rotation.reset(1000);
    bool rotation_ok = rotation.slot(8999, 8000, false) == 0;
    rotation_ok &= rotation.slot(9000, 8000, true) == 2;
    rotation_ok &= rotation.slot(38999, 8000, false) == 2;
    rotation_ok &= rotation.slot(39000, 8000, false) == 3;
    rotation_ok &= rotation.slot(47000, 8000, true) == 5;
    rotation_ok &= rotation.slot(48000, 8000, true) == 6;
    rotation_ok &= rotation.slot(77999, 8000, false) == 6;
    rotation_ok &= rotation.slot(78000, 8000, false) == 7;
    rotation.reset(79000);
    rotation_ok &= rotation.slot(79000, 8000, false) == 0;
    if (!rotation_ok) std::cerr << "Page rotation timing check failed\n";
    passed &= rotation_ok;
    network_screen::SetupHold hold;
    using network_screen::HoldAction;
    bool hold_ok = hold.update(true, 1000) == HoldAction::none;
    hold_ok &= hold.duration(2000) == network_screen::SetupHold::show_ms;
    hold_ok &= hold.update(false, 5999) == HoldAction::none;
    hold_ok &= hold.duration(5999) == 0;
    hold_ok &= hold.update(true, 7000) == HoldAction::none;
    hold_ok &= hold.update(true, 12000) == HoldAction::none;
    hold_ok &= hold.update(false, 12000) == HoldAction::toggle_setup;
    hold_ok &= hold.update(false, 12001) == HoldAction::none;
    hold_ok &= hold.update(true, 13000) == HoldAction::none;
    hold_ok &= hold.update(false, 27999) == HoldAction::toggle_setup;
    hold_ok &= hold.update(true, 30000) == HoldAction::none;
    hold_ok &= hold.update(false, 49999) == HoldAction::toggle_setup;
    hold_ok &= hold.update(true, 51000) == HoldAction::none;
    hold_ok &= hold.update(true, 71000) == HoldAction::none;
    hold_ok &= hold.update(false, 71000) == HoldAction::factory_reset;
    hold_ok &= hold.update(false, 71001) == HoldAction::none;
    if (!hold_ok) std::cerr << "Setup hold timing check failed\n";
    passed &= hold_ok;
    for (const auto &file : std::filesystem::directory_iterator(argv[1])) {
        if (file.path().extension() != ".jsonl") continue;
        passed = replay(file.path()) && passed;
        ++count;
    }
    std::cout << "Replayed " << count << " captures\n";
    return passed && count >= 14 ? 0 : 1;
}