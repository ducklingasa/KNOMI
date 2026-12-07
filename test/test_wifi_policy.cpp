#include "network/wifi_policy.h"

#include <stdio.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (false)

int main()
{
    using network::WifiState;
    network::WifiPolicy policy;
    policy.reset(false, 0);
    CHECK(!policy.update(false, 600000));
    CHECK(policy.current() == WifiState::ap_setup && policy.wants_ap());

    policy.reset(true, 1000);
    CHECK(!policy.update(false, 20999) && !policy.wants_ap());
    CHECK(!policy.update(false, 21000) && policy.current() == WifiState::ap_fallback);
    CHECK(!policy.update(false, 50999));
    CHECK(policy.update(false, 51000));
    CHECK(!policy.update(false, 51001));
    CHECK(!policy.update(true, 52000) && policy.wants_ap());
    CHECK(policy.update(false, 111999) && policy.wants_ap());
    CHECK(!policy.update(true, 112000));
    CHECK(!policy.update(true, 171999) && policy.wants_ap());
    CHECK(!policy.update(true, 172000) && policy.current() == WifiState::sta_connected);

    CHECK(!policy.update(false, 173000) && policy.current() == WifiState::sta_reconnecting);
    CHECK(!policy.update(false, 472999) && !policy.wants_ap());
    CHECK(!policy.update(false, 473000) && policy.wants_ap());
    CHECK(policy.update(false, 503000));

    policy.reset(true, 504000);
    CHECK(!policy.update(true, 524000) && policy.current() == WifiState::sta_connected);
    CHECK(!policy.update(false, 525000));
    CHECK(!policy.update(true, 526000) && policy.current() == WifiState::sta_connected);
}