# KNOMI Firmware Screen Preview

The native `ui_preview` target renders the current firmware's LCD screens through LVGL 8.4.0 with synthetic data. It does not connect to a printer or exercise the physical display.

## Build

Requirements: CMake 3.20+, Ninja, a native C/C++ compiler, and Python with Pillow. Configure the root ESP-IDF project first to obtain LVGL, or pass `-DLVGL_SOURCE_DIR=<path>` for another LVGL 8.4.0 checkout. Set `-DPython3_EXECUTABLE=<path>` if the default interpreter does not have Pillow.

The Espressif Clang installed here lacked a usable Windows host linker/runtime configuration. The validated portable alternative is **Zig 0.14.1**, using its bundled C compiler and Windows runtime, without a system SDK installation:

- Archive: https://ziglang.org/download/0.14.1/zig-x86_64-windows-0.14.1.zip
- SHA-256 from the official release index: `554f5378228923ffd558eac35e21af020c73789d87afeabf4bfd16f2e6feed2c`.
- Downloaded normally, verified before extraction, and unpacked under the user's temporary `knomi-host-tools` directory. No TLS/network bypass or elevated installer was used. A matching hash identifies the downloaded archive; it is not signature verification.

From the repository root in PowerShell, with CMake/Ninja on PATH:

```powershell
$zig = Join-Path $env:TEMP 'knomi-host-tools/zig-x86_64-windows-0.14.1/zig.exe'
cmake -S tools/screen_reference -B tools/screen_reference/build/zig -G Ninja `
    "-DCMAKE_C_COMPILER=$zig" -DCMAKE_C_COMPILER_ARG1=cc `
    "-DCMAKE_CXX_COMPILER=$zig" -DCMAKE_CXX_COMPILER_ARG1=c++ `
    "-DLVGL_SOURCE_DIR=$PWD/managed_components/lvgl__lvgl"
cmake --build tools/screen_reference/build/zig --target ui_preview --parallel 4
python tools/render_firmware_screens.py tools/screen_reference/build/zig/ui_preview.exe
```

Fresh VS Code task terminals do not inherit an activated IDF PATH. If needed, use absolute CMake/Ninja paths and `-DCMAKE_MAKE_PROGRAM=<ninja.exe>`. With a native GCC/Clang installation, omit the Zig-specific compiler arguments and use a separate build directory.

## Output

Adjust sample data and scenarios in [the exporter](../render_firmware_screens.py). The [gallery](../../docs/screens/ui) contains 240 x 240 PNGs with transparent corners. Animations are captured as stills, and the print-details ETA uses the host clock.