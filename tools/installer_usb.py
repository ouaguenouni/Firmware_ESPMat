#!/usr/bin/env python3
"""Première installation sur une radio ESPMat classique de 4 Mio déjà configurée."""
import argparse
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

FLASH_SIZE = 0x400000
NVS = (1, 2, 0x9000, 0x5000)
OTADATA = (1, 0, 0xe000, 0x2000)
COREDUMP = (1, 3, 0x3f0000, 0x10000)
OLD = [NVS, OTADATA, (0, 0, 0x10000, 0x280000), (1, 0x82, 0x290000, 0x160000), COREDUMP]
NEW = [NVS, OTADATA, (0, 0x10, 0x10000, 0x2b0000), (0, 0x11, 0x2c0000, 0x130000), COREDUMP]


def layout(table):
    entries = []
    for offset in range(0, len(table) - 31, 32):
        entry = table[offset:offset + 32]
        if entry[:2] == b'\xeb\xeb':
            if entry[16:] != hashlib.md5(table[:offset]).digest():
                raise ValueError("Somme de contrôle de la table de partitions incorrecte.")
            return entries
        if entry[:2] != b'\xaa\x50':
            break
        entries.append(struct.unpack_from('<BBII', entry, 2))
    raise ValueError("Table de partitions ESP32 non reconnue.")


def boot_selection(slot):
    # ESP-IDF ota_select_entry_t. A blank second sector is the redundant copy.
    seq = struct.pack('<I', slot + 1)
    entry = seq + b'\xff' * 24 + struct.pack('<I', zlib.crc32(seq, 0xffffffff))
    return entry.ljust(8192, b'\xff')


def checked_files(root):
    manifest = json.loads((root / 'manifest.json').read_text())
    if manifest.get('schema') != 1 or manifest.get('target') != 'espmat-hub75-64x32-ota1':
        raise ValueError("Ce paquet ne correspond pas à la radio ESPMat.")
    for name, key in [('firmware.bin', 'sha256'), ('updater.bin', 'updater_sha256'), ('partitions.bin', 'partitions_sha256')]:
        if hashlib.sha256((root / name).read_bytes()).hexdigest() != manifest[key]:
            raise ValueError(f"Empreinte incorrecte pour {name}.")
    if layout((root / 'partitions.bin').read_bytes()) != NEW:
        raise ValueError("Disposition mémoire incompatible.")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True, help='Port série de ta matrice')
    parser.add_argument('--backup', type=Path, help='Sauvegarde locale complète. Un fichier existant doit correspondre à la carte.')
    parser.add_argument('--radio-par-usb', action='store_true', help='Installer aussi la radio du paquet par USB pour une première installation hors ligne.')
    args = parser.parse_args()
    os.umask(0o077)
    root = Path(__file__).resolve().parent
    checked_files(root)
    cmd = [sys.executable, '-m', 'esptool', '--chip', 'esp32', '--port', args.port, '--baud', '115200']

    def run(*arguments, reset=False):
        subprocess.run(cmd + ['--after', 'hard_reset' if reset else 'no_reset', *map(str, arguments)], check=True)

    # Keep the application stopped from backup through verification. Booting the
    # old radio in between can legitimately change its Wi-Fi records in NVS.
    identify = subprocess.check_output(cmd + ['--after', 'no_reset', 'flash_id'], text=True)
    if 'Detected flash size: 4MB' not in identify:
        raise ValueError("Le paquet demande un ESP32 classique équipé de 4 Mio de flash.")
    mac = next(line.split()[-1].replace(':', '') for line in identify.splitlines() if line.startswith('MAC:'))
    stamp = datetime.now().strftime('%Y%m%d-%H%M%S-%f')
    backup = args.backup or Path.home() / 'ESPMat-sauvegardes' / f'{mac}-{stamp}.bin'
    backup.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    if not backup.exists():
        with tempfile.NamedTemporaryFile(dir=backup.parent, prefix='.lecture-', delete=False) as handle:
            partial = Path(handle.name)
        try:
            run('read_flash', '0', hex(FLASH_SIZE), partial)
            if partial.stat().st_size != FLASH_SIZE:
                raise ValueError("Lecture de sauvegarde incomplète.")
            os.link(partial, backup)
        finally:
            partial.unlink(missing_ok=True)
    if backup.stat().st_size != FLASH_SIZE:
        raise ValueError("Taille de sauvegarde incorrecte.")
    data = backup.read_bytes()
    if layout(data[0x8000:0x9000]) not in (OLD, NEW):
        raise ValueError("Cette disposition ne correspond pas à la radio. Aucune écriture effectuée.")
    run('verify_flash', '0x0', backup)
    print(f'Sauvegarde vérifiée et conservée dans {backup}', flush=True)
    with tempfile.TemporaryDirectory() as folder:
        selector = Path(folder) / 'boot.bin'
        selector.write_bytes(boot_selection(0 if args.radio_par_usb else 1))
        run('write_flash', '0x2c0000', root / 'updater.bin')
        if args.radio_par_usb:
            run('write_flash', '0x10000', root / 'firmware.bin')
        run('write_flash', '0x8000', root / 'partitions.bin', '0xe000', selector, reset=True)
    print("La matrice redémarre. Ouvre son adresse habituelle suivie de /firmware.")


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
