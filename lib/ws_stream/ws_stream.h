#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace ws_stream {
inline constexpr size_t message_capacity = 4096;
struct Event {
    uint8_t opcode;
    std::string_view payload;
    uint64_t size;
    bool oversized;
};

class Reader {
public:
    void reset() { header_used = 0; header_size = 2; remaining = 0; message_opcode = 0; }
    uint64_t largest_frame() const { return max_frame; }

    template <typename Handler>
    bool feed(const uint8_t *input, size_t count, Handler handle)
    {
        while (count) {
            if (header_used < header_size) {
                header[header_used++] = *input++;
                --count;
                if (header_used == 2) {
                    const auto marker = header[1] & 127;
                    header_size = marker < 126 ? 2 : marker == 126 ? 4 : 10;
                    if ((header[0] & 0x70) || (header[1] & 0x80)) return false;
                    if ((header[0] & 8) && marker >= 126) return false;
                }
                if (header_used < header_size) continue;
                if (!start_frame()) return false;
            }
            const auto used = static_cast<size_t>(std::min<uint64_t>(remaining, count));
            if (used && opcode >= 8) {
                std::memcpy(control + control_used, input, used);
                control_used += used;
            } else if (used && message_opcode == 1 && message_used < sizeof(message)) {
                const auto keep = std::min(used, sizeof(message) - message_used);
                std::memcpy(message + message_used, input, keep);
                message_used += keep;
            }
            input += used;
            count -= used;
            remaining -= used;
            if (remaining) continue;
            header_used = 0;
            header_size = 2;
            if (opcode >= 8) {
                if (!handle(Event{opcode, {control, control_used}, control_used, false})) return false;
            } else if (final) {
                const Event event{message_opcode, {message, message_used}, message_size, message_size > sizeof(message)};
                message_opcode = 0;
                if (!handle(event)) return false;
            }
        }
        return true;
    }

private:
    bool start_frame()
    {
        opcode = header[0] & 15;
        final = (header[0] & 128) != 0;
        remaining = header[1] & 127;
        if (header_size > 2) {
            if (header_size == 10 && (header[2] & 128)) return false;
            remaining = 0;
            for (size_t index = 2; index < header_size; ++index) remaining = (remaining << 8) | header[index];
            if (remaining < (header_size == 4 ? 126u : 65536u)) return false;
        }
        max_frame = std::max(max_frame, remaining);
        if (opcode >= 8) {
            control_used = 0;
            return final && remaining <= 125 && ((opcode == 8 && remaining != 1) || opcode == 9 || opcode == 10);
        }
        if (opcode == 1 || opcode == 2) {
            if (message_opcode) return false;
            message_opcode = opcode;
            message_size = 0;
            message_used = 0;
        } else if (opcode != 0 || !message_opcode) {
            return false;
        }
        if (remaining > UINT64_MAX - message_size) return false;
        message_size += remaining;
        return true;
    }

    uint8_t header[10]{}, opcode = 0, message_opcode = 0;
    size_t header_used = 0, header_size = 2, message_used = 0, control_used = 0;
    uint64_t remaining = 0, message_size = 0, max_frame = 0;
    bool final = false;
    char message[message_capacity]{}, control[125]{};
};

inline size_t encode(uint8_t opcode, std::string_view payload, const uint8_t (&mask)[4], uint8_t (&output)[131])
{
    if (payload.size() > 125) return 0;
    output[0] = 0x80 | opcode;
    output[1] = static_cast<uint8_t>(0x80 | payload.size());
    std::memcpy(output + 2, mask, sizeof(mask));
    for (size_t index = 0; index < payload.size(); ++index) output[6 + index] = payload[index] ^ mask[index % 4];
    return 6 + payload.size();
}
}