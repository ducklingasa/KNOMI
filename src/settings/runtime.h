#pragma once

#include "store.h"

namespace settings {
enum class SubmitStatus { queued, invalid, conflict, busy, not_ready };

struct SubmitResult {
    SubmitStatus status;
    const char *field = "";
};

using CommitCallback = void (*)(uint32_t request_id, CommitResult result);

bool initialize_runtime(uint16_t device_suffix);
bool initialize_owner();
bool wait_ready();
void process_changes();
Snapshot snapshot();
SubmitResult submit(const Change &change, CommitCallback callback = nullptr, uint32_t request_id = 0);
}