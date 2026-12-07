#pragma once

#include <stdint.h>
#include "printer_state.h"

namespace printer_ui {
class Transition {
public:
    creality::State update(creality::State next, uint64_t now)
    {
        using creality::State;
        if (next != pending) {
            pending = next;
            pending_at = now;
        }
        if (next == State::offline || next == State::error
            || (visible == State::not_ready && next == State::idle) || now - pending_at >= 700) {
            visible = next;
        }
        return visible;
    }

private:
    creality::State visible = creality::State::offline;
    creality::State pending = creality::State::offline;
    uint64_t pending_at = 0;
};
}