#pragma once

#include <lvgl.h>
#include "printer_state.h"

namespace creality_client { struct Status; }

namespace printer_screen {
void reset();
void update(lv_obj_t *parent, creality::State state, const creality_client::Status &printer,
            uint8_t page_secs, uint16_t result_min, uint64_t now_ms, bool next_page);
}