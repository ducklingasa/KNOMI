#pragma once

#include <stdint.h>

namespace network {
enum class WifiState { ap_setup, sta_connecting, sta_connected, sta_reconnecting, ap_fallback };

class WifiPolicy {
public:
    void reset(bool configured, uint64_t now)
    {
        state = configured ? WifiState::sta_connecting : WifiState::ap_setup;
        changed_at = now;
        last_attempt = now;
        recovering = false;
    }

    bool update(bool online, uint64_t now)
    {
        switch (state) {
        case WifiState::ap_setup:
            break;
        case WifiState::sta_connecting:
            if (online) enter(WifiState::sta_connected, now);
            else if (now - changed_at >= 20000) enter(WifiState::ap_fallback, now);
            break;
        case WifiState::sta_connected:
            if (!online) enter(WifiState::sta_reconnecting, now);
            break;
        case WifiState::sta_reconnecting:
            if (online) enter(WifiState::sta_connected, now);
            else if (now - changed_at >= 300000) enter(WifiState::ap_fallback, now);
            break;
        case WifiState::ap_fallback:
            if (online) {
                if (!recovering) changed_at = now;
                recovering = true;
                if (now - changed_at >= 60000) enter(WifiState::sta_connected, now);
            } else {
                recovering = false;
                if (now - last_attempt >= 30000) {
                    last_attempt = now;
                    return true;
                }
            }
            break;
        }
        return false;
    }

    WifiState current() const { return state; }
    bool wants_ap() const { return state == WifiState::ap_setup || state == WifiState::ap_fallback; }

private:
    void enter(WifiState next, uint64_t now)
    {
        state = next;
        changed_at = now;
        if (next == WifiState::ap_fallback) last_attempt = now;
    }

    WifiState state = WifiState::ap_setup;
    uint64_t changed_at = 0;
    uint64_t last_attempt = 0;
    bool recovering = false;
};
}