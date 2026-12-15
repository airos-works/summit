"""Checks for the privacy results required by the Haiku package VM."""
from pathlib import Path
import runpy
import unittest


TEST = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'tools/privacy-selftest.py'))
verify = TEST['verify']


class PrivacySelfTest(unittest.TestCase):
    def setUp(self):
        self.checks = [dict(id=name, expected=True, status='protected') for name in sorted(TEST['REQUIRED'])]
        self.checks.append(dict(id='seen', expected=False, status='info'))
        self.result = dict(finished=True, settings={'private': False}, failures=[], checks=self.checks)

    def test_complete(self):
        self.assertEqual(verify(self.result, False, True), [])
        self.result['settings']['private'] = True
        self.assertEqual(verify(self.result, True, True), [])
        with self.assertRaises(ValueError):
            verify(self.result, False, True)

    def test_unfinished_or_incomplete(self):
        for changes in [dict(finished=False), dict(checks=[]), dict(checks=self.checks[1:]),
                        dict(checks=self.checks + self.checks[:1]), dict(failures=None)]:
            with self.assertRaises(ValueError):
                verify({**self.result, **changes}, False, True)

    def test_disabled_or_untested(self):
        check = self.checks[0]
        for status in ['off', 'untested']:
            check['status'] = status
            self.assertEqual(verify(self.result, False, False), [])
            self.assertEqual(verify(self.result, False, True), [check['id']])
        check.update(expected=False, status='protected')
        self.assertEqual(verify(self.result, False, True), [check['id']])

    def test_exposed_even_if_summary_omits_it(self):
        self.checks[0]['status'] = 'exposed'
        self.result['failures'] = ['new-protection']
        for strict in [False, True]:
            self.assertEqual(verify(self.result, False, strict), sorted([self.checks[0]['id'], 'new-protection']))


if __name__ == '__main__':
    unittest.main()
