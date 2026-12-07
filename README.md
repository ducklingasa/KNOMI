# KNOMI Creality Display

Read-only Creality K1-family display firmware for an ESP32-S3-Zero and 240 x 240 GC9A01 panel.

`2.0.0-creality` does not claim K2-family support. Last Print history is kept in memory and does not survive a KNOMI reboot.

## User Guide

KNOMI shows printer status without sending printer commands. It displays progress and time estimates, temperatures, calibration, and the latest print result. The images below are firmware previews with sample data, not photos of the physical display.

### First Setup

| Connect to KNOMI | Configure the printer |
|---|---|
| ![Wi-Fi setup screen showing the KNOMI hotspot QR code](docs/screens/ui/wifi-setup-qr.png) | ![Printer setup screen](docs/screens/ui/printer-setup.png) |

1. On first boot, join the board's `KNOMI-XXXX` Wi-Fi network or scan the QR code on the display. If the setup page doesn't open automatically, browse to `http://192.168.4.1/`.
2. Select or enter your Wi-Fi network and password, then save. The setup page may disconnect as KNOMI changes networks. A successful save confirms the settings were stored, not that Wi-Fi connected.
3. Rejoin your normal Wi-Fi network and reopen the portal at its configured `<hostname>.local` or assigned IP address. Enter your printer's local IPv4 address and save. KNOMI connects to the printer and updates the display as telemetry arrives.

The portal has no login or HTTPS. Enter credentials only from a trusted device and network; do not expose the portal to the Internet. Factory reset clears KNOMI settings, not the whole flash partition.

Known security limits, accepted for now:

- Any device on the home network can change settings, restart KNOMI, or factory-reset it through the portal. Saved passwords are never returned.
- The setup network is open unless you set an AP password. It also starts automatically when home Wi-Fi is unreachable: 20 seconds after boot, or after 5 minutes of lost connection. Anyone in range can join it and change settings while it is up.

### During a Print

| Print progress | Print details |
|---|---|
| ![Print progress percentage and ring](docs/screens/ui/print-progress.png) | ![Print details with time and temperatures](docs/screens/ui/print-details.png) |

The printing pages rotate automatically. KNOMI also shows distinct screens for [heating](docs/screens/ui/processing-nozzle-heating.png), [pauses](docs/screens/ui/print-paused-runout.png), [printer faults](docs/screens/ui/print-error.png), and [completion](docs/screens/ui/print-completed.png). Act on faults or paused jobs at the printer, not through KNOMI.

### BOOT Button

- **Tap** on a rotating setup, idle, or printing screen to advance and hold the next page for 30 seconds. On the Completed summary, a tap replays the animation without extending the result timeout.
- **Double-tap** while connected to Wi-Fi to show or close the [Info screen](docs/screens/ui/info.png). It closes after 30 seconds, and an active printer fault takes priority.
- **Hold for five seconds, then release** when the display offers to open or exit Wi-Fi setup. This toggles the manual setup hotspot without erasing settings. Releasing before five seconds cancels the hold action.
- **Keep holding for 15 more seconds (20 seconds total)** to reach [**Release to erase**](docs/screens/ui/button-reset-ready.png). Releasing at that prompt factory-resets KNOMI: it erases saved settings and restarts the display. It does not reset the printer or erase the entire flash. You can also factory-reset KNOMI from the portal.

## Hardware

| Signal | GPIO |
|---|---|
| GC9A01 SCK | 1 |
| MOSI | 2 |
| DC | 3 |
| CS | 4 |
| Reset | 5 |
| BOOT button | 0 |

No MISO, touch, sensors or software backlight control. Native USB Serial/JTAG uses GPIO19/20. Display SPI is 40 MHz; LVGL uses PSRAM with two internal 240 x 24 DMA strips. GPIO0/GPIO3 are strapping pins; do not hold BOOT during normal power-on.

## Build

After activating ESP-IDF, run `python -m pip install Pillow==12.0.0` once in its Python environment. The build uses Pillow to convert the telemetry and heater PNGs into LVGL assets.

Use an activated **ESP-IDF 5.5.6** shell. The manifest pins Arduino-ESP32 **3.3.12**, LVGL **8.4.0** and ArduinoJson **7.4.3**; the registry lock records transitive dependencies. PlatformIO is no longer the firmware build system.

From the repository root in PowerShell:

```powershell
$build = Join-Path $PWD 'build/esp32s3'
idf.py -B $build -D IDF_TARGET=esp32s3 -D "SDKCONFIG=$build/sdkconfig" `
	-D SDKCONFIG_DEFAULTS=sdkconfig.defaults build
```

Output is under `build/esp32s3`; the application is `knomi_creality.bin`. If that directory contains a cache from another ESP-IDF version, move it aside before configuring. The USB-only partition table has one factory app slot and no OTA/filesystem partition. SDK configuration, managed components, local VS Code settings and build output are ignored. Do not commit private settings or credentials.

Flashing is a separate hardware action. After confirming the correct connected board/port and backup implications:

```powershell
idf.py -B build/esp32s3 -p COM8 flash monitor
```

`flash` writes the bootloader, partition table, and firmware app. It does not erase the entire chip or write to the NVS, PHY init, or coredump partitions. Saved Wi-Fi and printer settings should persist if the board already uses the same partition layout.

For a firmware-only update on a board with the matching partition layout, use `app-flash` to leave the bootloader and partition table untouched:

```powershell
idf.py -B build/esp32s3 -p COM8 app-flash monitor
```

Review the migration implications before changing the partition layout. Use `erase-flash` only if you intend to wipe the entire chip, including saved settings.

### Manual GitHub Build

Once the [build workflow](.github/workflows/build.yml) is on the default branch, go to **Actions > Build and Test > Run workflow**, select the branch to build, and confirm. You need write access to the repository. Pushes and pull requests do not start this workflow.

The runner checks out the selected branch, installs Pillow in the ESP-IDF 5.5.6 container, builds the ESP32-S3 firmware, merges the flash images, and runs the native CTest suite. After a successful run, open it and download `knomi-esp32s3` under **Artifacts**. It contains the app, bootloader, partition table, `flasher_args.json`, and `knomi_creality-merged.bin`.

Use the merged image at offset `0x0` in a compatible web flasher for initial installation; for an existing matching layout, use the app binary at `0x10000` to update only the application. See the [changelog](CHANGELOG.md) for version history.

## Reference and Validation

- [docs/SCREENS.md](docs/SCREENS.md): original KNOMI visual guide and thermal-red preservation rules.
- [tools/screen_reference/README.md](tools/screen_reference/README.md): build and export the current firmware screen previews without connecting to a printer.
- [tools/fonts.md](tools/fonts.md): pinned fonts, generation commands and asset checks.
- [test/README](test/README): native CTest, Python reference tests, and capture baselines.
- [test/evidence/README.md](test/evidence/README.md): 31-hour hardware soak summary and log.
- [src/settings/README.md](src/settings/README.md): storage/ownership/secret-handling contract and verification limits.
- [CREALITY_WEBSOCKET_PLAN.md](CREALITY_WEBSOCKET_PLAN.md), [CREALITY_WEBSOCKET_IMPL.md](CREALITY_WEBSOCKET_IMPL.md): scope, implementation evidence and pending hardware checks.

The [full LCD gallery](docs/screens/ui) includes the [splash preview](docs/screens/ui/splash.png). Asset licensing and original upstream restrictions are described in the plan.

For host replay, install `websockets==17.3` and run `python tools/fake_printer.py <capture.jsonl> --speed 50`. It listens on localhost by default; `--help` lists the fragmentation, heartbeat, silence, and oversized-message options.
# KNOMI1 and 2
