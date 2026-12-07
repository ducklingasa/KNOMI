#pragma once

#include <stdint.h>

namespace network { struct DisplayWifiStatus; }
namespace settings { struct Values; }

namespace network_screen {
enum class ButtonAction { none, info, next_page };
enum class ResetFeedback { none, pending, saved, failed };
void update(const network::DisplayWifiStatus &wifi, const settings::Values &config, uint64_t now_ms,
			ButtonAction action, uint64_t hold_ms, ResetFeedback feedback);
}