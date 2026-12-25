#!/usr/bin/env python3
"""Run WebKit's window filter with real Haiku window and view dispatch.

On Haiku run python3 tools/test-engine-workspace-visibility.py.
For cross builds set CXX to a Haiku compiler or SDK wrapper and pass
--build-only. Run the printed executable on a graphical Haiku desktop.
"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def filter_source():
    patch = json.loads((ROOT / 'engine/sources.lock.json').read_text())['patch']
    data = (ROOT / patch['path']).read_bytes()
    if hashlib.sha256(data).hexdigest() != patch['sha256']:
        raise SystemExit('The engine patch does not match sources.lock.json')

    # WebKitView.cpp is a new file in the port. Compile its filter unchanged,
    # without building WebKit or duplicating the implementation in the test.
    marker = '+++ b/Source/WebKit/UIProcess/API/haiku/WebKitView.cpp\n'
    text = data.decode()
    if text.count(marker) != 1:
        raise SystemExit('Expected one WebKitView.cpp in the engine patch')
    diff = text.split(marker, 1)[1].split('\ndiff --git ', 1)[0]
    if not diff.startswith('@@ -0,0 '):
        raise SystemExit('Expected a new WebKitView.cpp')
    source = '\n'.join(line[1:] for line in diff.splitlines() if line.startswith('+'))
    start = source.index('static constexpr uint32 viewWindowVisibilityHaiku')
    end = source.index('\n};', source.index('class WindowVisibilityFilterHaiku ', start))
    dismiss, = re.findall(r"^\+\s*viewDismissDataListHaiku = ('....'),", text, re.M)
    return f'static constexpr uint32 viewDismissDataListHaiku = {dismiss};\n' + source[start:end + 3] + '\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=ROOT / '.vm/workspace-visibility')
    parser.add_argument('--build-only', action='store_true')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    (args.output / 'WindowVisibilityFilterHaiku.h').write_text(filter_source())
    executable = args.output / 'workspace-visibility'
    subprocess.run([*shlex.split(os.environ.get('CXX', 'c++')), '-std=c++17', '-Wno-multichar',
                    '-I', args.output, ROOT / 'tests/EngineWorkspaceVisibilityTests.cpp',
                    '-lbe', '-o', executable], check=True)
    if args.build_only:
        print(executable)
    else:
        subprocess.run([executable.resolve()], check=True, timeout=30)


if __name__ == '__main__':
    main()
