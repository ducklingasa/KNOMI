#include "network/captive_dns.h"

#include <stdio.h>

#define CHECK(condition) do { if (!(condition)) { fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (false)

int main()
{
    constexpr uint8_t query[] = {0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 5, 'k', 'n', 'o', 'm', 'i', 0, 0, 1, 0, 1};
    uint8_t packet[network::dns_packet_capacity + 1];
    memcpy(packet, query, sizeof(query));
    const size_t reply = network::captive_dns_reply(packet, sizeof(query));
    CHECK(reply == sizeof(query) + 16);
    CHECK(packet[0] == 0x12 && packet[1] == 0x34 && packet[2] == 0x81 && packet[7] == 1);
    constexpr uint8_t address[] = {192, 168, 4, 1};
    CHECK(memcmp(packet + reply - sizeof(address), address, sizeof(address)) == 0);
    CHECK(network::captive_dns_reply(packet, reply) == 0);

    memcpy(packet, query, sizeof(query));
    for (size_t length = 0; length < sizeof(query); ++length) {
        CHECK(network::captive_dns_reply(packet, length) == 0);
    }
    CHECK(network::captive_dns_reply(packet, sizeof(packet)) == 0);
    packet[12] = 0xC0;
    CHECK(network::captive_dns_reply(packet, sizeof(query)) == 0);

    memcpy(packet, query, sizeof(query));
    packet[20] = 28;
    CHECK(network::captive_dns_reply(packet, sizeof(query)) == sizeof(query));
    CHECK(packet[7] == 0);
}