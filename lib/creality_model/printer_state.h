#pragma once

namespace creality {
enum class State { offline, not_ready, idle, processing, self_testing, printing, paused, completed, stopped, error };
enum class Heater { none, nozzle, bed };
}