#include "settings/config.h"

#include <ArduinoJson.h>
#include <stdio.h>
#include <string.h>
#include <string>

static unsigned checks = 0;

#define CHECK(expression) do { ++checks; if (!(expression)) { fprintf(stderr, "Settings check failed at line %d\n", __LINE__); return 1; } } while (false)

int main()
{
    settings::Config config = settings::defaults(0x12AB);
    CHECK(settings::validate(config));
    CHECK(strcmp(config.hostname, "knomi-12AB") == 0);
    CHECK(strcmp(config.ap_ssid, "KNOMI-12AB") == 0);
    char encoded[settings::encoded_capacity];
    CHECK(settings::encode(config, encoded, sizeof(encoded)));
    settings::Config loaded;
    CHECK(settings::decode(encoded, loaded));
    CHECK(strcmp(loaded.hostname, config.hostname) == 0 && loaded.printer_port == 9999);

    for (unsigned value = 0; value < 256; ++value) {
        config.rotation = value;
        CHECK(static_cast<bool>(settings::validate(config)) == (value < 4));
    }
    config = settings::defaults(1);
    for (unsigned value = 0; value < 256; ++value) {
        config.page_secs = value;
        CHECK(static_cast<bool>(settings::validate(config)) == (value >= 3 && value <= 60));
    }
    config = settings::defaults(1);
    config.result_min = 1440;
    CHECK(settings::validate(config));
    config.result_min = 1441;
    CHECK(!settings::validate(config));
    config.result_min = 0;
    config.printer_port = 0;
    CHECK(!settings::validate(config));
    config.printer_port = 65535;
    CHECK(settings::validate(config));

    const char *valid_hosts[] = {"", "192.168.0.55", "printer", "printer.local", "k1-max.example"};
    const char *invalid_hosts[] = {"http://printer", "printer:9999", "192.168.0.256", "127.1", "-printer", "printer-", "printer..local", "printer.local.", "printer/name"};
    for (const char *host : valid_hosts) {
        strcpy(config.printer_host, host);
        CHECK(settings::validate(config));
    }
    for (const char *host : invalid_hosts) {
        strcpy(config.printer_host, host);
        CHECK(!settings::validate(config));
    }
    config = settings::defaults(1);
    const char *valid_zones[] = {"UTC0", "CET-1CEST,M3.5.0,M10.5.0/3", "EST5EDT,M3.2.0/2,M11.1.0/2", "<+03>-3", "ABC0DEF,J1/0,365/24", "UTC0junk"};
    const char *invalid_zones[] = {"", "UTC", "UTC25", "UTC0junk!", "UTC0DST,M13.1.0,M10.1.0", "UTC0DST,J0,J365", "UTC0DST,M3.5.0/2:60,M10.5.0", "UTC0DST,M3.5.0", "UTC0;restart"};
    for (const char *zone : valid_zones) {
        strcpy(config.tz, zone);
        CHECK(settings::validate(config));
    }
    for (const char *zone : invalid_zones) {
        strcpy(config.tz, zone);
        CHECK(!settings::validate(config));
    }
    config = settings::defaults(1);
    strcpy(config.wifi_pass, "short");
    CHECK(!settings::validate(config));
    strcpy(config.wifi_pass, "test-passphrase");
    strcpy(config.ap_pass, "test-ap-pass");
    memset(config.wifi_ssid, 'S', sizeof(config.wifi_ssid) - 1);
    CHECK(settings::validate(config));
    CHECK(settings::encode(config, encoded, sizeof(encoded)));
    CHECK(settings::decode(encoded, loaded));
    CHECK(strcmp(loaded.wifi_pass, config.wifi_pass) == 0);
    CHECK(strcmp(loaded.ap_pass, config.ap_pass) == 0);
    memset(config.wifi_pass, 'A', 64);
    config.wifi_pass[64] = '\0';
    CHECK(settings::validate(config));
    config.wifi_pass[5] = 'Z';
    CHECK(!settings::validate(config));
    config = settings::defaults(1);
    memset(config.hostname, 'A', sizeof(config.hostname));
    CHECK(!settings::validate(config));
    config = settings::defaults(1);
    strcpy(config.wifi_ssid, "bad\nssid");
    CHECK(!settings::validate(config));
    config = settings::defaults(1);
    char tiny[] = "sentinel";
    CHECK(!settings::encode(config, tiny, 2));
    CHECK(strcmp(tiny, "sentinel") == 0);

    CHECK(settings::encode(config, encoded, sizeof(encoded)));
    std::string valid = encoded;
    CHECK(settings::decode(valid + " \n", loaded));
    CHECK(!settings::decode(valid + "junk", loaded));
    CHECK(!settings::decode(valid + "{}", loaded));
    CHECK(!settings::decode("[]", loaded));
    CHECK(!settings::decode("{", loaded));
    const char *fields[] = {"schema", "wifi_ssid", "wifi_pass", "hostname", "printer_host", "printer_port", "ap_ssid", "ap_pass", "rotation", "page_secs", "result_min", "tz"};
    for (const char *field : fields) {
        JsonDocument document;
        CHECK(!deserializeJson(document, valid));
        document.remove(field);
        std::string corrupted;
        serializeJson(document, corrupted);
        loaded = settings::defaults(0xBEEF);
        CHECK(!settings::decode(corrupted, loaded));
        CHECK(strcmp(loaded.hostname, "knomi-BEEF") == 0);
    }
    for (const char *value : {"true", "3.5", "\"2\"", "-1", "256"}) {
        JsonDocument document;
        CHECK(!deserializeJson(document, valid));
        JsonDocument replacement;
        CHECK(!deserializeJson(replacement, value));
        document["rotation"] = replacement.as<JsonVariant>();
        std::string corrupted;
        serializeJson(document, corrupted);
        CHECK(!settings::decode(corrupted, loaded));
    }
    JsonDocument document;
    CHECK(!deserializeJson(document, valid));
    document["schema"] = 2;
    std::string future;
    serializeJson(document, future);
    CHECK(settings::decode(future, loaded).code == settings::Code::unsupported_schema);
    std::string embedded = valid;
    size_t start = embedded.find("knomi-0001");
    CHECK(start != std::string::npos);
    embedded.replace(start, strlen("knomi-0001"), "knomi\\u0000bad");
    CHECK(!settings::decode(embedded, loaded));
    printf("PASS: %u settings validation, storage-codec and rejection checks\n", checks);
    return 0;
}