#include "settings/store.h"

#include <stdio.h>
#include <string.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (false)

int main()
{
    settings::Snapshot base{settings::defaults(0x1234), 7, true, true};
    settings::Change change;
    CHECK(settings::decode_change(R"({"revision":7,"wifi_ssid":"Example","rotation":2})", base, change));
    CHECK(change.expected_revision == 7 && change.values.rotation == 2);
    CHECK(strcmp(change.values.wifi_ssid, "Example") == 0);
    CHECK(strcmp(change.values.ap_ssid, "KNOMI-1234") == 0);
    CHECK(!change.replace_wifi_password && !change.replace_ap_password);
    CHECK(settings::decode_change(R"({"revision":7,"wifi_pass":""})", base, change));
    CHECK(change.replace_wifi_password && !change.replace_ap_password && change.values.wifi_pass[0] == 0);
    for (const char *input : {R"({"revision":7,"wifi_pass":null})", R"({"revision":7,"wifi_pass":"abcdefghi\u0000"})",
                             R"({"revision":7,"rotation":256})", R"({"revision":7,"rotation":-256})",
                             R"({"revision":7,"rotation":"2"})", R"({"revision":7,"factory_reset":true})",
                             R"({"revision":7,"rotation":2} xyz)", R"({"rotation":2})"}) {
        CHECK(!settings::decode_change(input, base, change));
        CHECK(change.replace_wifi_password && change.expected_revision == 7);
    }
}