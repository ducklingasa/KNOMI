"""Render the firmware LCD screens with the native ui_preview executable."""

import argparse
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from PIL import Image, ImageDraw


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('renderer', type=Path, help='path to the built ui_preview executable')
    args = parser.parse_args()

    filename = 'Cylinder_PLA_1h5m'
    progress = 40
    total_seconds = 65 * 60
    elapsed_seconds = round(total_seconds * progress / 100)
    nozzle, nozzle_target = 170, 220
    bed, bed_target = 45, 60
    chamber = 32
    layer, total_layers = 48, 120
    printer_model, printer_firmware, offered_version = 'K1 Max', '1.3.5.19', '1.3.5.22'
    knomi_version, wifi_rssi = '2.0.0-creality', -57
    heap_free, heap_largest = 165, 92
    hostname, wifi_ssid = 'knomi-demo', 'Workshop Wi-Fi'
    error_code, error_key = 101, 104

    scenes = {
        'splash': ('', ''),
        'wifi-setup': ('network', 'setup'),
        'wifi-setup-qr': ('network', 'setup-qr'),
        'wifi-connecting': ('network', 'connecting'),
        'wifi-reconnecting': ('network', 'reconnecting'),
        'printer-setup': ('network', 'printer-setup'),
        'printer-starting': ('network', 'printer-starting'),
        'info': ('network', 'info'),
        'setup-hold': ('network', 'setup-hold'),
        'reset-hold': ('network', 'reset-hold'),
        'reset-ready': ('network', 'reset-ready'),
        'reset-result': ('network', 'reset-result'),
        'idle-logo': ('idle', ''),
        'idle-nozzle-heating': ('idle', ''),
        'idle-bed-heating': ('idle', ''),
        'last-print': ('idle', ''),
        'temperatures': ('idle', ''),
        'print-progress': ('printing', ''),
        'print-details': ('printing', ''),
        'paused-runout': ('paused', ''),
        'preparing': ('processing', 'Preparing'),
        'nozzle-heating': ('processing', 'Nozzle heating'),
        'bed-heating': ('processing', 'Bed heating'),
        'homing': ('processing', 'Homing'),
        'input-shaping': ('processing', 'Input shaping'),
        'bed-leveling': ('processing', 'Bed leveling'),
        'resuming': ('processing', 'Resuming; Nozzle heating'),
        'stopping': ('processing', 'Stopping'),
        'self-test-1': ('self-test', 'step 1'),
        'self-test-2': ('self-test', 'step 2'),
        'self-test-3': ('self-test', 'step 3; Nozzle heating'),
        'self-test-4': ('self-test', 'step 4'),
        'self-test-5': ('self-test', 'step 5'),
        'print-completed': ('completed', ''),
        'print-stopped': ('stopped', ''),
        'printer-error': ('error', ''),
    }
    export_names = {
        'setup-hold': 'button-setup-hold',
        'reset-hold': 'button-reset-hold',
        'reset-ready': 'button-reset-ready',
        'reset-result': 'button-reset-result',
        'last-print': 'idle-last-print',
        'temperatures': 'idle-temperatures',
        'paused-runout': 'print-paused-runout',
        'preparing': 'processing-preparing',
        'nozzle-heating': 'processing-nozzle-heating',
        'bed-heating': 'processing-bed-heating',
        'homing': 'processing-homing',
        'input-shaping': 'processing-input-shaping',
        'bed-leveling': 'processing-bed-leveling',
        'resuming': 'processing-resuming',
        'stopping': 'print-stopping',
        'printer-error': 'print-error',
    }

    destination = root / 'docs/screens/ui'
    destination.mkdir(parents=True, exist_ok=True)
    mask = Image.new('L', (240, 240))
    ImageDraw.Draw(mask).ellipse((0, 0, 239, 239), fill=255)
    with TemporaryDirectory() as directory:
        ppm = Path(directory) / 'screen.ppm'
        for name, (mode, detail) in scenes.items():
            network_view = mode == 'network'
            values = (
                filename, progress, elapsed_seconds, total_seconds - elapsed_seconds,
                nozzle, nozzle_target, bed, bed_target, chamber, layer, total_layers,
                printer_model, printer_firmware, offered_version, knomi_version,
                wifi_rssi, heap_free, heap_largest, hostname, wifi_ssid, error_code, error_key,
                detail if network_view else mode, '' if network_view else detail,
            )
            subprocess.run([str(args.renderer.resolve()), 'network' if network_view else name,
                            str(ppm), *(str(value) for value in values)], check=True)
            with Image.open(ppm) as snapshot:
                image = snapshot.convert('RGBA')
            if image.size != mask.size or all(low == high for low, high in image.getextrema()):
                raise ValueError(f'Unexpected or blank preview: {name}')
            image.putalpha(mask)
            image.save(destination / f'{export_names.get(name, name)}.png')
    print(f'Rendered {len(scenes)} screens to {destination}')


if __name__ == '__main__':
    main()