#!/usr/bin/env python3
"""Verify that the release archive is safe to hand to an OTA or serial user."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile

OTA_ORDER = ['firmware.bin', 'littlefs.bin']
DOCUMENT = '刷写说明.md'
FILES = {*OTA_ORDER, 'flash-all.bin', DOCUMENT, 'LICENSE', 'manifest.json'}


def verify(directory):
    manifest = json.loads((directory / 'manifest.json').read_text(encoding='utf-8'))
    assert manifest['flash_order'] == OTA_ORDER, 'OTA order must be firmware, then LittleFS'
    assert manifest['filesystem_update_erases_config'] is False
    with zipfile.ZipFile(directory / f"smalltv-beszel-{manifest['version']}.zip") as archive:
        assert sorted(archive.namelist()) == sorted(FILES | {'SHA256SUMS'})
        for name in FILES | {'SHA256SUMS'}:
            assert archive.read(name) == (directory / name).read_bytes(), f'Archive differs: {name}'

        entries = [line.split('  ', 1) for line in archive.read('SHA256SUMS').decode().splitlines()]
        assert sorted(name for _, name in entries) == sorted(FILES)
        for digest, name in entries:
            assert digest == hashlib.sha256(archive.read(name)).hexdigest(), f'Checksum differs: {name}'

        flashing = archive.read(DOCUMENT).decode().replace('\r\n', '\n')
        _, heading, ota = flashing.partition('## 网页刷写顺序\n')
        assert heading, 'Missing OTA instructions'
        ota = ota.split('\n## ', 1)[0]
        written_steps = re.findall(r'^\d+\. (.+)$', ota, re.MULTILINE)
        first, restart, second = [
            next((i for i, step in enumerate(written_steps) if token in step), -1)
            for token in ('`firmware.bin`', '重启', '`littlefs.bin`')
        ]
        assert 0 <= first < restart < second, 'OTA instructions must wait for reboot before LittleFS'
        commands = re.findall(r"-F '([^']+)'", ota)
        assert commands == ['firmware=@firmware.bin', 'filesystem=@littlefs.bin']
        assert re.search(r"firmware=@firmware\.bin[^\n]*\n# 等待重启\n[^\n]*filesystem=@littlefs\.bin", ota)
        assert 'flash-all.bin' not in ota, 'The serial image must not appear in the OTA steps'

        firmware, littlefs, merged = (archive.read(name) for name in (*OTA_ORDER, 'flash-all.bin'))
        assert firmware[0] == 0xE9 and len(firmware) < 0x300000
        assert int(manifest['images']['firmware.bin']['offset'], 16) == 0
        assert int(manifest['images']['littlefs.bin']['offset'], 16) == 0x300000
        assert len(littlefs) == 0xFA000 and merged[0x300000:] == littlefs
        assert merged[:0x300000] == firmware.ljust(0x300000, b'\xff')
        assert manifest['images']['flash-all.bin']['usage'] == 'UART only'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path, nargs='?', default=Path('dist'))
    verify(parser.parse_args().directory)
    print('Firmware, LittleFS, serial image, checksums and OTA order verified')
