#!/usr/bin/env python3
"""Check results from one run of probe.html?run=NAME&play=all."""
import argparse
import json
from pathlib import Path

CLIPS = {'file': (1920, 1080), 'mp4': (1280, 720), 'webm': (1280, 720),
         'hevc': (1920, 1080), 'av1': (640, 360), 'hls': (1280, 720), 'dash': (1280, 720)}
UHD = {'uhd': (3840, 2160), 'main10': (3840, 2160)}
STREAM_CLIPS = {'mp4', 'av1', 'webm', 'hevc'}


def validate(data, clips, seek, bench, drop_limit, gap_limit=None, fullscreen=False, stream=False,
             background=False, network=False, capture=False, rate=None, splice=False, resize=False, scales=None, rtc=False):
    errors = []

    def check(name, predicate):
        try:
            if predicate(data[name]):
                return
        except (KeyError, TypeError, AttributeError):
            pass
        errors.append(f'{name}: {data.get(name, "missing")}')

    check('page', lambda v: 'Windows NT' in v['ua'] and v['width'] > 0)
    check('complete', lambda v: v is True)
    check('cookies', lambda v: v == [True, True])
    check('storage', lambda v: v['saved'])
    for feature in ('db', 'wasm', 'offscreen'):
        check(feature, lambda v: v is True)
    check('workerResult', lambda v: v == 42)
    check('canvas', lambda v: v == [18, 52, 86, 255])
    def green(v):
        # The canvas can differ by one in one colour channel (#464).
        pixel = v['pixel']
        return (v['picked'] == [0, 255, 0, 255] and len(pixel) == 4 and pixel[3] == 255
                and sum(abs(a - b) for a, b in zip(pixel, v['picked'])) <= 1 and not v['error'] and not v['lost'])
    check('webgl', green)
    check('offlineAudio', lambda v: v['seconds'] >= 5 and v['peak'] > 0)
    check('mse', lambda v: all(v[k] for k in ('mp4', 'webm', 'hevc', 'av1')))
    if bench:
        check('layout', lambda v: v['elements'] == 4000 and v['sum'] > 0)
        check('raf', lambda v: v['seconds'] > 0)
    if rtc:
        check('rtc', lambda v: v.get('host', 0) >= 2 and v.get('exposed') == 0 and v.get('message') == 'ping')
    if capture:
        check('capture', lambda v: v.get('count') == 49 and v.get('pixels') == 49 * 1728 * 972 and not v.get('failure'))
    if splice:
        check('splice-switch', lambda v: 2.9 < v['time'] < 3.1 and v['frames'] >= 48
              and v['sizes'] == [320, 384])
        check('splice-gap', lambda v: 0.10 < v['gap'] < 0.12 and v['time'] > 4.1 and v['frames'] >= 80)
        for case in ('wait', 'delay'):
            check('splice-' + case, lambda v: 0.49 < v['gap'] < 0.51 and 1.93 < v['stopped'] < 2.24
                  and v['time'] > 4.5 and v['frames'] >= 70)
        check('splice-refill', lambda v: 1.93 < v['stopped'] < 2.24 and v['time'] > 4 and v['frames'] >= 70)
    if background:
        def active(sample):
            return sample['ms'] >= 1000 and min(sample['ticks'], sample['frames']) > sample['ms'] / 100

        def throttled(sample):
            return sample['ms'] >= 10000 and sample['frames'] <= 2 and sample['ticks'] <= sample['ms'] / 500

        check('background', lambda v: active(v['before']) and throttled(v['hidden']) and active(v['after']))
    if network:
        for name in ('wait', 'slow', 'hls', 'dash'):
            def valid(sample):
                if sample.get('error') or not sample['idle'] or sample['resumed'] < 0.35:
                    return False
                if name in ('wait', 'slow') and sample['started'] < 4000:
                    return False
                stalls = sample['stalls']
                if name == 'wait':
                    return len(stalls) == 1 and 3000 <= stalls[0] < sample['started']
                return not stalls

            check('network-' + name, valid)
    def resized(intervals):
        sizes = intervals['sizes']
        if len(sizes) < 3:
            return False
        first, last = sizes[0], sizes[-1]
        keys = ('width', 'height', 'videoWidth', 'videoHeight')
        return (all(first[k] == last[k] > 0 for k in keys)
                and any(0 < size['width'] < first['width']
                        and 0 < size['videoWidth'] < first['videoWidth']
                        and 0 < size['videoHeight'] < first['videoHeight']
                        and first['time'] < size['time'] < last['time']
                        for size in sizes[1:-1]))

    def scaled(intervals):
        # Several resize events can accompany a single monitor change.
        # Require a presented frame at each new scale, in order (#604).
        observed = []
        previous = -1
        for sample in intervals['sizes']:
            scale = round(sample['dpr'] * 100)
            if not observed or scale != observed[-1]:
                if sample['time'] <= previous or min(sample['videoWidth'], sample['videoHeight']) <= 0:
                    return False
                observed.append(scale)
                previous = sample['time']
        return observed == scales

    for name, dimensions in clips.items():
        check(name + '-start', lambda v: (v['width'], v['height']) == dimensions)
        if rate is not None:
            check(name + '-start', lambda v: v['rate'] == rate)
            if not seek:
                check(name, lambda v: abs(v['ms'] - data[name + '-start']['ms'] - v['duration'] * 1000 / rate) < 1500)
        if seek:
            check(name + '-seek', lambda v: abs(v['time'] - v['target']) < 0.5)
        check(name, lambda v: not v.get('failure') and not v.get('error') and v['color']
              and (v['width'], v['height']) == dimensions and v['duration'] > 2
              and abs(v['duration'] - v['time']) < 0.25 and v['frames'] > v['dropped'] >= 0)
        if name == 'long':
            check(name, lambda v: v['duration'] > 40)
        if stream and name in STREAM_CLIPS:
            if seek:
                check(name + '-seek', lambda v: v['from'] >= 120 and abs(v['target'] - v['from'] - 32) < 0.01)
                check(name, lambda v: v['time'] >= data[name + '-seek']['time'] + 10)
            else:
                check(name, lambda v: v['duration'] >= 105 and v['time'] >= 105)
        if fullscreen:
            check(name, lambda v: v['fullscreen'] is True)
            check(name + '-intervals', lambda v: v['fullscreen'] == list(dimensions))
        if resize:
            check(name + '-intervals', resized)
        if scales:
            check(name + '-intervals', scaled)
        if scales or gap_limit is not None or name == 'long' or fullscreen or resize or rate is not None:
            samples = data.get(name + '-intervals', {})
            for kind in ('animation', 'video'):
                timing = samples.get(kind) or {}
                gap = timing.get('maxMs')
                count = timing.get('count')
                if not isinstance(count, int):
                    errors.append(f'{name} needs {kind} intervals. Add &timing=1 to the URL.')
                    continue
                if count < 2:
                    errors.append(f'{name} received fewer than two {kind} callbacks ({count})')
                    continue
                if not isinstance(gap, (int, float)):
                    errors.append(f'{name} is missing the maximum gap between {kind} frames')
                    continue
                print(f"  {kind:9} p95 {timing.get('p95Ms')} ms, max {gap} ms")
                if gap_limit is not None and gap > gap_limit:
                    errors.append(f'{name} exceeded {gap_limit} ms between {kind} frames')
        value = data.get(name, {})
        if isinstance(value, dict) and all(isinstance(value.get(k), (int, float)) for k in ('frames', 'dropped', 'ms')):
            print(f"{name:8} {value['frames']:4} frames, {value['dropped']:4} dropped, {value['ms']:.0f} ms")
            if value['dropped'] * 100 > value['frames'] * drop_limit:
                errors.append(f'{name} exceeded {drop_limit}% dropped frames')
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reports', type=Path)
    parser.add_argument('run')
    parser.add_argument('--seek', action='store_true')
    parser.add_argument('--stream', action='store_true')
    parser.add_argument('--background', action='store_true')
    parser.add_argument('--network', action='store_true')
    parser.add_argument('--capture', action='store_true')
    parser.add_argument('--rtc', action='store_true')
    parser.add_argument('--splice', action='store_true')
    parser.add_argument('--bench', action='store_true')
    parser.add_argument('--uhd', action='store_true')
    parser.add_argument('--long', action='store_true')
    parser.add_argument('--video-fullscreen', action='store_true')
    parser.add_argument('--resize', action='store_true', help='Require video frames before, during and after narrowing the window')
    parser.add_argument('--scales', type=int, nargs='+', metavar='PERCENT',
                        help='Expected display scales in playback order, e.g. 100 125 100. Add &resize=1 to the URL.')
    parser.add_argument('--rate', type=float, help='Expected accelerated playback rate')
    parser.add_argument('--max-gap-ms', type=float, help='Optional maximum animation and video frame interval')
    parser.add_argument('--play', help='Comma-separated clip names, as in the URL')
    parser.add_argument('--max-drop-percent', type=float, default=100, help='Optional limit per clip')
    args = parser.parse_args()
    if args.rate is not None and not 1 <= args.rate <= 16:
        parser.error('--rate should be between 1 and 16')
    data = {}
    with args.reports.open(encoding='utf-8') as reports:
        for line in reports:
            item = json.loads(line)
            if item['run'] != args.run:
                continue
            name = item['test']
            if name in data and name not in ('audio', 'fullscreen'):
                parser.error('Duplicate result for ' + name + '. Give each run a unique name.')
            data[name] = item['value']
    clips = CLIPS | UHD if args.uhd else CLIPS
    if args.long:
        clips = clips | {'long': (1920, 1080)}
    if args.play:
        clips = {name: clips[name] for name in args.play.split(',')}
    elif args.background or args.network or args.capture or args.splice or args.rtc:
        clips = {}
    if args.stream and args.seek and STREAM_CLIPS.isdisjoint(clips):
        parser.error('Choose at least one streaming clip from mp4, av1, webm and hevc')
    if (args.resize or args.scales) and not clips:
        parser.error('Choose a clip with --play for the window resize test')
    errors = validate(data, clips, args.seek, args.bench, args.max_drop_percent, args.max_gap_ms,
                      args.video_fullscreen, args.stream, args.background, args.network, args.capture, args.rate, args.splice, args.resize, args.scales, args.rtc)
    if errors:
        raise SystemExit('Failed checks\n' + '\n'.join(errors))
    print(f'{args.run} passed with {len(clips)} clips.' if clips else f'{args.run} passed.')


if __name__ == '__main__':
    main()
