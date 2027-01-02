"""Offline checks for the air/OS GPU display test."""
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

        args = ['--webgpu-pixels']
        if restricted:
            args.append('--no-gpu-devices')
        return self.run_tool(answer, args)

    def run_tool(self, answer, args):
        with (patch.object(sys, 'path', [str(TOOLS / 'interop2026'), *sys.path]),
              patch.object(sys, 'argv', [str(SCRIPT), *args]),
              patch('time.sleep'), contextlib.redirect_stderr(io.StringIO()),
              patch.dict(os.environ, MCP_URL='local', MCP_TOKEN='unused'),
              patch('mcp.Client') as client, contextlib.redirect_stdout(io.StringIO()) as output):
            client.return_value.init.return_value.call.side_effect = answer
            runpy.run_path(str(SCRIPT), run_name='__main__')
            return output.getvalue()

    def test_video_grid(self):
        # Use the first two grey patches to distinguish the signals
        # without depending on Pillow or repeating the matrix calculation.
        class Picture:
            width, height = 1200, 720

            def getpixel(self, point):
                return (15, 15, 15) if point == (142, 80) else (0, 0, 0)

        with patch.object(sys, 'path', list(sys.path)):
            check_grid = runpy.run_path(str(SCRIPT))['check_video_grid']
        with self.assertRaisesRegex(SystemExit, 'YCbCr .*15, 128, 128'):
            check_grid(Picture(), {})
        with self.assertRaisesRegex(SystemExit, 'YCbCr .*16, 128, 128'):
            check_grid(Picture(), {'full': ['']})

    def test_encoded_colour_grid(self):
        with patch.object(sys, 'path', list(sys.path)):
            signal = runpy.run_path(str(SCRIPT))['video_grid_signal']
        # The file's name fixes the expected signal, including when it
        # disagrees with the size heuristic or the generated-frame flags.
        self.assertEqual(signal({'file': ['avc-720-full-601.mp4'], 'bt709': ['']}), (True, False))
        self.assertEqual(signal({'file': ['hevc-480-limited-709.mp4'], 'full': ['']}), (False, True))
        self.assertEqual(signal({'file': ['mse-avc-480-full-709.mp4']}), (True, True))
        self.assertEqual(signal({'even': [''], 'bt601': ['']}), (False, False))
        self.assertEqual(signal({'even': [''], 'full': ['']}), (True, True))
        self.assertEqual(signal({'file': ['mse-avc-1080-full-601.mp4']}), (True, False))
        self.assertEqual(signal({'1080p': ['']}), (False, True))
        self.assertEqual(signal({'2160p': [''], 'bt601': ['']}), (False, False))
        for name in ('', 'hevc10.mp4', 'avc-720-full-601Xmp4', 'avc-480-full-709.mp4.bak'):
            with self.subTest(name=name), self.assertRaisesRegex(SystemExit, 'make-gpu-color-videos'):
                signal({'file': [name]})

    def test_video_player(self):
        with patch.object(sys, 'path', list(sys.path)):
            check_player = runpy.run_path(str(SCRIPT))['check_video_player']
        page = dict(webProcess=93, url='http://localhost/video-planes.html?file=a.mp4')
        player = dict(videoDecoder='H.264 (VA-API)', pixelFormat='NV12', decodedFrames=3)
        element = dict(document=page['url'], kind='video', connected=True, player=player)
        process = dict(team=93, media=dict(elements=[element]))

        def check(**changes):
            report = dict(processes=[dict(process, **changes)])
            check_player(page, report, 'NV12', 'va-api')

        with contextlib.redirect_stdout(io.StringIO()) as output:
            check()
        self.assertIn('produced NV12', output.getvalue())
        with self.assertRaisesRegex(SystemExit, 'one connected video'):
            check(team=94)
        for elements in ([], [dict(element, connected=False)], [dict(element, document='other')],
                         [element, element], [dict(element, player='none')]):
            with self.subTest(elements=elements), self.assertRaisesRegex(SystemExit, 'one connected video'):
                check(media=dict(elements=elements))
        for changes, message in ((dict(pixelFormat='BGRA'), 'saw BGRA'),
                                 (dict(videoDecoder='software'), 'saw software'),
                                 (dict(decodedFrames=0), 'decoded frames')):
            with self.subTest(changes=changes), self.assertRaisesRegex(SystemExit, message):
                check(media=dict(elements=[dict(element, player=dict(player, **changes))]))

        page['url'] = 'http://localhost/video-planes.html?grid&file=mse-avc-480-full-709.mp4'
        element['document'] = page['url']
        with self.assertRaisesRegex(SystemExit, 'Media Source'):
            check()
        video = dict(pixelFormat='NV12', decoder='H.264 (VA-API)', presentedFrames=1)
        element['player'] = dict(engine='Haiku MSE', video=video)
        with contextlib.redirect_stdout(io.StringIO()) as output:
            check()
        self.assertIn('produced NV12', output.getvalue())
        for changes, message in ((dict(pixelFormat='BGRA'), 'saw BGRA'),
                                 (dict(decoder='software'), 'saw software'),
                                 (dict(presentedFrames=0), 'decoded frames')):
            with self.subTest(changes=changes), self.assertRaisesRegex(SystemExit, message):
                element['player']['video'] = dict(video, **changes)
                check()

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


    def measure(self, api='webgl', fault=None):
        measured = False
        title = 'Running' if api == 'webgpu' else 'WebGL display throughput'

        def answer(tool, args, timeout):
            nonlocal measured
            if tool == 'tabs':
                page = dict(url=f'http://localhost/{api}-display.html?height=1080', selected=True,
                            loading=False, title=title, id='1.2', webProcess=93, view=dict(hidden=False))
                if measured and fault == 'hidden':
                    page['view']['hidden'] = True
                if measured and fault == 'web':
                    page['webProcess'] = 94
                result = dict(windows=[dict(tabs=[page])])
            elif tool == 'summit_info':
                result = dict(processes=[dict(role='gpu', team=99 if measured and fault == 'gpu' else 88)])
            elif tool == 'evaluate':
                self.assertEqual(args['expression'], 'measurement()' if measured else 'begin()')
                data = dict(frames=132, elapsed=2, fps=66, width=1920, height=1080, lost=fault == 'lost')
                if fault == 'inconsistent':
                    data['frames'] = 137
                result = dict(value=data if measured else 1)
            elif tool == 'processes':
                self.assertEqual(args['sample_ms'], 2000)
                measured = True
                cpu = [dict(team=93, cores=0.36), dict(team=88, cores=0.30)]
                result = dict(sampleMs=2000, processes=cpu[:1] if fault == 'cpu' else cpu)
            elif tool == 'frame_stats':
                self.assertEqual(args, dict(tab='1.2', seconds=2))
                frames = {'view': 0, 'overflow': 1024}.get(fault, 120)
                result = dict(frames=dict(windowSeconds=2, frames=frames, fps=frames / 2))
            else:
                self.assertEqual(tool, 'logs')
                marker = args['filter']
                if 'GL renderer' in marker:
                    marker += 'Mesa' if measured and fault == 'driver' else 'zink Intel'
                elif 'read-only' in marker and fault == 'mapping':
                    marker = ''
                return {'content': [dict(type='text', text=marker)]}
            return {'content': [dict(type='text', text=json.dumps(result))]}

        return json.loads(self.run_tool(answer, ['--measure-display', api, '--seconds', '2',
                                                 '--require-renderer', 'zink', '--require-reused-mapping']))

    def test_draws_and_delivery(self):
        for api in ('webgl', 'webgpu'):
            with self.subTest(api=api):
                sample = self.measure(api)
                self.assertEqual(sample['renderer'], 'zink Intel')
                self.assertEqual((sample['fps'], sample['viewFps']), (66, 60))
                self.assertEqual((sample['webPercent'], sample['gpuPercent']), (36, 30))
                self.assertEqual(sample['cpuMsPerFrame'], 10)
                self.assertEqual(sample['cpuMsPerViewFrame'], 11)

    def test_incomplete_samples(self):
        for fault, reason in [('hidden', 'changed'), ('web', 'changed'), ('gpu', 'changed'),
                              ('lost', 'lost context'), ('cpu', 'CPU sample'), ('view', 'No frames'),
                              ('driver', 'renderer changed'), ('mapping', 'mapping was reused'),
                              ('inconsistent', 'intervals'), ('overflow', 'shorter sample')]:
            with self.subTest(fault=fault), self.assertRaisesRegex(SystemExit, reason):
                self.measure(fault=fault)


if __name__ == '__main__':
    unittest.main()
