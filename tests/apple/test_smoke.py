"""Simulator launch phases and synthetic crash reports for the Apple smoke runner."""
import json
import os
import shutil
import subprocess
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/apple'))
from smoke import ROOT, crash_summary, install_simulator


class SimulatorLaunchTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        folder = Path(temporary.name).resolve()
        self.app = folder / 'Summit.app'
        self.app.mkdir()
        (folder / 'SDK').write_text('iphonesimulator\n')
        self.launcher = [shutil.copy2(ROOT / 'tools/apple/run.sh', folder / 'run.sh')]
        self.calls = folder / 'calls'
        stub = folder / 'xcrun'
        stub.write_text('#!/bin/bash\nprintf "%s\\n" "$*" >> "$CALLS"\n')
        stub.chmod(0o700)
        self.env = dict(os.environ, PATH=f'{folder}:/usr/bin:/bin', DEVICE='fixture', CALLS=str(self.calls))
        self.env.pop('SUMMIT_SIMULATOR_PHASE', None)

    def test_split_and_normal_launch_match(self):
        install_simulator(self.launcher, self.env)
        installed = f'simctl install fixture {self.app.resolve()}'
        self.assertEqual(self.calls.read_text().splitlines(), [installed])
        arguments = self.launcher + ['--summit-smoke', 'sample']
        subprocess.run(arguments, env=dict(self.env, SUMMIT_SIMULATOR_PHASE='launch'), check=True)
        launch = 'simctl launch --terminate-running-process --console fixture works.airos.summit --summit-smoke sample'
        self.assertEqual(self.calls.read_text().splitlines(), [installed, launch])
        self.calls.write_text('')
        subprocess.run(arguments, env=self.env, check=True)
        self.assertEqual(self.calls.read_text().splitlines(), [installed, launch])

    def test_install_timeout_does_not_launch(self):
        with patch('smoke.subprocess.run', side_effect=subprocess.TimeoutExpired(self.launcher, 180)) as run:
            with self.assertRaisesRegex(SystemExit, 'installation timed out before launch'):
                install_simulator(self.launcher, self.env)
            run.assert_called_once_with(self.launcher, env=dict(self.env, SUMMIT_SIMULATOR_PHASE='install'),
                                        check=True, timeout=180)


class CrashSummaryTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.file = self.folder / 'Summit-test.ips'
        self.header = {'bundleID': 'works.airos.summit'}
        self.report = {
            'pid': 12, 'procPath': '/private/Devices/phone/data/application/Summit',
            'exception': {'type': 'EXC_CRASH', 'signal': 'SIGABRT'},
            'termination': {'namespace': 'SIGNAL', 'code': 6},
            'threads': [{'frames': [{'symbol': 'unrelated'}]},
                        {'triggered': True, 'frames': [{'symbol': 'fault'}, {'imageOffset': 10}]}],
        }

    def summary(self, device='phone', pid=12, started=0):
        self.file.write_text(json.dumps(self.header) + '\n' + json.dumps(self.report))
        return crash_summary(self.folder, device, pid, started)

    def test_matching_thread_only(self):
        self.assertEqual(self.summary(), 'Summit simulator termination: EXC_CRASH SIGABRT SIGNAL code=6\nfault')
        self.report['lastExceptionBacktrace'] = [{'symbol': 'raised'}]
        self.assertEqual(self.summary().splitlines()[1:], ['raised'])

    def test_unrelated_reports(self):
        self.assertIsNone(self.summary(device='pad'))
        self.assertIsNone(self.summary(pid=11))
        self.assertIsNone(self.summary(started=10**11))
        self.header['bundleID'] = 'other.app'
        self.assertIsNone(self.summary())

    def test_partial_report(self):
        self.file.write_text(json.dumps(self.header) + '\n{')
        self.assertIsNone(crash_summary(self.folder, 'phone', 12, 0))


if __name__ == '__main__':
    unittest.main()
