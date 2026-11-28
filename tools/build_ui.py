#!/usr/bin/env python3
"""Embed the editable browser UI in the firmware; no build dependencies."""
from pathlib import Path
import argparse
import hashlib
import subprocess
import shutil
import base64
import gzip
import io
import runpy

root = Path(__file__).resolve().parents[1]
runpy.run_path(str(root / 'tools/build_display.py'))
codec = (root / 'web/codec.mjs').read_text().replace('export function ', 'function ')
# Panel tools decode uploaded GIFs. Keep the MIT notice and reader in flash;
# the original writer remains available to development tools and tests.
vendor = (root / 'web/vendor/omggif.mjs').read_text()
license_notice = vendor[:vendor.index('// omggif is')]
reader = vendor[vendor.index('function GifReader('):vendor.index('// CommonJS.')]
# Only RGBA is consumed by web/gif.mjs. Ship a minified copy of the upstream
# decoder so simulation controls fit alongside the offline audio on this board.
reader = reader[:reader.index('  this.decodeAndBlitFrameBGRA')] + reader[reader.index('  this.decodeAndBlitFrameRGBA'):]
args = argparse.ArgumentParser(description=__doc__)
args.add_argument('--refresh-gif-reader', metavar='TERSER', help='Regenerate the bundled decoder with Terser (5.44.1).')
args.add_argument('--refresh-panel', '--refresh-renderers', metavar='TERSER', help='Regenerate the embedded panel scripts with Terser (5.44.1).')
args.add_argument('--refresh-music', metavar='TERSER', help='Regenerate the embedded music scripts with Terser (5.44.1).')
options = args.parse_args()

def bundle(source, filename, prefix, flag, compiler):
    stamp = prefix + hashlib.sha256(source.encode()).hexdigest() + '\n'
    file = root / filename
    packed = file.read_text() if file.exists() else ''
    if not packed.startswith(stamp) and not compiler:
        compiler = shutil.which('terser')
    if compiler:
        result = subprocess.run([compiler,'--compress','--mangle'],input=source,text=True,capture_output=True,check=True)
        packed = stamp + result.stdout
        file.write_text(packed)
    if not packed.startswith(stamp):
        raise ValueError(f'Regenerate {filename} using {flag} PATH_TO_TERSER.')
    return packed

decoder = bundle(reader, 'web/vendor/omggif-reader.min.js', license_notice+'// RGBA decoder source SHA-256 ',
                 '--refresh-gif-reader', options.refresh_gif_reader)
gif = '\n'.join(line for line in (root / 'web/gif.mjs').read_text().splitlines()
                if not line.startswith('import ')).replace('export function ', 'function ')
player = (root / 'web/gif-player.js').read_text()

def embed_module(name):
    lines = [line for line in (root / name).read_text().splitlines() if not line.startswith('import ')]
    return '\n'.join(lines).replace('export function ', 'function ').replace('export const ', 'const ')

renderers = '\n'.join(embed_module(name) for name in ('web/display.mjs', 'web/gift.mjs', 'web/night-bus.mjs', 'web/retro.mjs'))
info = embed_module('web/display-data.mjs') + '\n' + renderers
modules = '\n'.join((root / name).read_text() for name in ('web/weather.js', 'web/clock.js', 'web/youtube.js', 'web/gift.js'))
html = (root / 'web/interface.html').read_text().replace('/*__CODEC__*/', codec)
html = html.replace('/*__GIF__*/', decoder + '\n' + gif).replace('/*__GIF_PLAYER__*/', player)
html = html.replace('/*__INFO__*/', info).replace('/*__MODULES__*/', modules)
html = html.replace('/*__REQUEST__*/', (root / 'web/panel-request.js').read_text())
before, script = html.split('<script>')
script, after = script.split('</script>')
packed = bundle(script,'web/panel-bundle.min.js',license_notice+'// Panel script source SHA-256 ',
                '--refresh-panel',options.refresh_panel)
html = before+'<script>'+packed+'</script>'+after
music = (root / 'web/music.html').read_text()
music = music.replace('<link rel="stylesheet" href="music.css">', '<style>' + (root / 'web/music.css').read_text() + '</style>')
logo = base64.b64encode((root / 'web/spotify-mark.svg').read_bytes()).decode('ascii')
music = music.replace('src="spotify-mark.svg"', 'src="data:image/svg+xml;base64,' + logo + '"')
music_scripts = ('panel-request.js', 'spotify.js', 'phone-music.js', 'speaker.js', 'music.js')
tags = '\n'.join(f'<script src="{name}"></script>' for name in music_scripts)
assert music.count(tags) == 1
music_source = "'use strict';\n" + '\n;\n'.join((root / 'web' / name).read_text() for name in music_scripts)
music_script = bundle(music_source, 'web/music-bundle.min.js', '// Music script source SHA-256 ',
                      '--refresh-music', options.refresh_music)
music = music.replace(tags, '<script>' + music_script + '</script>')
assert ')MATRIX_UI"' not in html and ')MUSIC_UI"' not in music

def gzip_literal(name, text):
    output = io.BytesIO()
    with gzip.GzipFile(fileobj=output, mode='wb', mtime=0) as stream:
        stream.write(text.encode('utf-8'))
    data = output.getvalue()
    lines = ['"' + ''.join(f'\\x{b:02x}' for b in data[i:i + 24]) + '"'
             for i in range(0, len(data), 24)]
    return f'static const char {name}[] PROGMEM =\n' + '\n'.join(lines) + ';\n'

(root / 'include/web_ui.h').write_text(
    '#pragma once\n#include <Arduino.h>\n'
    'static const char WEB_UI[] PROGMEM = R"MATRIX_UI(' + html + ')MATRIX_UI";\n'
    'static const char MUSIC_UI[] PROGMEM = R"MUSIC_UI(' + music + ')MUSIC_UI";\n'
    + gzip_literal('WEB_UI_GZIP', html) + gzip_literal('MUSIC_UI_GZIP', music))
preview = html
for name in ('dernier11.bin','street-designs.bin','retro-radio.bin'):
    artwork = base64.b64encode((root / 'media' / name).read_bytes()).decode('ascii')
    preview = preview.replace('/art/'+name,'data:application/octet-stream;base64,'+artwork)
(root / 'web/preview.html').write_text(preview)
print(f'Embedded panel tools ({len(html.encode())} bytes) and music ({len(music.encode())} bytes).')
