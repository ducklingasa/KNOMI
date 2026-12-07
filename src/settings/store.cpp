#include "store.h"

#include <string.h>

settings::Store::Store(Backend &storage, uint16_t suffix)
    : backend(storage), device_suffix(suffix), current(defaults(suffix)) {}

settings::LoadStatus settings::Store::load()
{
    char encoded[encoded_capacity]{};
    ReadStatus status = backend.read(encoded, sizeof(encoded));
    if (status == ReadStatus::missing) return LoadStatus::missing;
    if (status == ReadStatus::failed) return LoadStatus::storage_error;
    const char *end = static_cast<const char *>(memchr(encoded, '\0', sizeof(encoded)));
    if (end == nullptr) return LoadStatus::invalid;
    Config candidate;
    Result result = decode(std::string_view(encoded, end - encoded), candidate);
    if (!result) return result.code == Code::unsupported_schema ? LoadStatus::incompatible : LoadStatus::invalid;
    current = candidate;
    return LoadStatus::loaded;
}

settings::Snapshot settings::Store::snapshot() const
{
    Snapshot result;
    result.values = static_cast<const Values &>(current);
    result.revision = revision;
    result.wifi_password_set = current.wifi_pass[0] != '\0';
    result.ap_password_set = current.ap_pass[0] != '\0';
    return result;
}

settings::CommitResult settings::Store::apply(const Change &change)
{
    if (change.expected_revision != revision) return {CommitStatus::conflict};
    Config candidate;
    if (change.factory_reset) {
        candidate = defaults(device_suffix);
    } else {
        candidate = change.values;
        if (!change.replace_wifi_password) memcpy(candidate.wifi_pass, current.wifi_pass, sizeof(candidate.wifi_pass));
        if (!change.replace_ap_password) memcpy(candidate.ap_pass, current.ap_pass, sizeof(candidate.ap_pass));
    }
    Result result = validate(candidate);
    if (!result) return {CommitStatus::invalid, result.field};
    if (change.factory_reset) {
        if (!backend.clear()) return {CommitStatus::storage_error};
    } else {
        char encoded[encoded_capacity];
        result = encode(candidate, encoded, sizeof(encoded));
        if (!result) return {CommitStatus::invalid, result.field};
        if (!backend.write(encoded)) return {CommitStatus::storage_error};
    }
    current = candidate;
    ++revision;
    if (revision == 0) revision = 1;
    return {CommitStatus::saved};
}