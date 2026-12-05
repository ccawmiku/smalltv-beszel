#!/usr/bin/env python3
"""Package already-built SmallTV Beszel firmware artifacts."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
from datetime import datetime, timezone
import zipfile

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE_ROOT = ROOT / 'firmware'
BUILD = FIRMWARE_ROOT / '.pio/build/nodemcuv2'
FS_START = 0x300000
FS_SIZE = 0xFA000


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_arduino_image(firmware: bytes) -> str:
    raw = bytearray(firmware)
    size, expected_crc = struct.unpack_from('<II', raw, 4096 + 16)
    assert size == len(raw), 'Arduino image length mismatch'
    raw[4112:4120] = b'\0' * 8
    table = []
    for n in range(256):
        c = n << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C11DB7 if c & 0x80000000 else c << 1) & 0xFFFFFFFF
        table.append(c)
    crc = 0xFFFFFFFF
    for byte in raw:
        crc = ((crc << 8) ^ table[((crc >> 24) ^ byte) & 255]) & 0xFFFFFFFF
    assert crc == expected_crc, 'Arduino eboot CRC mismatch'
    for start in (0, 4096):
        assert raw[start] == 0xE9
        pos, checksum = start + 8, 0xEF
        for _ in range(raw[start + 1]):
            _, length = struct.unpack_from('<II', raw, pos)
            pos += 8
            assert pos + length <= len(raw), 'segment runs beyond image'
            for byte in raw[pos:pos + length]:
                checksum ^= byte
            pos += length
        checksum_pos = pos + (15 - (pos - start) % 16)
        assert checksum == raw[checksum_pos], 'segment checksum mismatch'
    return f'0x{crc:08x}'


def git_value(*args):
    try:
        result = subprocess.run(['git', *args], cwd=ROOT, text=True, capture_output=True, check=True)
        return result.stdout.strip()
    except Exception:
        return ''


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output', default='dist')
    args = parser.parse_args()

    output = ROOT / args.output
    output.mkdir(parents=True, exist_ok=True)
    firmware = (BUILD / 'firmware.bin').read_bytes()
    filesystem = (BUILD / 'littlefs.bin').read_bytes()
    ini = (FIRMWARE_ROOT / 'platformio.ini').read_text(encoding='utf-8')
    version = re.search(r'FW_VERSION="\\"(v\d+\.\d+\.\d+[^\"]*)\\"', ini).group(1)
    assert firmware and firmware[0] == 0xE9, 'firmware image invalid'
    image_crc = verify_arduino_image(firmware)
    assert len(filesystem) == FS_SIZE, 'LittleFS size does not match 4m1m layout'

    shutil.copy2(BUILD / 'firmware.bin', output / 'firmware.bin')
    shutil.copy2(BUILD / 'littlefs.bin', output / 'littlefs.bin')
    merged = firmware + b'\xFF' * (FS_START - len(firmware)) + filesystem
    (output / 'flash-all.bin').write_bytes(merged)
    assert len(merged) == 0x3FA000
    assert merged[:len(firmware)] == firmware and merged[FS_START:] == filesystem
    shutil.copy2(ROOT / 'FLASHING.md', output / '刷写说明.md')
    shutil.copy2(ROOT / 'LICENSE', output / 'LICENSE')

    commit = git_value('rev-parse', 'HEAD')
    dirty = bool(git_value('status', '--porcelain', '--untracked-files=no'))
    manifest = {
        'project': 'smalltv-beszel',
        'version': version,
        'source_commit': commit or None,
        'source_dirty': dirty,
        'built_at_utc': datetime.now(timezone.utc).isoformat(),
        'hardware': {
            'mcu': 'ESP8266',
            'flash_bytes': 4194304,
            'panel': 'SmallTV-Ultra ST7789 240x240',
            'cpu_mhz': 160,
        },
        'images': {},
        'flash_order': ['firmware.bin', 'littlefs.bin'],
        'filesystem_update_erases_config': False,
        'verification': {
            'firmware_build': True,
            'filesystem_build': True,
            'arduino_eboot_crc': image_crc,
            'boot_and_application_segment_checksums': 'valid',
            'hardware_connected': False,
        },
    }

    for name, offset, usage in (
        ('firmware.bin', 0, 'OTA firmware / UART'),
        ('littlefs.bin', FS_START, 'OTA filesystem / UART'),
        ('flash-all.bin', 0, 'UART only'),
    ):
        path = output / name
        manifest['images'][name] = {
            'bytes': path.stat().st_size,
            'offset': hex(offset),
            'usage': usage,
            'sha256': sha256(path),
        }

    (output / 'manifest.json').write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf-8'
    )
    files = ['firmware.bin', 'littlefs.bin', 'flash-all.bin', '刷写说明.md', 'LICENSE', 'manifest.json']
    (output / 'SHA256SUMS').write_text(
        ''.join(f'{sha256(output / name)}  {name}\n' for name in files), encoding='utf-8'
    )
    archive = output / f'smalltv-beszel-{version}.zip'
    with zipfile.ZipFile(archive, 'w', compression=zipfile.ZIP_DEFLATED) as package:
        for name in files + ['SHA256SUMS']:
            package.write(output / name, name)
    print(json.dumps({
        'archive': str(archive),
        'archive_sha256': sha256(archive),
        'images': manifest['images'],
        'source_commit': commit or None,
        'source_dirty': dirty,
    }, ensure_ascii=False, indent=2))


if __name__ == '__main__':
    main()
