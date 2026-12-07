#pragma once

#include "config.h"

namespace settings {
enum class ReadStatus { found, missing, failed };
enum class LoadStatus { loaded, missing, invalid, incompatible, storage_error };
enum class CommitStatus { saved, invalid, conflict, storage_error };

class Backend {
public:
    virtual ~Backend() = default;
    virtual ReadStatus read(char *output, size_t capacity) = 0;
    virtual bool write(const char *encoded) = 0;
    virtual bool clear() = 0;
};

struct Snapshot {
    Values values;
    uint32_t revision = 1;
    bool wifi_password_set = false;
    bool ap_password_set = false;
};

struct Change {
    Config values;
    uint32_t expected_revision = 0;
    bool replace_wifi_password = false;
    bool replace_ap_password = false;
    bool factory_reset = false;
};

Result decode_change(std::string_view input, const Snapshot &base, Change &output);

struct CommitResult {
    CommitStatus status;
    const char *field = "";
};

class Store {
public:
    Store(Backend &backend, uint16_t device_suffix);
    LoadStatus load();
    Snapshot snapshot() const;
    const Config &owner_config() const { return current; }
    CommitResult apply(const Change &change);

private:
    Backend &backend;
    uint16_t device_suffix;
    Config current;
    uint32_t revision = 1;
};
}