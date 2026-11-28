import base64
import json
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from uuid import UUID
from zipfile import ZipFile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
from installer_usb import boot_selection, checked_files, layout, NEW
from package_release import image, package


class FirmwareUpdateTest(unittest.TestCase):
    def test_iphone_home_screen_in_box_release(self):
        firmware = (root / 'dist/firmware.bin').read_bytes()
        template = (root / 'web/radio.mobileconfig.in').read_bytes()
        manifest = (root / 'web/radio.webmanifest').read_bytes()
        icon = (root / 'docs/icon-192.png').read_bytes()
        for resource in (template, manifest, icon, (root / 'docs/icon-512.png').read_bytes()):
            self.assertTrue(resource in firmware)
        app = json.loads(manifest)
        self.assertEqual((app['start_url'], app['scope'], app['display']), ('/radio', '/', 'standalone'))
        self.assertEqual(app['icons'][0]['src'], '/apple-touch-icon.png')
        profile = plistlib.loads(template.replace(b'@HOST@', b'matrix-123456')
                                 .replace(b'@NODE@', b'abc123123456')
                                 .replace(b'@ICON@', base64.b64encode(icon)))
        self.assertEqual(profile['PayloadType'], 'Configuration')
        clip, = profile['PayloadContent']
        self.assertEqual(clip['PayloadType'], 'com.apple.webClip.managed')
        self.assertEqual(clip['URL'], 'http://matrix-123456.local/radio')
        self.assertEqual(clip['Label'], app['name'])
        self.assertTrue(clip['FullScreen'] and clip['IsRemovable'])
        self.assertEqual(clip['Icon'], icon)
        self.assertNotEqual(UUID(profile['PayloadUUID']), UUID(clip['PayloadUUID']))

    def test_boot_selection(self):
        # The first entry is identical to Espressif's boot_app0.bin.
        first, second = boot_selection(0), boot_selection(1)
        self.assertEqual(len(second), 8192)
        self.assertEqual(first[:32], b'\x01\0\0\0' + b'\xff' * 24 + bytes.fromhex('9a984347'))
        self.assertEqual(second[:32], b'\x02\0\0\0' + b'\xff' * 24 + bytes.fromhex('7437f655'))
        self.assertEqual(second[32:], b'\xff' * (8192-32))

    def test_package_and_corruption(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            with ZipFile(root / 'dist/installation-usb.zip') as archive:
                archive.extractall(folder)
            manifest = checked_files(folder)
            version = manifest['version']
            updater = root / 'dist' / manifest['updater_asset']
            recovery = image(updater, manifest['updater_id'], NEW[3][3])
            self.assertEqual(len(recovery), manifest['updater_size'])
            self.assertEqual(recovery, (folder / 'updater.bin').read_bytes())
            self.assertEqual((root / 'dist/firmware.bin').read_bytes(), (folder / 'firmware.bin').read_bytes())
            self.assertEqual((root / 'dist/manifest.json').read_bytes(), (folder / 'manifest.json').read_bytes())
            data = bytearray((folder / 'partitions.bin').read_bytes())
            self.assertEqual(layout(data), NEW)
            data[12] ^= 1
            with self.assertRaises(ValueError):
                layout(data)
            target = json.loads((folder / 'manifest.json').read_text())['target']
            fw = folder / 'firmware.bin'
            with self.assertRaises(ValueError):
                image(fw, target + '/v999.999.999', NEW[2][3])
            with self.assertRaises(ValueError):
                image(fw, target + '/v' + version, 1024)
            with fw.open('r+b') as binary:
                binary.seek(700)
                changed = binary.read(1)[0] ^ 1
                binary.seek(700)
                binary.write(bytes([changed]))
            with self.assertRaises(ValueError):
                checked_files(folder)
            with self.assertRaises(ValueError):
                image(fw, target + '/v' + version, NEW[2][3])
        with self.assertRaises(ValueError):
            package('v999.999.998' if version != '999.999.998' else 'v0.0.0')


if __name__ == '__main__':
    unittest.main()
