#!/usr/bin/env python3
"""Build local, unsigned test packages for the Windows extension checks."""
import argparse
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

source = Path(__file__).resolve().parent.parent / 'fixtures/extensions/windows-action'


def package(output, version, extra_access=False, popup=False):
    manifest = json.loads((source / 'manifest.json').read_text(encoding='utf-8'))
    manifest['version'] = version
    if extra_access:
        manifest['permissions'].append('tabs')
    if popup:
        manifest['action']['default_popup'] = 'popup.html'
    with ZipFile(output, 'w', compression=ZIP_DEFLATED) as archive:
        archive.writestr('manifest.json', json.dumps(manifest))
        for name in ('background.js', 'content.js'):
            archive.write(source / name, name)
        if popup:
            archive.writestr('popup.html', '<!doctype html><h1>Reading light</h1><p id="mode">Loading</p><script src="popup.js"></script>')
            archive.writestr('popup.js', "chrome.storage.local.get('warm').then(({warm}) => document.getElementById('mode').textContent = warm ? 'Warm' : 'Cool');")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    args.directory.mkdir(parents=True, exist_ok=True)
    package(args.directory / 'light.zip', '1.0')
    package(args.directory / 'update.zip', '2.0', extra_access=True)
    package(args.directory / 'popup.zip', '3.0', popup=True)
    with ZipFile(args.directory / 'commands.zip', 'w', compression=ZIP_DEFLATED) as archive:
        for name in ('manifest.json', 'background.js'):
            archive.write(source.parent / 'windows-commands' / name, name)
