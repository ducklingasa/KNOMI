#include "ws_stream.h"

#include <iostream>
#include <string>
#include <vector>

int main()
{
    ws_stream::Reader reader;
    std::vector<std::string> events;
    auto handle = [&](ws_stream::Event event) {
        events.push_back(event.oversized ? std::to_string(event.size) : std::string(event.payload));
        return true;
    };
    const uint8_t stream[] = {0x01, 2, 'h', 'e', 0x89, 1, 'p', 0x80, 3, 'l', 'l', 'o', 0x81, 0};
    for (const auto byte : stream) {
        if (!reader.feed(&byte, 1, handle)) return 1;
    }
    const uint8_t huge[] = {0x81, 127, 0, 0, 0, 0, 0, 1, 0x36, 0x67};
    std::vector<uint8_t> payload(79463, 'x');
    if (!reader.feed(huge, sizeof(huge), handle) || !reader.feed(payload.data(), payload.size(), handle)
        || !reader.feed(stream, sizeof(stream), handle)) return 2;
    if (events != std::vector<std::string>{"p", "hello", "", "79463", "p", "hello", ""}
        || reader.largest_frame() != 79463) return 3;
    const uint8_t invalid[][4] = {{0x81, 0x80}, {0x80, 0}, {0x09, 0}, {0x88, 1}, {0x81, 126, 0, 1}};
    for (const auto &frame : invalid) {
        reader.reset();
        if (reader.feed(frame, sizeof(frame), handle)) return 4;
    }
    const uint8_t mask[] = {1, 2, 3, 4};
    uint8_t output[131]{};
    if (ws_stream::encode(1, "ok", mask, output) != 8 || output[0] != 0x81 || output[1] != 0x82
        || output[6] != ('o' ^ 1) || output[7] != ('k' ^ 2)) return 5;
    std::cout << "Split, fragmented, control, oversized, invalid, and masked frames verified\n";
}