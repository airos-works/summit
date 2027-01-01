"""Synthetic simulator crash reports for the Apple smoke runner."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/apple'))
from smoke import crash_summary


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
