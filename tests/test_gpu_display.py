"""Offline checks for the air/OS GPU display test's process selection."""
import contextlib
import io
import json
import os
from pathlib import Path
import runpy
import sys
import unittest
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
SCRIPT = TOOLS / 'haiku-vm/test-gpu-display.py'
TEAM = 'Summit team restrictions: web process 93: '
START = 'Summit GPU display: web process 93 starts'
DENIED = TEAM + 'ok: cannot open /dev/dri/renderD128 (13)'
PASSED = TEAM + 'passed (8 checks, 0 failed)'


class DisplayTests(unittest.TestCase):
    def check(self, log, display=START, renderer='', restricted=True):
        def answer(tool, args, timeout):
            if tool == 'tabs':
                page = dict(url='http://localhost/webgpu-pixels.html', selected=True,
                            loading=False, title='PASS', webProcess=93)
                value = json.dumps({'windows': [{'tabs': [page]}]})
            elif tool == 'logs':
                value = '\n'.join(line for line in (log + '\n' + display).splitlines()
                                  if args['filter'] in line)
            else:
                self.assertEqual(tool, 'engine_report')
                self.assertEqual(args, {'team': 93, 'topics': ['compositor']})
                value = json.dumps({'compositor': dict(glRenderer=renderer, glVersion='', glVendor='')})
            return {'content': [{'type': 'text', 'text': value}]}

        args = [str(SCRIPT), '--webgpu-pixels']
        if restricted:
            args.append('--no-gpu-devices')
        with (patch.object(sys, 'path', [str(TOOLS / 'interop2026'), *sys.path]),
              patch.object(sys, 'argv', args),
              patch.dict(os.environ, MCP_URL='local', MCP_TOKEN='unused'),
              patch('mcp.Client') as client, contextlib.redirect_stdout(io.StringIO()) as output):
            client.return_value.init.return_value.call.side_effect = answer
            runpy.run_path(str(SCRIPT), run_name='__main__')
            return output.getvalue()

    def test_graphics_devices(self):
        for path in ('dri/renderD128', 'dri/card0', 'graphics/framebuffer', 'nvidia0', 'nvidiactl'):
            with self.subTest(path=path):
                result = self.check(DENIED.replace('dri/renderD128', path) + '\n' + PASSED)
                self.assertIn('93 passed the graphics device denial test', result)
                self.assertIn('93 verified WebGPU channels', result)

    def test_missing_or_failed_probe(self):
        log = DENIED + '\n' + PASSED
        for case in ('', DENIED, PASSED, log.replace('93:', '930:'),
                     DENIED.replace('93:', '17:') + '\n' + PASSED,
                     log.replace('dri/renderD128', 'misc/vchiq'),
                     log.replace('0 failed', '1 failed'), log + '\n' + TEAM + 'FAILED: test'):
            with self.subTest(log=case), self.assertRaisesRegex(SystemExit, 'denial test for 93'):
                self.check(case)

    def test_local_display(self):
        log = DENIED + '\n' + PASSED
        with self.assertRaisesRegex(SystemExit, 'Missing startup'):
            self.check(log, display=START.replace('93', '930'))
        with self.assertRaisesRegex(SystemExit, 'local display creations'):
            self.check(log, display=START + '\nSummit GPU display: web process 93 made its display')
        with self.assertRaisesRegex(SystemExit, 'Unexpected local renderer'):
            self.check(log, renderer='Mesa')
        self.assertIn('verified WebGPU channels', self.check('', display='', restricted=False))


if __name__ == '__main__':
    unittest.main()
