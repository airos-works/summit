"""Offline checks for the Speedometer mark CPU report."""
import contextlib
import io
import json
from pathlib import Path
import re
import runpy
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PROFILE = runpy.run_path(str(ROOT / 'tools/bench/mark-cpu.py'))
steps = PROFILE['steps']


def mark(name, wall, thread, process):
    return f'[web] SummitMarkCPU pid=3 origin=125 wall={wall} thread={thread} process={process} name={name}\n'


class MarkCPUTests(unittest.TestCase):
    def setUp(self):
        self.result = {
            'benchmark': 'Speedometer 3.1',
            'params': {'iterationCount': 1},
            'metrics': {
                'Charts-chartjs/Draw scatter/Sync': {'values': [3.98]},
                'Charts-chartjs/Draw scatter/Async': {'values': [6.0]},
            },
        }
        self.log = [
            mark('iteration-start', 100, 10, 50),
            mark('Charts-chartjs.Draw scatter-start', 1000, 500, 1000),
            mark('Charts-chartjs.Draw scatter-sync-end', 5000, 3500, 9000),
            mark('Charts-chartjs.Draw scatter-async-start', 5400, 3900, 9400),
            mark('Charts-chartjs.Draw scatter-async-end', 11400, 4900, 10400),
            mark('iteration-end', 12000, 5100, 10600),
        ]

    def test_collector_labels_diagnostic_results(self):
        state = runpy.run_path(str(ROOT / 'tools/pgo/serve.py'))['State']
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            for diagnostic in (False, True):
                state(out, instrumented=diagnostic).record('speedometer', {'instrumented': False})
                result = json.loads((out / 'speedometer-1.json').read_text())
                self.assertIs(result['instrumented'], diagnostic)

    def test_only_scored_intervals_and_overlapping_cpu(self):
        sync, other = steps({'payload': self.result}, ['noise'] + self.log)
        self.assertEqual(sync[:14], (1, 'Charts-chartjs', 'Draw scatter', 'Sync', 3.98, 4, 3, 1, 5, 3, 1000, 5000, None, None))
        self.assertEqual(other[:14], (1, 'Charts-chartjs', 'Draw scatter', 'Async', 6, 6, 1, 5, 0, 3, 5400, 11400, None, None))

    def test_rendering_peaks_exclude_gaps_and_nested_style(self):
        style = 'Summit style phases: wall=11.1 document=0x11 total=7.2 resolve=2.0'
        layout = 'Summit document layout: wall=11.1 document=0x11 total=13 style=7.2 layout=5.1 compositing=0'
        log = self.log[:2] + [style, style, layout] + self.log[2:3] + [layout] + self.log[3:]
        sync, other = steps(self.result, log)
        self.assertEqual((sync.max_style_ms, sync.max_layout_ms), (7.2, 5.1))
        self.assertEqual((other.max_style_ms, other.max_layout_ms), (None, None))

    def test_raster_wait_uses_only_the_page_thread_and_longest_call(self):
        wait = ('Summit raster sync pid=3 main=1 start=5500 end=11000 '
                'queue=0.250 context=0.500 task=4.500 resume=0.250')
        log = self.log[:4] + [wait.replace('main=1', 'main=0'), wait.replace('pid=3', 'pid=4')] + self.log[4:]
        self.assertIsNone(steps(self.result, log)[1].max_raster_sync_ms)
        log[4:4] = [wait, wait.replace('end=11000', 'end=10500')]
        sync, other = steps(self.result, log)
        self.assertIsNone(sync.max_raster_sync_ms)
        self.assertEqual(other.max_raster_sync_ms, 5.5)
        self.assertEqual(other.task_ms, 4.5)

    def test_probe_waits_and_fallbacks_are_separate_from_raster_work(self):
        probe = 'Summit raster probe pid=3 main=1 start=5500 end=11000 timeout=0'
        expired = 'Summit raster probe pid=3 main=1 start=11100 end=11100 timeout=1'
        log = self.log[:4] + [probe, expired, expired.replace('pid=3', 'pid=4'),
                              expired.replace('main=1', 'main=0'), expired] + self.log[4:]
        sync, other = steps(self.result, log)
        self.assertEqual((sync.max_raster_probe_ms, sync.raster_timeouts), (None, 0))
        self.assertEqual((other.max_raster_probe_ms, other.raster_timeouts), (5.5, 2))
        self.assertIsNone(other.max_raster_sync_ms)

    def counter_log(self):
        counts = [(0, 0, 0, 0, 0, 0), (4, 3, 1, 0, 3, 0), (10, 8, 4, 1, 9, 2),
                  (20, 11, 5, 2, 20, 3), (22, 11, 5, 2, 25, 4), (22, 11, 5, 2, 25, 4)]
        return [line.replace(' name=', (' elements=%d lookups=%d full=%d partial=%d blocks=%d repeated=%d name=' % values))
                for line, values in zip(self.log, counts)]

    def rendering_counts(self, step):
        return (step.element_resolutions, step.declaration_lookups, step.full_hits, step.partial_hits,
                step.block_layouts, step.repeated_child_layouts)

    def test_rendering_counters_exclude_gaps_and_support_older_engines(self):
        self.assertIsNone(steps(self.result, self.log)[0].element_resolutions)
        sync, other = steps(self.result, self.counter_log())
        self.assertEqual(self.rendering_counts(sync), (6, 5, 3, 1, 6, 2))
        self.assertEqual(self.rendering_counts(other), (2, 0, 0, 0, 5, 1))
        self.assertIsNone(sync.max_raster_sync_ms)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            PROFILE['report']([sync, other])
        self.assertIn('full hits 60.0%', out.getvalue())
        self.assertIn('full hits n/a', out.getvalue())

    def test_rendering_counters_with_raster_events(self):
        log = self.counter_log()
        log[4:4] = [
            'Summit raster probe pid=3 main=1 start=5500 end=5600 timeout=1',
            'Summit raster sync pid=3 main=1 start=5600 end=11100 '
            'queue=0.250 context=0.500 task=4.500 resume=0.250',
        ]
        other = steps(self.result, log)[1]
        self.assertEqual((other.max_raster_sync_ms, other.task_ms), (5.5, 4.5))
        self.assertEqual((other.max_raster_probe_ms, other.raster_timeouts), (0.1, 1))
        self.assertEqual(self.rendering_counts(other), (2, 0, 0, 0, 5, 1))

    def test_direct_svg_hits_are_a_subset_of_partial_hits(self):
        self.assertIsNone(steps(self.result, self.counter_log())[0].direct_svg_hits)
        log = [line.replace(' name=', f' svg={value} name=')
               for line, value in zip(self.counter_log(), [0, 0, 1, 1, 1, 1])]
        rows = steps(self.result, log)
        self.assertEqual([r.direct_svg_hits for r in rows], [1, 0])
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            PROFILE['report'](rows)
        self.assertIn('partial 1 (direct SVG 1)', out.getvalue())
        with self.assertRaisesRegex(ValueError, 'more direct SVG hits'):
            steps(self.result, [line.replace('svg=1', 'svg=2') for line in log])
        log[2] = self.counter_log()[2]
        with self.assertRaisesRegex(ValueError, 'inconsistent rendering'):
            steps(self.result, log)

    def test_cached_style_updates_and_invalidation_counts(self):
        old = [line.replace(' name=', ' svg=0 rects=0 rectUpdateNS=0 rectElements=0 rectBlocks=0 name=')
               for line in self.counter_log()]
        self.assertIsNone(steps(self.result, old)[0].invalidation_queries)
        counts = [(0, 0, 0, 0, 0), (1, 1, 3, 0, 1), (5, 2, 7, 2, 4),
                  (16, 5, 8, 3, 10), (18, 7, 9, 4, 13), (18, 7, 9, 4, 13)]
        log = [line.replace(' name=', ' invalidationQueries=%d invalidationTriggers=%d partialUpdates=%d'
                            ' svgUpdates=%d continuedBoxes=%d name=' % values)
               for line, values in zip(old, counts)]
        log = [line.replace('rectUpdateNS=0', 'rectUpdateNS=1250000') if i >= 2 else line
               for i, line in enumerate(log)]
        sync, other = steps(self.result, log)
        self.assertEqual(sync.bounding_rect_update_ms, 1.25)
        self.assertEqual((sync.invalidation_queries, sync.invalidation_triggers, sync.partial_style_updates,
                          sync.direct_svg_updates, sync.continued_inline_boxes), (4, 1, 4, 2, 3))
        self.assertEqual((other.invalidation_queries, other.invalidation_triggers, other.partial_style_updates,
                          other.direct_svg_updates, other.continued_inline_boxes), (2, 2, 1, 1, 3))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            PROFILE['report']([sync, other])
        self.assertIn('Charts-chartjs invalidation queries 6.0, triggers 3.0, partial updates 5.0,'
                      ' direct SVG updates 3.0, continued boxes 6.0', out.getvalue())
        with self.assertRaisesRegex(ValueError, 'more invalidation triggers'):
            steps(self.result, [line.replace('invalidationQueries=5', 'invalidationQueries=1') for line in log])
        with self.assertRaisesRegex(ValueError, 'more direct SVG updates'):
            steps(self.result, [line.replace('partialUpdates=7', 'partialUpdates=4') for line in log])
        log[2] = old[2]
        with self.assertRaisesRegex(ValueError, 'inconsistent rendering'):
            steps(self.result, log)

    def test_bounding_rect_updates_exclude_gaps(self):
        self.assertIsNone(steps(self.result, self.counter_log())[0].bounding_rect_reads)
        counts = [(0, 0, 0, 0), (1, 500, 1, 1), (4, 1250500, 6, 3),
                  (7, 1350500, 10, 4), (8, 1500500, 11, 5), (8, 1500500, 11, 5)]
        log = [line.replace(' name=', ' svg=0 rects=%d rectUpdateNS=%d rectElements=%d rectBlocks=%d name=' % values)
               for line, values in zip(self.counter_log(), counts)]
        sync, other = steps(self.result, log)
        self.assertEqual((sync.bounding_rect_reads, sync.bounding_rect_update_ms, sync.bounding_rect_elements,
                          sync.bounding_rect_blocks), (3, 1.25, 5, 2))
        self.assertEqual((other.bounding_rect_reads, other.bounding_rect_update_ms), (1, .15))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            PROFILE['report']([sync, other])
        self.assertIn('Charts-chartjs reads 4.0, update CPU 1.40 ms, elements 6.0, block layouts 3.0', out.getvalue())
        with self.assertRaisesRegex(ValueError, 'rendering counter decreased'):
            steps(self.result, [line.replace('rects=4', 'rects=0') for line in log])
        with self.assertRaisesRegex(ValueError, 'more direct SVG hits'):
            steps(self.result, [line.replace('svg=0', 'svg=2') if i >= 2 else line for i, line in enumerate(log)])
        log[2] = self.counter_log()[2].replace(' name=', ' svg=0 name=')
        with self.assertRaisesRegex(ValueError, 'inconsistent rendering'):
            steps(self.result, log)

    def test_inconsistent_counters(self):
        for before, after, message in [('blocks=9', 'blocks=1', 'decreased'),
                                       ('lookups=8', 'lookups=6', 'more declaration hits')]:
            log = self.counter_log()
            log[2] = log[2].replace(before, after)
            with self.assertRaisesRegex(ValueError, message):
                steps(self.result, log)
        log = self.counter_log()
        log[1] = self.log[1]
        with self.assertRaisesRegex(ValueError, 'inconsistent rendering'):
            steps(self.result, log)

    def test_equal_suite_weights(self):
        # 3 of 10 ms and 10 of 100 ms contribute equally to the average.
        sync, other = steps(self.result, self.log)
        slow = sync._replace(suite='Slow', thread_ms=10, wall_ms=100)
        shares = PROFILE['cpu_shares']([sync, other, slow])
        self.assertEqual(shares['Sync', 'Draw scatter'], 20)
        self.assertEqual(shares['Async', 'Draw scatter'], 5)

    def test_missing_process_clock_and_timer_rounding(self):
        self.log[2] = mark('Charts-chartjs.Draw scatter-sync-end', 3999, 3500, -1)
        sync, _ = steps(self.result, self.log)
        self.assertIsNone(sync.other_threads_ms)
        self.assertAlmostEqual(sync.off_cpu_ms, -0.001)

    def test_multiple_iterations(self):
        self.result['params']['iterationCount'] = 2
        for metric in self.result['metrics'].values():
            metric['values'].append(7)
        second = [re.sub(r'(wall|thread|process)=(\d+)', lambda m: f'{m[1]}={int(m[2]) + 20000}', line)
                  for line in self.log]
        rows = steps(self.result, self.log + second)
        self.assertEqual([(r.iteration, r.benchmark_ms) for r in rows], [(1, 3.98), (1, 6), (2, 7), (2, 7)])
        with self.assertRaises(ValueError):
            steps(self.result, self.log)
        with self.assertRaisesRegex(ValueError, 'clock moved backwards'):
            steps(self.result, self.log * 2)

    def test_reject_ambiguous_or_incomplete_captures(self):
        bad = self.log.copy()
        bad[2] = bad[2].replace('origin=125', 'origin=126')
        for log in [[], self.log[1:], self.log[:-1], self.log * 2, bad,
                    self.log[:3] + self.log[4:], self.log[:3] + self.log[2:]]:
            with self.subTest(log=log), self.assertRaises(ValueError):
                steps(self.result, log)


if __name__ == '__main__':
    unittest.main()
