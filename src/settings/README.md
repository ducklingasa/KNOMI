# Settings Foundation

Phase 3.1 provides storage and ownership. The Phase 3 portal configures these settings over HTTP; no serial configuration endpoint is exposed.

## Model and Storage

- `Values` contains only non-secret fields. `Config` adds Wi-Fi/AP passwords for internal persistence. `Snapshot` exposes `Values`, a per-boot revision and password-presence booleans, never password arrays.
- Strings have fixed byte capacities and must be NUL-terminated. Validation rejects control characters, invalid DNS labels/IPv4 addresses, out-of-range numbers and unsupported POSIX timezone syntax. Printer host is a hostname/IPv4 address, not a URL, port or path; numeric IPv4 requires four decimal octets. Blank Wi-Fi/printer defaults are valid while unconfigured.
- Wi-Fi password: empty/open, 8-63 printable ASCII bytes, or a 64-hex raw key. AP password: empty/open or 8-63 printable ASCII bytes. SSID limits are byte limits, not character counts.
- Timezones use POSIX syntax, not IANA names: e.g. `UTC0` or `CET-1CEST,M3.5.0,M10.5.0/3`. Standard/DST abbreviations, offsets and M/J/day transition rules are validated. The Wi-Fi manager applies the timezone for NTP; clock/ETA display remains Phase 7.
- Logical plan fields are encoded as a **single schema-1 JSON string**, NVS namespace **`knomi`**, key **`config`**, with a 1,536-byte buffer bound. This is not a raw struct dump or a sequence of independently updated NVS keys. ArduinoJson **7.4.3** parses/serializes it.
- Stored documents must contain the expected schema, all 12 fields, correct types/ranges and no trailing document/garbage or embedded NUL. Rejected decoding leaves the caller's prior configuration unchanged.
- On first boot, missing/corrupt/future-schema/read-failed storage leaves MAC-derived defaults active. Startup does not erase the partition, rewrite defaults or destroy unsupported records. Only an explicit accepted change/reset writes settings.
- A write uses one `nvs_set_str` followed by `nvs_commit`; runtime publishes only after success. An interrupted/corrupt record cannot produce a logical mixture of separately updated keys. Real NVS fault/power-loss behavior has **not** been physically tested; native tests use a mock backend.
- Passwords are stored in the NVS record without application encryption. Physical flash access is not protected by this module. The persistence codec **contains secrets and must never be reused as an HTTP response serializer**; use `Snapshot` for public configuration views. No credential values are logged.

## Ownership and Dispatch

`initialize_runtime()` creates the bounded queue/readiness event/short snapshot mutex before tasks start. The core-0 `knomi_net` task owns NVS and Wi-Fi. It passes the loaded or successfully committed config directly to the Wi-Fi manager without exposing passwords through the runtime snapshot. Portal and printer client are pending. Readiness is signaled even when defaults are used after a storage error, so a bad record does not prevent display startup.

The queue holds four owning, trivially-copyable `Change` values, never request pointers. A producer supplies all non-secret fields and an `expected_revision`; password replacement flags distinguish keeping an existing password from explicitly setting/clearing it. Stale revisions are rejected before queueing and checked again by the owner. Revisions are per boot, not a persistent cross-reboot concurrency token.

The owner persists first, then copies the new secret-free snapshot under the short mutex. No NVS operation runs while that mutex is held. The core-1 UI task checks revisions at 100 ms intervals and calls the rotation HAL itself, which drains DMA before changing MADCTL. Page/result/timezone settings are validated/stored now but their feature-specific use comes with the corresponding UI/time modules.

```cpp
settings::Snapshot visible = settings::snapshot();
settings::Change change;
static_cast<settings::Values &>(change.values) = visible.values;
change.expected_revision = visible.revision;
change.values.rotation = 1;
settings::SubmitResult result = settings::submit(change);
```

`queued` means accepted by the queue, **not saved**. The portal waits for the owner's per-request completion and treats timeout as unconfirmed, not as success or cancellation. The owner publishes successful commits and briefly defers applying radio changes to allow the response to leave. Factory reset clears only entries under `knomi`. The portal or a BOOT hold of at least 20 seconds followed by release can request a factory reset; KNOMI reboots after a successful reset.

## Checks and Limits

Native CMake/CTest builds the actual model/codec/store implementation with an injected backend. Three targets pass: rotation, settings validation/codec (**624 checks**) and store behavior. Tests cover boundary types/ranges, round trips, schema/corruption rejection, preservation of passwords, optimistic revisions, failed writes/resets, simulated reload and non-destructive fallback. They do not prove FreeRTOS scheduling, actual NVS reboot recovery, queue saturation on-device, GPIO orientation or power-loss durability.

The visible splash/RGB/uptime sequence remains; serial logs settings status/revision without secrets. Settings write/reboot/UI-rotation HIL remains pending until configuration can be exercised on-device.