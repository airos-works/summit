"""Build the portable CRX3 and XPI verifier from the pinned engine patch."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

repo = Path(__file__).resolve().parents[2]
lock = json.loads((repo / 'engine/sources.lock.json').read_text())['patch']
patch = repo / lock['path']
if hashlib.sha256(patch.read_bytes()).hexdigest() != lock['sha256']:
    raise SystemExit('Summit patch differs from engine/sources.lock.json')
out = Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
folder = 'Source/WebKit/UIProcess/Extensions/haiku'
with tempfile.TemporaryDirectory() as work:
    subprocess.run(['git', 'apply', '--no-index', '--whitespace=nowarn',
                    f'--include={folder}/WebExtensionCRXHaiku.*', str(patch)],
                   check=True, cwd=work)
    for suffix in ('h', 'cpp'):
        source = Path(work) / folder / f'WebExtensionCRXHaiku.{suffix}'
        target = out / source.name
        if not target.exists() or source.read_bytes() != target.read_bytes():
            shutil.copyfile(source, target)
