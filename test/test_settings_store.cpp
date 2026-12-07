#include "settings/store.h"

#include <stdio.h>
#include <string.h>
#include <string>
#include <type_traits>

class MemoryBackend : public settings::Backend {
public:
    std::string data;
    bool fail = false;
    unsigned writes = 0;
    unsigned clears = 0;

    settings::ReadStatus read(char *output, size_t capacity) override
    {
        if (fail || data.size() >= capacity) return settings::ReadStatus::failed;
        if (data.empty()) return settings::ReadStatus::missing;
        memcpy(output, data.c_str(), data.size() + 1);
        return settings::ReadStatus::found;
    }
    bool write(const char *encoded) override
    {
        ++writes;
        if (fail) return false;
        data = encoded;
        return true;
    }
    bool clear() override
    {
        ++clears;
        if (fail) return false;
        data.clear();
        return true;
    }
};

template<class Value, class = void>
struct has_password : std::false_type {};
template<class Value>
struct has_password<Value, std::void_t<decltype(Value::wifi_pass)>> : std::true_type {};
static_assert(!has_password<settings::Values>::value, "Public values must not contain passwords");

#define CHECK(expression) do { if (!(expression)) { fprintf(stderr, "Store check failed at line %d\n", __LINE__); return 1; } } while (false)

int main()
{
    MemoryBackend backend;
    settings::Store store(backend, 0x1234);
    CHECK(store.load() == settings::LoadStatus::missing);
    CHECK(backend.writes == 0);
    settings::Change change;
    static_cast<settings::Values &>(change.values) = store.snapshot().values;
    change.expected_revision = 1;
    change.values.rotation = 2;
    change.replace_wifi_password = true;
    strcpy(change.values.wifi_pass, "test-storage-secret");
    CHECK(store.apply(change).status == settings::CommitStatus::saved);
    CHECK(store.snapshot().revision == 2 && store.snapshot().values.rotation == 2);
    CHECK(store.snapshot().wifi_password_set);
    CHECK(store.apply(change).status == settings::CommitStatus::conflict);
    CHECK(backend.writes == 1);

    settings::Store restored(backend, 0x1234);
    CHECK(restored.load() == settings::LoadStatus::loaded);
    CHECK(restored.snapshot().values.rotation == 2 && restored.snapshot().wifi_password_set);
    static_cast<settings::Values &>(change.values) = store.snapshot().values;
    change.expected_revision = 2;
    change.replace_wifi_password = false;
    memset(change.values.wifi_pass, 0, sizeof(change.values.wifi_pass));
    change.values.page_secs = 12;
    CHECK(store.apply(change).status == settings::CommitStatus::saved);
    settings::Config stored;
    CHECK(settings::decode(backend.data, stored));
    CHECK(strcmp(stored.wifi_pass, "test-storage-secret") == 0);

    change.expected_revision = store.snapshot().revision;
    change.values.rotation = 4;
    unsigned writes = backend.writes;
    CHECK(store.apply(change).status == settings::CommitStatus::invalid);
    CHECK(backend.writes == writes && store.snapshot().revision == change.expected_revision);
    change.values.rotation = 1;
    backend.fail = true;
    CHECK(store.apply(change).status == settings::CommitStatus::storage_error);
    CHECK(store.snapshot().values.rotation == 2 && store.snapshot().revision == change.expected_revision);
    change.factory_reset = true;
    CHECK(store.apply(change).status == settings::CommitStatus::storage_error);
    CHECK(store.snapshot().wifi_password_set);
    backend.fail = false;
    CHECK(store.apply(change).status == settings::CommitStatus::saved);
    CHECK(backend.data.empty() && !store.snapshot().wifi_password_set);
    CHECK(store.snapshot().values.rotation == 0 && store.snapshot().values.page_secs == 6);

    backend.data = "{invalid";
    settings::Store corrupted(backend, 0xBEEF);
    CHECK(corrupted.load() == settings::LoadStatus::invalid);
    CHECK(strcmp(corrupted.snapshot().values.hostname, "knomi-BEEF") == 0);
    CHECK(backend.data == "{invalid");
    backend.data = "{\"schema\":2}";
    CHECK(corrupted.load() == settings::LoadStatus::incompatible);
    CHECK(!backend.data.empty());
    backend.fail = true;
    CHECK(corrupted.load() == settings::LoadStatus::storage_error);
    puts("PASS: missing/load/save/reboot, secret-free snapshots, preserved passwords, stale revisions, invalid changes, write/reset failures and non-destructive corrupt/schema fallback");
    return 0;
}