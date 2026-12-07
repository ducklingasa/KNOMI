# Phase 0.5 Asset Generation

Run commands from the repository root. The recipe prepares assets only; Phase 1 has relocated them under `src/ui/assets/`. The Phase 0.5 results below are historical asset-gate evidence, not physical acceptance of the new firmware.

## Pinned Inputs

- Inter **4.1**, standard **Inter SemiBold** face, from https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip (`extras/ttf/Inter-SemiBold.ttf`, not Inter Display).
- Unmodified source: [Inter-SemiBold.ttf](fonts/Inter-SemiBold.ttf), SHA-256 `78a843fade9d4612a5567302fb595b56976eb5fcebf4fea5a5912d638bafcde3`.
- Upstream archive SHA-256: `9883fdd4a49d4fb66bd8177ba6625ef9a64aa45899767dde3d36aa425756b11e`. These hashes identify the downloaded inputs; they are not an upstream signature verification.
- SIL Open Font License 1.1: [OFL.txt](fonts/OFL.txt). Retain it when distributing the font source or generated font assets.
- Font converter: npm `lv_font_conv@1.5.3`; package URL https://registry.npmjs.org/lv_font_conv/-/lv_font_conv-1.5.3.tgz.
- Asset validation: Python with `Pillow==12.0.0` (`python -m pip install Pillow==12.0.0`). Validated with Python 3.14.6 on Windows.

The upstream font and license are included, so font regeneration does not need another font download. npm may download the pinned converter and its dependencies. Use normal retries after network processing; after several failures report package name, version, attempted URL and error, without bypassing TLS/network controls.

## Generate Fonts

PowerShell:

```powershell
$jobs = @(
    @{ Size = 14; Range = '0x20-0x7E,0xA0-0x17F,0x2103' },
    @{ Size = 18; Range = '0x20-0x7E,0xA0-0x17F,0x2103' },
    @{ Size = 24; Range = '0x20-0x7E,0xB0,0x2103' },
    @{ Size = 48; Range = '0x20-0x7E,0xB0,0x2103' }
)
foreach ($job in $jobs) {
    $name = 'ui_font_InterSemiBold' + $job.Size
    npm.cmd exec --yes --package=lv_font_conv@1.5.3 -- lv_font_conv `
        --size $job.Size --bpp 4 --format lvgl `
        --font tools/fonts/Inter-SemiBold.ttf --range $job.Range `
        --no-compress --no-prefilter --lv-include lvgl.h `
        --lv-font-name $name --output ('src/ui/assets/fonts/' + $name + '.c')
    if ($LASTEXITCODE -ne 0) { throw "Conversion failed: $name" }
}
```

| Size | Generated Symbol | Coverage | Glyphs |
|---|---|---|---|
| 14 / 18 px | `ui_font_InterSemiBold14` / `ui_font_InterSemiBold18` | Printable ASCII, Latin-1 / Latin Extended-A, Celsius sign; exclusions below | 318 each |
| 24 px | `ui_font_InterSemiBold24` | Printable ASCII, degree and Celsius signs | 97 |
| 48 px | `ui_font_InterSemiBold48` | Printable ASCII, degree and Celsius signs; expanded in Phase 2 for the KNOMI splash | 97 |

All four use **4 bpp**, uncompressed grayscale bitmaps and normal kerning. U+00B0 is the degree sign; U+2103 is the Celsius sign retained for compatibility. Inter 4.1 does not provide U+00AD (soft hyphen) or U+0149 (deprecated Latin small letter n preceded by apostrophe); those two are explicitly excluded from the extended ranges. Other missing characters still need a later UI fallback policy. The fonts include the Hungarian accented letters needed by the filename acceptance example.

Keep LVGL Montserrat 16 for `LV_SYMBOL_*` icons. The unused legacy 16/20/32 px Inter sources have been removed from the application and preserved in the visual-reference archive. Existing public symbols of the four regenerated fonts are unchanged. Generated sources include `lvgl.h` directly rather than the legacy generated UI header.

## Artwork Sources

Edit the GIFs and PNGs under `src/ui/assets`, then rebuild. CMake generates the LVGL data in the build directory for both firmware and native previews. GIFs retain their compressed bytes; preserve their infinite-loop NETSCAPE extension. The Wi-Fi GIF still exports `gif_welcome`. Run `python tools/make_input_shaping.py` to regenerate the Input Shaping GIF from the probing GIF.

Telemetry PNGs supply the alpha channel for runtime tinting. Heater PNGs are converted to RGB565 plus alpha, with swapped RGB565 on the ESP32 and unswapped RGB565 for the host preview. The files under `docs/screens` remain visual references, not build inputs.

## Verification

```powershell
python tools/check_assets.py
python tools/check_assets.py --compile
```

The first command checks GIF dimensions, frame counts, durations, decoding, looping, and budgets, as well as the source-font hash, 4-bpp settings, and generated glyph coverage. It prints each asset's measured values.

The second syntax-checks **12 C sources**: 6 GIFs, 4 fonts, one generated telemetry source, and one generated heater source. The active GIF payload is 314,807 bytes (307.43 KiB). By default it uses `build/esp32s3/compile_commands.json`; pass `--build-dir <path>` for a different build directory. Build the root IDF project first so the generated C sources exist. This check creates no firmware/object files and does not overwrite build objects.

2026-11-09 results: **14/14 C assets compile-check successfully** against ESP-IDF 5.5.5 / LVGL 8.4.0. GIF payload total **458,197 bytes (447.46 KiB)**, below the **470 KiB** limit. Maximum estimated decoder canvas/frame allocation **90,000 bytes**, at the planned limit; the estimate does not include the transient LZW table or other LVGL/network allocations. The separate S3 network-loaded PSRAM margin was measured in Phase 0.3. Target UI integration, all-asset device playback and the 24-hour soak remain later checks, not results of this offline asset gate.