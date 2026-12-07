#pragma once

#include <stdint.h>

namespace printer_ui {
class PageRotation {
public:
    void reset(uint64_t now_ms)
    {
        resume_ms = now_ms;
        resume_slot = 0;
        held_slot = 0;
    }

    uint64_t slot(uint64_t now_ms, uint64_t interval_ms, bool advance)
    {
        const auto current = now_ms < resume_ms ? held_slot : resume_slot + (now_ms - resume_ms) / interval_ms;
        if (!advance) return current;
        held_slot = current + 1;
        resume_slot = held_slot + 1;
        resume_ms = now_ms + 30000;
        return held_slot;
    }

private:
    uint64_t resume_ms = 0;
    uint64_t resume_slot = 0;
    uint64_t held_slot = 0;
};
}