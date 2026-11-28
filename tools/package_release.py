#!/usr/bin/env python3
"""Build the tagged GitHub Release from both PlatformIO environments."""
import argparse
import hashlib
import json
from pathlib import Path
import re
from shutil import copyfile
from zipfile import ZipFile, ZIP_DEFLATED
from installer_usb import NEW, layout

ROOT = Path(__file__).resolve().parents[1]
TARGET = 'espmat-hub75-64x32-ota1'
COMPONENT = r'(?:0|[1-9][0-9]{0,2})'


def image(path, marker, limit):
    data = path.read_bytes()
    if not 288 < len(data) <= limit or data[0] != 0xe9 or data[12:14] != b'\0\0':
        raise ValueError(f'Image ou taille incompatible pour {path.name}')
    if marker.encode() + b'\0' not in data or data[23] != 1 or hashlib.sha256(data[:-32]).digest() != data[-32:]:
        raise ValueError(f'Identité ou signature de format ESP incorrecte pour {path.name}')
    return data


def package(tag):
    header = (ROOT / 'include/FirmwareVersion.h').read_text()
    version = re.search(r'^#define ESPMAT_VERSION "([^"]+)"$', header, re.M)[1]
    if tag is None:
        tag = 'v' + version
    recovery_id = re.search(r'^#define ESPMAT_RECOVERY_ID "(ESPMat/recovery/[1-9][0-9]*)"$', header, re.M)[1]
    if not re.fullmatch(fr'{COMPONENT}\.{COMPONENT}\.{COMPONENT}', version) or tag != 'v' + version:
        raise ValueError('Le tag doit correspondre à ESPMAT_VERSION (vMAJEURE.MINEURE.CORRECTIF).')
    build = ROOT / '.pio/build'
    radio = image(build / 'esp32dev/firmware.bin', TARGET + '/v' + version, NEW[2][3])
    if b'Acacias/box/1\0' not in radio:
        raise ValueError('Le binaire doit correspondre à l’édition boîte.')
    updater = image(build / 'updater/firmware.bin', recovery_id, NEW[3][3])
    table = (build / 'esp32dev/partitions.bin').read_bytes()
    if layout(table) != NEW or (build / 'updater/partitions.bin').read_bytes() != table:
        raise ValueError('Les deux programmes doivent utiliser la même table de partitions.')
    digest = lambda data: hashlib.sha256(data).hexdigest()
    manifest = dict(schema=1, target=TARGET, version=version, asset='firmware.bin', size=len(radio),
                    sha256=digest(radio), updater_asset='updater.bin', updater_id=recovery_id,
                    updater_size=len(updater), updater_sha256=digest(updater), partitions_sha256=digest(table))
    out = ROOT / 'dist'
    out.mkdir(exist_ok=True)
    for name, data in [('firmware.bin', radio), ('updater.bin', updater), ('partitions.bin', table)]:
        (out / name).write_bytes(data)
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    copyfile(ROOT / 'tools/installer_usb.py', out / 'installer_usb.py')
    with ZipFile(out / 'installation-usb.zip', 'w', ZIP_DEFLATED) as archive:
        for name in ('installer_usb.py','firmware.bin','updater.bin','partitions.bin','manifest.json'):
            archive.write(out / name, name)
    print(f'{tag} · radio {len(radio)} octets · maintenance {len(updater)} octets')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tag', help='Tag Git à contrôler en publication. En local, la version vient de FirmwareVersion.h.')
    package(parser.parse_args().tag)
