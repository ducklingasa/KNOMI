# Changelog

## 2.0.0-creality

- Add a read-only Creality WebSocket display for KNOMI on ESP32-S3, targeting the K1 family. K2-family support is not claimed.
- Show print progress, ETA, heating, supported calibration states, and the last print result. Last Print history does not survive a KNOMI reboot.
- Add a local Wi-Fi setup portal and persistent display and printer settings.
- Build with ESP-IDF 5.5.6 and publish flash binaries as GitHub Actions build artifacts.