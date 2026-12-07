#pragma once

#include "wifi_policy.h"

namespace settings { struct Config; }

namespace network {
struct DisplayWifiStatus {
	WifiState state = WifiState::ap_setup;
	uint64_t changed_at_ms = 0;
	uint32_t sta_ip = 0;
	bool ap_active = false;
	bool manual_setup = false;
	bool mdns_active = false;
	char ap_ssid[33]{};
	char ap_password[64]{};
	char wifi_ssid[33]{};
	char hostname[32]{};
};

void configure_wifi(const settings::Config &config);
void request_setup();
void poll_wifi();
const char *wifi_mode();
DisplayWifiStatus display_wifi_status();
}