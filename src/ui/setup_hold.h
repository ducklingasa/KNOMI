#pragma once

#include <stdint.h>

namespace network_screen {
enum class HoldAction { none, toggle_setup, factory_reset };

class SetupHold {
public:
    static constexpr uint64_t ready_ms = 5000;
    static constexpr uint64_t reset_ms = ready_ms + 15000;
    static constexpr uint64_t show_ms = 1000;

    HoldAction update(bool pressed, uint64_t now_ms)
    {
        if (pressed && !holding) started = now_ms;
        const auto released_ms = !pressed ? duration(now_ms) : 0;
        holding = pressed;
        if (released_ms >= reset_ms) return HoldAction::factory_reset;
        if (released_ms >= ready_ms) return HoldAction::toggle_setup;
        return HoldAction::none;
    }

    uint64_t duration(uint64_t now_ms) const { return holding ? now_ms - started : 0; }

private:
    bool holding = false;
    uint64_t started = 0;
};
}