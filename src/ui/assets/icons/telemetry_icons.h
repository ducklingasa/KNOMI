#pragma once

#include <lvgl.h>

extern "C" {
LV_IMG_DECLARE(knomi_nozzle_icon);
LV_IMG_DECLARE(knomi_bed_icon);
LV_IMG_DECLARE(knomi_chamber_icon);
LV_IMG_DECLARE(knomi_hourglass_icon);
LV_IMG_DECLARE(knomi_stopwatch_icon);
LV_IMG_DECLARE(knomi_runout_icon);
}

namespace printer_ui {
inline const auto &nozzle_icon = knomi_nozzle_icon;
inline const auto &bed_icon = knomi_bed_icon;
inline const auto &chamber_icon = knomi_chamber_icon;
inline const auto &hourglass_icon = knomi_hourglass_icon;
inline const auto &stopwatch_icon = knomi_stopwatch_icon;
inline const auto &runout_icon = knomi_runout_icon;
}