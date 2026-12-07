#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace network {
constexpr size_t dns_packet_capacity = 512;

inline size_t captive_dns_reply(uint8_t *packet, size_t length)
{
    constexpr size_t header_size = 12;
    if (length <= header_size || length > dns_packet_capacity || (packet[2] & 0xFE) != 0
        || packet[4] != 0 || packet[5] != 1) return 0;

    size_t cursor = header_size;
    while (cursor < length) {
        const uint8_t label_length = packet[cursor++];
        if (label_length == 0) break;
        if (label_length > 63 || label_length >= length - cursor || cursor + label_length > 254 + header_size) return 0;
        cursor += label_length;
    }
    if (length - cursor < 4) return 0;
    const bool answer = packet[cursor] == 0 && (packet[cursor + 1] == 1 || packet[cursor + 1] == 255)
        && packet[cursor + 2] == 0 && packet[cursor + 3] == 1;
    cursor += 4;
    constexpr uint8_t record[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 0, 0, 4, 192, 168, 4, 1};
    if (cursor + sizeof(record) > dns_packet_capacity) return 0;

    packet[2] |= 0x80;
    packet[3] = 0;
    memset(packet + 6, 0, 6);
    if (answer) {
        packet[7] = 1;
        memcpy(packet + cursor, record, sizeof(record));
        cursor += sizeof(record);
    }
    return cursor;
}
}