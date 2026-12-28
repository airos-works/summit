#!/usr/bin/env python3
"""The measurements of desktop-compare, inside the container (run.py starts it). Every result is a line of
/out/samples.jsonl: {"browser", "round", "what", "value", ...}; report.py makes the tables.

times     per round and browser, the order alternating:
            cold.*    start with a new profile and a page on the command line
            start.*   the command alone, with a copy of a profile that was used before (the template) and quit with one
                      page open, which both browsers open again
              window  the command until the first frame in which a window covers most of the screen
              page    the command until the first frame with the page's colour on at least 30 % of the screen
            link      the command with a page's address while the browser runs, until that page is on the screen (6)
            link.later  the same after a tab has gone from one site to another once (WebKit prepares processes from then on)
            switch    Ctrl+digit until the frame with the other tab's page, among 7 loaded tabs (12)
            newtab.*  Ctrl+T: first and done, the first and the last frame that change at least 1 % of the screen (5)
            newwindow.*  Ctrl+N: the same, on the new window (3)
            quit      SIGTERM to the main process until every process has ended
          A session's value is the median of its repetitions.
memory    Pss of every process of the browser with 1 and with 20 tabs, after 30 and 60 s
idle      CPU time and wakeups (voluntary context switches of every thread) over 60 s, 1 and 20 tabs
background  memory and idle, and again after 10 minutes on a workspace that is not shown, with the 20 tabs
speedometer  Speedometer 3.1 from tools/bench/serve-speedometer.py, one run in a new session of a copy of the template
motionmark  MotionMark 1.3.1, using the same start and result collection as tools/pgo/serve.py
size      the installed files

The machine's other work: "others" is what other processes used of this container's CPUs while a session ran, "stalled"
how much of that time a thread here waited for a CPU, "load" the machine's load average. A round in which either
browser's session had more than --max-others percent is marked loaded and run again (at most --repeats extra rounds).
A session in which a page or window never came is written as "failed" with the reason, a screenshot is kept, and its
round runs again too: count them.
"""
import argparse
import json
import os
import statistics
import subprocess
import time

import desktop as D
import fixtures

TEMPLATES = '/templates'
SETTLE = 1.0


class Measurement:
    def __init__(self, args):
        self.args = args
        self.log = open('/out/browser.log', 'ab')
        self.out = open('/out/samples.jsonl', 'a')
        fixtures.start()
        self.desk = D.Desktop(args.size, args.renderer, self.log)
        self.screen = self.desk.screen
        self.browsers = [D.browser(name) for name in args.browsers.split(',')]
        for option in getattr(args, 'browser_env', []):
            name, _, setting = option.partition(':')
            key, equals, value = setting.partition('=')
            browser = next((b for b in self.browsers if b.name == name), None)
            if not browser or not equals or not key.startswith('SUMMIT_') or not key.isascii() or not key.isidentifier():
                raise ValueError(f'expected BROWSER:SUMMIT_KEY=VALUE for a selected browser, got {option}')
            browser.env[key] = value
        self.samples, self.name, self.turn = [], '-', -1
        self.engines = {}
        self.check_builds()
        versions = subprocess.run(['dpkg-query', '-W', '-f', '${Package} ${Version}\n', 'summit-browser', 'ardia', 'sway'],
                                  capture_output=True, text=True).stdout.split('\n')
        self.write([{'what': 'conditions', 'value': None, 'date': time.strftime('%Y-%m-%d'), 'versions': [v for v in versions if v],
                     'switches': {b.name: b.env for b in self.browsers if b.env},
                     'size': args.size, 'cpus': len(os.sched_getaffinity(0)), 'kernel': os.uname().release}])

    def check_builds(self):
        """Before anything is measured: every Summit has an engine with a build ID, the one of --expect, and no two the
        same engine unless --same-engine says that a switch is compared."""
        ids = {b.name: b.engine for b in self.browsers if b.name.startswith('summit')}
        for pair in getattr(self.args, 'expect', None) or []:
            name, wanted = pair.split('=', 1)
            if len(wanted) < 8 or not (ids.get(name) or '').startswith(wanted):
                raise D.WrongEngine(f'{name} has the engine {ids.get(name)}, not {wanted}')
        if None in ids.values():
            raise D.WrongEngine(f'an engine without a build ID: {ids}')
        if len(set(ids.values())) < len(ids) and not getattr(self.args, 'same_engine', False):
            raise D.WrongEngine(f'the same engine more than once (--same-engine, if a switch is compared): {ids}')

    def write(self, samples):
        for s in samples:
            self.out.write(json.dumps(s) + '\n')
            print(json.dumps({k: v for k, v in s.items() if k not in ('all', 'threads', 'each')}), flush=True)
        self.out.flush()

    def add(self, what, value, **more):
        self.samples.append({'browser': self.name, 'round': self.turn, 'what': what,
                             'value': None if value is None else round(value, 3), **more})

    def rounds(self, session):
        """Runs session(browser) for every browser in every round, and the rounds that other work disturbed again."""
        for browser in self.browsers:
            self.template(browser)
        done = self.turn = 0
        while done < self.args.rounds and self.turn < self.args.rounds + self.args.repeats:
            kept, worst, failed = [], 0, False
            for browser in self.browsers if self.turn % 2 == 0 else self.browsers[::-1]:
                self.wait_for_quiet()
                self.samples, self.name = [], browser.name
                others = D.Others()
                try:
                    session(browser)
                except RuntimeError as error:  # kept as a result of its own; the round runs again
                    failed = True
                    self.desk.stop()
                    self.samples = []
                    self.add('failed', 1, why=str(error))
                condition = {'others': others.percent(), 'stalled': others.stalled(), 'load': round(os.getloadavg()[0], 1)}
                worst = max(worst, condition['others'])
                kept += [{**s, **condition} for s in self.samples]
            loaded = worst > self.args.max_others
            self.write([{**s, 'loaded': loaded} for s in kept])
            done += not loaded and not failed
            self.turn += 1

    def wait_for_quiet(self):
        """Up to --quiet-wait minutes for a moment in which others use little of these CPUs."""
        end = time.monotonic() + 60 * self.args.quiet_wait
        while time.monotonic() < end:
            others = D.Others()
            time.sleep(10)
            if others.percent() < self.args.max_others / 2:
                return

    # ---

    def fail(self, text):
        self.desk.shot(f'/out/failed-{self.name}.png')
        raise RuntimeError(f'{self.name}: {text}')

    def start(self, browser, template, *arguments):
        """Starts it; returns (window, page 1) in ms."""
        self.desk.fresh_home(browser, template)
        time.sleep(0.5)
        t = self.desk.run(browser, *arguments)
        window = self.screen.wait(lambda e: e['ev'] == 'frame' and e['colors'].get(D.DESKTOP, 0) < 0.5, t, 60)
        page = self.screen.color(fixtures.color(1), t, 60)
        if not page:
            self.fail('page 1 never came on the screen')
        self.note_engine(browser)
        return window['t'] - t, page - t

    def note_engine(self, browser):
        """Which engine the processes have now: checked at every start, written when it is new."""
        found = D.check_engine(browser)
        if found and not set(found) <= set(self.engines.get(browser.name, {})):
            self.engines[browser.name] = {**self.engines.get(browser.name, {}), **found}
            self.write([{'what': 'engine', 'value': None, 'browser': browser.name, 'engine': browser.engine, 'processes': sorted(self.engines[browser.name])}])

    def template(self, browser):
        folder = f'{TEMPLATES}/{browser.name}'
        if not os.path.isdir(folder):
            self.name = browser.name
            self.start(browser, None, fixtures.url(1))
            time.sleep(self.args.warm_up)
            # What really ran, for the report: Summit has two interfaces.
            self.write([{'what': 'program', 'value': None, 'browser': browser.name,
                         'program': sorted({D.read(f"/proc/{w['pid']}/comm").strip() for w in self.desk.windows()})}])
            self.desk.stop()
            subprocess.run(['cp', '-a', D.HOME, folder], check=True)
        return folder

    def open_typed(self, n):
        """Opens page n in a new tab the way a person does: Ctrl+T, the address, Enter."""
        t = self.screen.key('ctrl+t')
        if not self.screen.wait(lambda e: e['ev'] == 'frame' and e['changed'] > 0.1, t, 30):
            self.fail('Ctrl+T showed nothing')
        self.type_address(n, t)

    def type_address(self, n, t):
        self.screen.quiet(0.4, 5)
        self.screen.type(fixtures.url(n).removeprefix('http://'))
        time.sleep(0.5)
        self.screen.key('delete')  # what the address field completed
        self.screen.key('enter')
        if not self.screen.color(fixtures.color(n), t, 30):
            self.fail(f'page {n} never came on the screen')
        self.screen.quiet(0.4, 5)

    def reaction(self, keys):
        """The first and the last frame after some keys that change at least 1 % of the screen, in ms."""
        t = self.screen.key(keys)
        if not self.screen.wait(lambda e: e['ev'] == 'frame' and e['changed'] >= 0.01, t, 20):
            self.fail(f'{keys} showed nothing')
        time.sleep(0.6)
        self.screen.quiet(0.5, 5, 0.01)
        frames = [f for f in self.screen.frames(t) if f['changed'] >= 0.01]
        return frames[0]['t'] - t, frames[-1]['t'] - t

    # ---

    def times(self, browser):
        window, page = self.start(browser, None, fixtures.url(1))
        self.add('cold.window', window)
        self.add('cold.page', page)
        time.sleep(2)
        self.desk.stop()
        window, page = self.start(browser, self.template(browser))
        self.add('start.window', window)
        self.add('start.page', page)
        time.sleep(5)
        self.actions(browser)
        self.note_engine(browser)
        t = D.now()
        clean = self.desk.stop()
        self.add('quit', self.desk.ended - t, clean=clean)

    def record(self, what, values):
        values = [v for v in values if v is not None]
        self.add(what, statistics.median(values) if values else None, all=[round(v, 1) for v in values])

    def link(self, browser, n):
        """Opens page n as another application does, and returns the time until it shows."""
        self.screen.quiet(SETTLE, 10)
        t = self.desk.run(browser, fixtures.url(n))
        painted = self.screen.color(fixtures.color(n), t, 20)
        if not painted:
            self.fail(f'link {n} never came on the screen')
        return painted - t

    def actions(self, browser):
        self.record('link', [self.link(browser, n) for n in range(2, 8)])
        self.screen.quiet(SETTLE, 10)
        # Which digit shows which page: look, untimed (and every page has been shown once).
        pages = {}
        for digit in range(1, 9):
            self.screen.key(f'ctrl+{digit}')
            time.sleep(0.7)
            colors = self.screen.now_showing()['colors']
            shown = [n for n in range(1, 8) if colors.get(fixtures.color(n), 0) >= 0.3]
            if shown and shown[0] not in pages.values():
                pages[digit] = shown[0]
        if len(pages) < 6:
            self.fail(f'Ctrl+digit shows only {pages}')
        digits, switches = sorted(pages), []
        self.screen.key(f'ctrl+{digits[0]}')
        for i in range(12):
            self.screen.quiet(0.5, 5)
            digit = digits[(i + 1) * 3 % len(digits)]
            t = self.screen.key(f'ctrl+{digit}')
            shown = self.screen.color(fixtures.color(pages[digit]), t, 5)
            switches.append(shown and shown - t)
        self.record('switch', switches)
        # Once a tab has gone from one site to another, WebKit keeps a process ready for the next page.
        self.screen.quiet(SETTLE, 10)
        t = self.screen.key('ctrl+l')
        self.screen.wait(lambda e: e['ev'] == 'frame' and e['changed'] > 0.0005, t, 5)
        self.type_address(8, t)
        self.record('link.later', [self.link(browser, n) for n in range(9, 15)])
        tabs, windows = [], []
        for _ in range(5):
            self.screen.quiet(SETTLE, 10)
            tabs.append(self.reaction('ctrl+t'))
            self.screen.key('ctrl+w')
            time.sleep(1)
        for _ in range(3):
            self.screen.quiet(SETTLE, 10)
            before = len(self.desk.windows())
            windows.append(self.reaction('ctrl+n'))
            if len(self.desk.windows()) != before + 1:
                self.fail('Ctrl+N made no window')
            self.desk.swaymsg('[con_id=__focused__]', 'kill')
            time.sleep(1.5)
        for what, seen in (('newtab', tabs), ('newwindow', windows)):
            self.record(f'{what}.first', [s[0] for s in seen])
            self.record(f'{what}.done', [s[1] for s in seen])

    # ---

    def use(self, tabs, seconds=60):
        a, t = D.usage(self.desk.browser_pids()), time.monotonic()
        time.sleep(seconds)
        used = D.usage_between(a, D.usage(self.desk.browser_pids()), time.monotonic() - t)
        self.add(f'idle.cpu.{tabs}', used['cpu_percent'], threads=used['threads'])
        self.add(f'idle.wakeups.{tabs}', used['wakeups_per_s'])

    def weigh(self, tabs):
        found = D.memory(self.desk.browser_pids())
        self.add(f'memory.{tabs}', found['pss'], private=found['private'], processes=found['processes'], each=found['each'])

    def resources(self, browser):
        memory, idle, background = (self.args.what in w for w in (('memory', 'background'), ('idle', 'background'), ('background',)))
        self.start(browser, self.template(browser))
        time.sleep(30)
        if memory:
            self.weigh('1')
        if idle:
            self.use('1')
        for n in range(2, 21):
            self.open_typed(n)
        time.sleep(60)
        if memory:
            self.weigh('20')
        if idle:
            self.use('20')
        if background:
            self.desk.swaymsg('workspace', '2')
            time.sleep(600)
            self.weigh('background')
            self.use('background')
            self.desk.swaymsg('workspace', '1')
            time.sleep(1)
        self.desk.shot(f'/out/{self.what}-{self.name}.png'.replace('@', '-')) if self.turn == 0 else None
        self.desk.stop()

    def benchmark(self, browser):
        port = 8931
        name = self.args.what
        folder = f'/out/{name}/{self.turn}-{browser.name}'
        if name == 'motionmark':
            command = ['/src/tools/pgo/serve.py', folder, '--motionmark', '/motionmark']
            path, result = '__pgo/segment/motionmark', 'motionmark-1.json'
        else:
            command = ['/src/tools/bench/serve-speedometer.py', '--source', '/speedometer', '--out-dir', folder]
            path, result = '?startAutomatically=true', 'result.json'
        filename = f'{folder}/{result}'
        if os.path.exists(filename):
            raise FileExistsError(filename)
        server = subprocess.Popen(['python3', '-B', *command, '--port', str(port)], stdout=self.log, stderr=self.log)
        self.desk.own.add(server.pid)
        try:
            self.start(browser, self.template(browser))
            time.sleep(5)
            self.desk.run(browser, f'http://127.0.0.1:{port}/{path}')
            end = time.monotonic() + 900
            while time.monotonic() < end and not os.path.exists(filename) and server.poll() is None:
                time.sleep(1)
            if not os.path.exists(filename):
                self.fail(f'no {name} result')
            time.sleep(0.5)
            with open(filename) as f:
                data = json.load(f)
            if name == 'motionmark':
                self.add(name, data['score'], frameRate=data['frameRate'])
            else:
                payload = data['payload']
                self.add(name, payload['score']['mean'], viewport=[payload['environment']['innerWidth'], payload['environment']['innerHeight']])
            self.desk.stop()
        finally:
            server.terminate()
            server.wait()
            self.desk.own.discard(server.pid)

    def size(self):
        for browser in self.browsers:
            self.name, self.turn, self.samples = browser.name, 0, []
            sizes = [int(subprocess.run(['du', '-sk', '--apparent-size', folder], capture_output=True, text=True).stdout.split()[0])
                     for folder in browser.folders]
            self.add('size.installed', sum(sizes) / 1024)
            self.write(self.samples)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('what')
    parser.add_argument('--browsers', default='summit,ardia')
    parser.add_argument('--rounds', type=int, default=10)
    parser.add_argument('--size', default='1280x800')
    parser.add_argument('--renderer', default='gles2')
    parser.add_argument('--max-others', type=float, default=25)
    parser.add_argument('--quiet-wait', type=float, default=1)
    parser.add_argument('--repeats', type=int, default=10)
    parser.add_argument('--expect', action='append', default=[], metavar='BROWSER=BUILDID')
    parser.add_argument('--browser-env', action='append', default=[])
    parser.add_argument('--same-engine', action='store_true')
    parser.add_argument('--warm-up', type=float, default=90,
                        help='seconds the first start of a new profile runs on: both prepare their filter lists then')
    args = parser.parse_args()
    m = Measurement(args)
    m.what = args.what
    if args.what == 'size':
        m.size()
    else:
        m.rounds({'times': m.times, 'speedometer': m.benchmark, 'motionmark': m.benchmark}.get(args.what, m.resources))


if __name__ == '__main__':
    main()
