"""Offline checks for the three-target Haiku PGO workload."""

from pathlib import Path
import runpy
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
WORKLOAD = runpy.run_path(str(ROOT / 'tools/bench/pgo-haiku.py'))


class WorkloadTests(unittest.TestCase):
    def setUp(self):
        self.run_data = {
            'benchmark': 'Speedometer 3.1',
            'instrumented': False,
            'displayed': {'score': '5.11', 'valid': 'valid'},
            'params': {'suites': []},
            'score': {'mean': 5.107},
            'environment': {'visibilityState': 'visible', 'crossOriginIsolated': True},
            'measuredValuesList': [{'tests': dict.fromkeys(range(20))} for _ in range(10)],
        }

    def test_full_run_keeps_unrounded_score(self):
        result = WORKLOAD['check_result'](self.run_data)
        self.assertEqual(result['score'], 5.107)
        self.assertEqual(result['displayed']['score'], '5.11')

    def test_invalid_scores_do_not_enter_comparison(self):
        for field, value in [
            ('benchmark', 'Speedometer 3.0'),
            ('instrumented', True),
            ('displayed', {'valid': 'invalid'}),
            ('score', {'mean': 0}),
            ('params', {'suites': ['Editor-TipTap']}),
            ('environment', {'visibilityState': 'hidden', 'crossOriginIsolated': True}),
            ('environment', {'visibilityState': 'visible', 'crossOriginIsolated': False}),
            ('measuredValuesList', self.run_data['measuredValuesList'][:9]),
        ]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                WORKLOAD['check_result']({**self.run_data, field: value})
        self.run_data['measuredValuesList'][3]['tests'].pop(0)
        with self.assertRaises(ValueError):
            WORKLOAD['check_result'](self.run_data)

    @patch('time.sleep')
    def test_scroll_must_move_the_page(self, _sleep):
        page = dict(host='developer.mozilla.org', type='text/html', ready='complete',
                    height=10000, viewport=538, y=0)

        def call(tool, **kwargs):
            if tool == 'evaluate':
                return {'value': 0 if kwargs['expression'] == 'scrollY' else page}
            if tool == 'frame_stats':
                return {'frames': {'frames': 42}}

        with self.assertRaisesRegex(ValueError, 'No measured scroll'):
            WORKLOAD['visit'](call, WORKLOAD['MDN'], False)
        page['type'] = 'text/plain'
        with self.assertRaisesRegex(ValueError, 'did not load'):
            WORKLOAD['visit'](call, WORKLOAD['MDN'], False)

    @patch('time.sleep')
    def test_training_mix(self, _sleep):
        steps = []

        def call(tool, **kwargs):
            if tool == 'scroll':
                steps.append(kwargs['dy'])
            if tool == 'evaluate':
                return {'value': 850 if kwargs['expression'] == 'scrollY' else {'y': 0}}

        self.assertEqual(len(set(WORKLOAD['SITES'])), 14)
        result = WORKLOAD['visit'](call, WORKLOAD['PYTHON'], True)
        self.assertEqual(steps, [5] * 6 + [-10] * 3)
        self.assertEqual(result['distance'], 850)


if __name__ == '__main__':
    unittest.main()
