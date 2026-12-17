#!/usr/bin/env python3
"""Paired, interleaved benchmark comparison of two or more Summit builds (#613).

Runs Speedometer 3.1 (default), JetStream 3.0, MotionMark 1.3.2 or a page of
tools/bench/pages that reports a score (--benchmark page --page FILE) in every
build, round after round, in rotated order (A B, B A, ... ; A B C, B C A,
C A B, ...), each run in a freshly started browser with a fresh copy of a
warmed profile, after the machine has settled. It then prints, for every
build against the first one, the paired difference of the score and of each
suite with its 95 % confidence interval (Student's t over the rounds), and
warns when an interval lies wholly below -LOSS % (default 2 %). Every browser
process of the builds under test is ended after each run and at the end.

The browser is driven through Summit's MCP server (docs/mcp.md), started by
the profile each run gets (token and port below). Two kinds of machine:

  airos   air/OS or Haiku over SSH (--ssh): a build is a folder with Summit and
          lib/summit-webkit (an installed copy or a bundle), the profile a
          folder given to --profile.
  linux   a Linux machine or container (--shell, empty for this machine): a
          build is the command that starts Summit (summit-gnome, summit-kde, a
          path); each run gets its own XDG folders, and its processes carry
          SUMMIT_BENCH_RUN so that all of them, sandboxed ones too, are ended.

Configurations (--config):
  defaults    the profile as shipped (content blocker Standard).
  blocker     the same, with Speedometer served at an address where generic
              hiding applies (see below).
  extensions  defaults plus the extensions installed with --xpi (air/OS
              install_extension) or already in --seed: uBlock Origin and
              1Password for the release check. --xpi NAME:PATH installs a
              package or unpacked folder for build NAME only, so one build
              under two names compares extensions (or versions of one).
  off         content blocker off.

Where Speedometer is served decides generic hiding. EasyList excepts
browserbench.org ($generichide), and also 127.0.0.1, localhost, 192.168.*,
10.0.0.* and 10.1.1.*. So by default the page is served at 127.0.0.1 on the
target, forwarded with ssh -R (--tunnel PORT, or this machine itself for a
local Linux target): as on browserbench.org, and a secure context. --config
blocker and --generic-hiding serve it at --host-address instead, which must
be outside those exceptions (10.0.2.2 from a QEMU guest; a host name of this
machine on a LAN): generic hiding then applies, as it does for uBlock Origin.

Speedometer comes from the pristine checkout (serve-speedometer.py, --source)
on this machine. JetStream and MotionMark run from browserbench.org (--url
for another copy) and are read through the page. A build may get extra
environment (--env NAME:VAR=VALUE), so one bundle can be compared with itself
under a switch (testing switches, src/core/TestingSwitches.h: an air/OS bundle folder
keeps them; on Linux add --testing to the build command). --hook CMD runs "CMD start|stop BUILD ROUND" around each
measurement (a profiler, a deliberate slowdown for checking the tool).
--self-test-slowdown NAME=PERCENT checks the tool itself: Speedometer's clock
runs PERCENT faster in build NAME's runs, so every measured time grows by
exactly that much while the real noise stays.

Examples (an air/OS VM whose SSH port is 2272 on this machine):

  python3 tools/bench/compare-builds.py run --out results/rc --target airos \\
      --ssh 'ssh -p 2272 user@127.0.0.1' --tunnel 8931 --work /Data/bench \\
      --build release=/Data/b/release --build candidate=/Data/b/candidate --rounds 8

  ... --config blocker --host-address 10.0.2.2
  ... --config extensions --xpi /Data/xpi/ublock_origin-1.77.4.xpi \\
      --xpi /Data/xpi/1password-8.12.48.25.xpi
  ... --benchmark jetstream            (or motionmark)
  ... --benchmark page --page 'frames.html?frames=60'
  ... --build a=/Data/b/x --build b=/Data/b/x --env b:SUMMIT_PAGE_SCRIPTS=none
  python3 tools/bench/compare-builds.py report results/rc     # the table again
  python3 tools/bench/compare-builds.py report results/rc --base b   # every build against b

Linux, in a container that shares this machine's network, under cage:

  python3 tools/bench/compare-builds.py run --out results/linux --target linux \\
      --shell 'docker exec -i summit-bench' --work /tmp/bench \\
      --mcp-url http://127.0.0.1:7790/mcp --target-env WAYLAND_DISPLAY=wayland-0 \\
      --build release=/opt/a/usr/bin/summit-gnome --build candidate=/opt/b/usr/bin/summit-gnome

Exit status: 0 done, 3 when an interval lies wholly below -LOSS % (a loss),
1 on errors.
"""
import argparse
import json
import math
import os
import pathlib
import shlex
import signal
import socket
import statistics
import subprocess
import sys
import time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE.parent / 'interop2026'))
import mcp  # noqa: E402

TOKEN = 'summit-bench'
# Two-sided 95 % Student's t quantiles by degrees of freedom.
T95 = {1: 12.706, 2: 4.303, 3: 3.182, 4: 2.776, 5: 2.571, 6: 2.447, 7: 2.365, 8: 2.306, 9: 2.262,
       10: 2.228, 11: 2.201, 12: 2.179, 13: 2.160, 14: 2.145, 15: 2.131, 16: 2.120, 17: 2.110,
       18: 2.101, 19: 2.093, 20: 2.086, 25: 2.060, 30: 2.042, 40: 2.021, 60: 2.000, 120: 1.980}
OFFICIAL = {
    'speedometer': 'https://browserbench.org/Speedometer3.1/',
    'jetstream': 'https://browserbench.org/JetStream3.0/',
    'motionmark': 'https://browserbench.org/MotionMark1.3.2/',
}


class BenchmarkError(RuntimeError):
    """The benchmark itself failed: the run is over."""


def log(message):
    print(time.strftime('[%H:%M:%S] ') + message, flush=True)


def t95(df):
    keys = sorted(T95)
    return next((T95[k] for k in keys if k >= df), 1.96)


# ---------------------------------------------------------------- machines

class Target:
    """What differs between air/OS and Linux: shell, launch, ending processes, load."""

    def __init__(self, args):
        self.args = args
        self.work = args.work.rstrip('/')

    def shell(self, command, timeout=120, check=True, data=None):
        result = subprocess.run(self.prefix + [command], input=data, capture_output=True, timeout=timeout)
        out = result.stdout.decode('utf-8', 'replace')
        if check and result.returncode:
            raise RuntimeError(f'target command failed ({result.returncode}): {command}\n'
                               + out + result.stderr.decode('utf-8', 'replace'))
        return out

    def write(self, path, text):
        self.shell(f'mkdir -p {shlex.quote(os.path.dirname(path))} && cat > {shlex.quote(path)}',
                   data=text.encode())

    def copy_tree(self, source, destination):
        q = shlex.quote
        self.shell(f'rm -rf {q(destination)} && mkdir -p {q(os.path.dirname(destination))} && '
                   f'cp -a {q(source)} {q(destination)} && rm -f {q(destination)}/lock', timeout=600)

    def environment(self, env):
        return ' '.join(f'{name}={shlex.quote(value)}' for name, value in env.items())

    def window(self, client):
        pass

    def quit(self, client):
        pass


class AirOS(Target):
    """air/OS or Haiku over SSH. Builds are folders; ps names a team by its image path."""

    def __init__(self, args):
        super().__init__(args)
        self.prefix = shlex.split(args.ssh)

    def profile_json(self, profile):
        return f'{profile}/profile.json'

    def launch(self, build, profile, url, env, log_path, run_id):
        command = (f'cd {shlex.quote(self.work)} || exit 1; {self.environment(env)} '
                   f'{shlex.quote(build.rstrip("/") + "/Summit")} --profile {shlex.quote(profile)} {shlex.quote(url)} '
                   f'> {shlex.quote(log_path)} 2>&1 < /dev/null &')
        self.shell(command)

    def teams(self, builds):
        # ps prints the image path first and the team id fourth from the end.
        conditions = ' || '.join(f'index($1, "{b.rstrip("/")}/") == 1' for b in builds)
        out = self.shell(f"ps | awk '{conditions} {{print $(NF-3)}}'", check=False)
        return [line for line in out.split() if line.isdigit()]

    def end_processes(self, builds):
        for attempt in range(5):
            teams = self.teams(builds)
            if not teams:
                return True
            self.shell('kill -9 ' + ' '.join(teams) + ' 2>/dev/null; sleep 1', check=False)
        return not self.teams(builds)

    def other_browsers(self, builds):
        out = self.shell("ps | awk '$1 ~ /\\/Summit$/ {print $1, $(NF-3)}'", check=False)
        ours = tuple(b.rstrip('/') + '/' for b in builds)
        return [line for line in out.splitlines() if line and not line.startswith(ours)]

    def load(self, client):
        data = call(client, 'cpu', {})
        return data.get('totalLoad', 0.0), [(t.get('args', '')[:60], t.get('cores')) for t in data.get('busiestTeams', [])[:3]]

    def browser_team(self, client):
        browser = [p for p in call(client, 'processes', {}).get('processes', []) if p.get('role') == 'browser']
        return browser[0]['team'] if browser else None

    def quit(self, client):
        team = self.browser_team(client)
        if team:
            self.shell(f'hey {team} quit', check=False, timeout=30)
            for _ in range(20):
                time.sleep(1)
                if not self.teams(self.args.all_build_paths):
                    return

    def window(self, client):
        team = self.browser_team(client)
        if team and self.args.window:
            left, top, right, bottom = self.args.window.split(',')
            self.shell(f'hey {team} set Frame of Window 0 to "BRect({left},{top},{right},{bottom})"',
                       check=False)


class Linux(Target):
    """A Linux machine or container. Builds are commands; XDG folders per run."""

    def __init__(self, args):
        super().__init__(args)
        self.prefix = shlex.split(args.shell or '') + ['sh', '-c']

    def profile_json(self, profile):
        return f'{profile}/config/summit/profile.json'

    def launch(self, build, profile, url, env, log_path, run_id):
        q = shlex.quote
        base = {'SUMMIT_BENCH_RUN': run_id, 'XDG_CONFIG_HOME': f'{profile}/config',
                'XDG_DATA_HOME': f'{profile}/data', 'XDG_CACHE_HOME': f'{profile}/cache'}
        for item in self.args.target_env:
            name, _, value = item.partition('=')
            base[name] = value
        base.update(env)
        command = (f'cd {q(self.work)} || exit 1; env {self.environment(base)} setsid {build} {q(url)} '
                   f'> {q(log_path)} 2>&1 < /dev/null &')
        self.shell(command)

    def pids(self):
        # Every process started for a run carries SUMMIT_BENCH_RUN in its environment, sandboxed
        # helpers too; this shell does not, so it never matches itself.
        out = self.shell('for p in /proc/[0-9]*; do tr "\\0" "\\n" < $p/environ 2>/dev/null | '
                         'grep -q "^SUMMIT_BENCH_RUN=" && echo ${p#/proc/}; done', check=False)
        return [line for line in out.split() if line.isdigit()]

    def end_processes(self, builds):
        for signal_name in ('TERM', 'KILL', 'KILL', 'KILL'):
            pids = self.pids()
            if not pids:
                return True
            self.shell(f'kill -{signal_name} ' + ' '.join(pids) + ' 2>/dev/null; sleep 2', check=False)
        return not self.pids()

    def other_browsers(self, builds):
        return []

    def load(self, client):
        out = self.shell('head -1 /proc/stat; sleep 1; head -1 /proc/stat; nproc')
        lines = out.split('\n')
        first, second = ([int(v) for v in line.split()[1:]] for line in lines[:2])
        idle = lambda values: values[3] + (values[4] if len(values) > 4 else 0)  # noqa: E731
        total = sum(second) - sum(first)
        busy = total - (idle(second) - idle(first))
        return busy / total * int(lines[2]) if total else 0.0, []


# ---------------------------------------------------------------- MCP

def call(client, tool, arguments, timeout=120):
    result = client.call(tool, arguments, timeout=timeout)
    text = mcp.text_of(result)
    if result.get('isError'):
        raise RuntimeError(f'{tool}: {text[:300]}')
    try:
        return json.loads(text)
    except ValueError:
        return text


def evaluate(client, expression, tab='1.1'):
    """Evaluates JSON.stringify(expression) in the page; returns the value or raises."""
    result = client.call('evaluate', {'tab': tab, 'expression': f'JSON.stringify({expression})'}, timeout=60)
    text = mcp.text_of(result)
    if result.get('isError'):
        raise RuntimeError(text[:300])
    value = json.loads(text)
    if isinstance(value, dict) and 'exception' in value and 'subtype' in value:
        raise RuntimeError(value['exception'])
    return value


def connect(args, deadline):
    while time.time() < deadline:
        try:
            client = mcp.Client(args.mcp_url, TOKEN).init()
            call(client, 'tabs', {}, timeout=20)
            return client
        except Exception:
            time.sleep(3)
    raise TimeoutError('the browser\'s MCP server did not answer')


# ---------------------------------------------------------------- benchmarks

class Speedometer:
    name = 'Speedometer 3.1'
    lower_is_better = True  # suites are times

    def __init__(self, args):
        self.args = args
        self.server = None

    def url(self):
        query = 'startAutomatically=true'
        if self.args.iterations != 10:
            query += f'&iterationCount={self.args.iterations}'
        if self.args.suites:
            query += f'&suites={self.args.suites}'
        return self.base() + '?' + query

    def base(self):
        if self.args.url:
            return self.args.url
        if self.args.tunnel and not self.args.generic_hiding:
            return f'http://127.0.0.1:{self.args.tunnel}/'
        return f'http://{self.args.host_address}:{self.args.port}/'

    def host(self):
        return self.base().split('/')[2].split(':')[0]

    def start(self, directory, build):
        if self.args.url:
            return
        command = [sys.executable, str(HERE / 'serve-speedometer.py'), '--port', str(self.args.port),
                   '--bind', self.args.server_bind, '--out-dir', str(directory), '--source', str(self.args.source)]
        if build.slowdown:
            command += ['--slowdown', str(build.slowdown)]
        self.server = subprocess.Popen(command, stdout=(directory / 'server.log').open('w'), stderr=subprocess.STDOUT)
        time.sleep(1)
        if self.server.poll() is not None:
            raise RuntimeError('serve-speedometer.py did not start: ' + (directory / 'server.log').read_text())

    def stop(self):
        if self.server:
            self.server.terminate()
            self.server.wait()
            self.server = None

    def begin(self, client):
        pass

    def poll(self, client, directory):
        if not self.args.url:
            if (directory / 'error.json').exists():
                raise BenchmarkError('benchmark error: ' + (directory / 'error.json').read_text()[:500])
            if (directory / 'result.json').exists():
                payload = json.loads((directory / 'result.json').read_text())['payload']
                return self.normalise(payload['score']['mean'], payload['metrics'])
            return None
        done = evaluate(client, "location.hash === '#summary' && !!globalThis.benchmarkClient?.metrics")
        if not done:
            return None
        data = evaluate(client, '{score: Number(document.querySelector("#result-number").textContent), '
                                'metrics: Object.fromEntries(Object.values(benchmarkClient.metrics)'
                                '.map(m => [m.name, {mean: m.mean}]))}')
        return self.normalise(data['score'], data['metrics'])

    @staticmethod
    def normalise(score, metrics):
        suites = {name: metric['mean'] for name, metric in metrics.items()
                  if '/' not in name and not name.startswith('Iteration-') and name not in ('Geomean', 'Score', 'Total')}
        return {'score': score, 'parts': suites}


class JetStream:
    name = 'JetStream 3.0'
    lower_is_better = False  # every benchmark's score

    def __init__(self, args):
        self.args = args

    def url(self):
        query = 'startAutomatically=true'
        if self.args.suites:
            query += f'&test={self.args.suites}'
        return (self.args.url or OFFICIAL['jetstream']) + '?' + query

    def host(self):
        return (self.args.url or OFFICIAL['jetstream']).split('/')[2]

    def start(self, directory, build):
        pass

    def stop(self):
        pass

    def begin(self, client):
        pass

    def poll(self, client, directory):
        state = evaluate(client, "{done: globalThis.JetStream?.isDone === true, ok: globalThis.allIsGood !== false, "
                                 "error: document.querySelector('#status.error')?.textContent || ''}")
        if state['error'] or not state['ok']:
            raise BenchmarkError('JetStream reported an error: ' + state['error'][:300])
        if not state['done']:
            return None
        results = evaluate(client, "JetStream.resultsObject('simple')")
        scores = {name: value['Score'] for name, value in results.items() if isinstance(value, dict)}
        failed = [name for name, value in results.items() if not isinstance(value, dict)]
        if failed:
            raise BenchmarkError('JetStream benchmarks failed: ' + ', '.join(failed))
        score = math.exp(sum(math.log(v) for v in scores.values()) / len(scores))
        return {'score': score, 'parts': scores}


class MotionMark:
    name = 'MotionMark 1.3.2'
    lower_is_better = False

    def __init__(self, args):
        self.args = args

    def url(self):
        return self.args.url or OFFICIAL['motionmark']

    def host(self):
        return self.url().split('/')[2]

    def start(self, directory, build):
        pass

    def stop(self):
        pass

    def begin(self, client):
        # The page measures the display's frame rate first; the run starts as its button does.
        deadline = time.time() + 120
        while time.time() < deadline:
            label = evaluate(client, "document.getElementById('frame-rate-label')?.textContent.trim() || ''")
            if 'fps' in label:
                break
            time.sleep(2)
        evaluate(client, 'benchmarkController.startBenchmark() && true')

    def poll(self, client, directory):
        if not evaluate(client, "document.body.classList.contains('showing-results')"):
            return None
        data = evaluate(client, '(() => { const r = benchmarkRunnerClient.results; const tests = {}; '
                                'for (const [suite, results] of Object.entries(r.results[0].testsResults)) '
                                'for (const [test, value] of Object.entries(results)) tests[test] = value.score; '
                                'return {score: r.score, tests}; })()')
        return {'score': data['score'], 'parts': data['tests']}


class Page(Speedometer):
    """A page of tools/bench/pages served as Speedometer is; when done it sets
    window.summitBenchResult = {score (higher is better), parts: {name: ms}}."""
    name = 'page'
    lower_is_better = True

    def __init__(self, args):
        super().__init__(args)
        self.name = f'page {args.page}'

    def url(self):
        return self.base() + '__bench/pages/' + self.args.page

    def poll(self, client, directory):
        data = evaluate(client, 'globalThis.summitBenchResult || null')
        return {'score': data['score'], 'parts': data['parts']} if data else None


BENCHMARKS = {'speedometer': Speedometer, 'jetstream': JetStream, 'motionmark': MotionMark, 'page': Page}


# ---------------------------------------------------------------- profiles

def base_profile(args):
    """profile.json for a test profile: the MCP server on, no session restore, no update checks."""
    return {
        'version': 1, 'tabs': [], 'selected': 0, 'windows': [], 'bookmarks': [], 'history': [],
        'mcp': {'enabled': True, 'port': args.mcp_port, 'token': TOKEN, 'network': args.mcp_network,
                'automation': True, 'privateWindows': False},
        'updates': {'check': False},
        'restoreSession': False,
        'showBookmarksBar': False,
        'contentBlocking': 'off' if args.config == 'off' else 'standard',
    }


class Seeds:
    """One seed profile per configuration, then one warmed copy of it per build."""

    def __init__(self, args, target, benchmark):
        self.args, self.target, self.benchmark = args, target, benchmark
        self.root = f'{target.work}/seeds'

    def config_seed(self):
        target, args = self.target, self.args
        seed = f'{self.root}/{args.config}'
        if args.seed:
            target.copy_tree(args.seed, seed)
            existing = target.shell(f'cat {shlex.quote(target.profile_json(seed))} 2>/dev/null', check=False)
            profile = json.loads(existing) if existing.strip() else {}
            for key, value in base_profile(args).items():
                if key not in ('tabs', 'selected', 'windows', 'bookmarks', 'history') or key not in profile:
                    profile[key] = value
        else:
            target.shell(f'rm -rf {shlex.quote(seed)} && mkdir -p {shlex.quote(seed)}')
            profile = base_profile(args)
        target.write(target.profile_json(seed), json.dumps(profile, indent=1))
        return seed

    def warm(self, build, seed, directory):
        """Start the build once on a copy of the seed (lists compiled, extensions installed and
        started), wait until it is idle, end it: that copy is the build's seed for every run."""
        target, args = self.target, self.args
        warm = f'{self.root}/{args.config}-{build.name}'
        target.copy_tree(seed, warm)
        target.end_processes(args.all_build_paths)
        target.launch(build.path, warm, 'about:blank', build.env, f'{target.work}/warm-{build.name}.log',
                      f'warm-{build.name}')
        try:
            client = connect(args, time.time() + 180)
            packages = [path for name, path in args.packages if name in ('', build.name)]
            if args.config == 'extensions' and packages:
                install_extensions(client, packages)
            settled = settle(target, client, args, minimum=args.warm_seconds)
            log(f'warmed {build.name}: {settled}')
            target.quit(client)
        finally:
            target.end_processes(args.all_build_paths)
        return warm


def install_extensions(client, packages):
    have = {e.get('name') for e in call(client, 'extensions', {}).get('extensions', [])}
    for package in packages:
        log(f'installing {package}')
        call(client, 'install_extension', {'path': package})
        deadline = time.time() + 300
        while time.time() < deadline:
            time.sleep(3)
            state = call(client, 'extensions', {})
            if not state.get('installerBusy'):
                break
        names = {e.get('name') for e in state.get('extensions', [])}
        log(f"  installer: {state.get('installerStatus', '')!r}; new: {sorted(names - have)}")
        if names == have:
            raise RuntimeError(f'{package} was not installed: {state.get("installerStatus")}')
        have = names


def settle(target, client, args, minimum=0):
    """Waits until the whole machine has used less than --settle-load cores for three seconds."""
    started = time.time()
    quiet, samples = 0, []
    while True:
        load, top = target.load(client)
        samples.append(round(load, 2))
        quiet = quiet + 1 if load < args.settle_load else 0
        elapsed = time.time() - started
        if quiet >= 3 and elapsed >= minimum:
            return {'seconds': round(elapsed, 1), 'settled': True, 'lastLoads': samples[-5:]}
        if elapsed > args.settle_max:
            log(f'  machine did not settle in {args.settle_max} s (load {load:.2f}; {top})')
            return {'seconds': round(elapsed, 1), 'settled': False, 'lastLoads': samples[-5:], 'busiest': top}


# ---------------------------------------------------------------- runs

class Build:
    def __init__(self, name, path, env):
        self.name, self.path, self.env = name, path, env
        self.slowdown = 0.0


def run_one(args, target, benchmark, build, seed, round_index, position, directory):
    record = {'build': build.name, 'path': build.path, 'env': build.env, 'slowdown': build.slowdown, 'round': round_index,
              'position': position, 'benchmark': benchmark.name, 'config': args.config,
              'startedAt': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()), 'outcome': 'started'}
    directory.mkdir(parents=True, exist_ok=True)
    run_id = directory.name
    profile = f'{target.work}/run-profile'
    target.end_processes(args.all_build_paths)
    target.copy_tree(seed, profile)
    benchmark.start(directory, build)
    hooked = False
    try:
        target.launch(build.path, profile, 'about:blank', build.env, f'{target.work}/run.log', run_id)
        client = connect(args, time.time() + 180)
        target.window(client)
        record['settle'] = settle(target, client, args, minimum=args.settle_min)
        record['viewport'] = evaluate(client, '[innerWidth, innerHeight]')
        if args.hook:
            subprocess.run(shlex.split(args.hook) + ['start', build.name, str(round_index)], check=True)
            hooked = True
        started = time.time()
        call(client, 'navigate', {'tab': '1.1', 'url': benchmark.url()})
        time.sleep(5)
        benchmark.begin(client)
        failures = 0
        while True:
            time.sleep(10)
            if time.time() - started > args.timeout:
                raise TimeoutError(f'no result in {args.timeout} s')
            try:
                result = benchmark.poll(client, directory)
                failures = 0
            except BenchmarkError:
                raise
            except Exception as error:  # the MCP server or the page did not answer this time
                failures += 1
                if failures >= 12:
                    raise RuntimeError(f'browser not answering: {error}')
                continue
            if result:
                break
        record['seconds'] = round(time.time() - started, 1)
        record.update(result)
        record['outcome'] = 'completed'
        record['iterationDrop'] = iteration_drop(directory)
        if disturbed(record, args.max_drop):
            record['outcome'] = 'disturbed'
    except Exception as error:  # a failed run is recorded and left out of the pairs
        record['outcome'] = 'failed'
        record['error'] = str(error)[:2000]
        log(f'  run failed: {error}')
    finally:
        if hooked:
            subprocess.run(shlex.split(args.hook) + ['stop', build.name, str(round_index)], check=False)
        benchmark.stop()
        record['ended'] = target.end_processes(args.all_build_paths)
        if record['outcome'] != 'completed':
            record['logTail'] = target.shell(f'tail -40 {shlex.quote(target.work)}/run.log', check=False)
    (directory / 'run.json').write_text(json.dumps(record, indent=1))
    return record


def iteration_drop(directory):
    """Speedometer: how far (%) the run's worst iteration after the first falls below its median."""
    path = directory / 'result.json'
    if not path.exists():
        return None
    values = json.loads(path.read_text())['payload'].get('metrics', {}).get('Score', {}).get('values') or []
    values = values[1:]
    if len(values) < 3:
        return None
    return round(100 * (1 - min(values) / statistics.median(values)), 1)


def disturbed(run, max_drop):
    """A run with an iteration more than max_drop % below its median had the machine busy for part of
    it: on a quiet machine Speedometer's iterations stay within about 10 % of the median, while a
    burst of load elsewhere (another VM, a build) takes a quarter to a half off some of them. Such
    runs are run again and left out."""
    drop = run.get('iterationDrop')
    return max_drop > 0 and drop is not None and drop > max_drop


def load_runs(out, robust=False, max_drop=0):
    runs = []
    for path in sorted((out / 'runs').glob('*/run.json')):
        run = json.loads(path.read_text())
        if run.get('outcome') in ('completed', 'disturbed'):
            run['iterationDrop'] = iteration_drop(path.parent)
            # The report's --max-drop decides, so --max-drop 0 shows every run.
            run['outcome'] = 'disturbed' if disturbed(run, max_drop) else 'completed'
        if robust and run.get('outcome') == 'completed':
            values = robust_values(path.parent)
            if values:
                run['score'], run['parts'] = values
        runs.append(run)
    mark_slow_runs(runs, max_drop)
    return runs


def mark_slow_runs(runs, max_drop):
    """A run more than max_drop % below its own build's median score (from three runs of the build
    on) was slowed all through, by load elsewhere that the iteration check cannot see: disturbed."""
    if max_drop <= 0:
        return
    by_build = {}
    for run in runs:
        if run.get('outcome') == 'completed':
            by_build.setdefault(run['build'], []).append(run)
    for group in by_build.values():
        if len(group) < 3:
            continue
        median = statistics.median(r['score'] for r in group)
        for run in group:
            slow = 100 * (1 - run['score'] / median)
            if slow > max_drop:
                run['outcome'], run['slowBy'] = 'disturbed', round(slow, 1)


def robust_values(directory):
    """Speedometer only: score and suites as the median over the iterations after the first, not
    the mean. A short burst of load elsewhere on a shared host slows a few iterations a lot; the
    median leaves them out, the mean (Speedometer's own score) does not."""
    path = directory / 'result.json'
    if not path.exists():
        return None
    metrics = json.loads(path.read_text())['payload'].get('metrics', {})

    def median(name):
        values = metrics.get(name, {}).get('values') or []
        values = values[1:] if len(values) > 2 else values
        return statistics.median(values) if values else None

    score = median('Score')
    if score is None:
        return None
    parts = {name: median(name) for name in Speedometer.normalise(0, metrics)['parts']}
    return score, {name: value for name, value in parts.items() if value is not None}


# ---------------------------------------------------------------- statistics

def paired(baseline, other, lower_is_better):
    """Per-round log ratios as speed (positive = other is faster). Returns (n, change%, low%, high%)."""
    ratios = [math.log(baseline[r] / other[r]) if lower_is_better else math.log(other[r] / baseline[r])
              for r in sorted(set(baseline) & set(other)) if baseline[r] > 0 and other[r] > 0]
    n = len(ratios)
    if n == 0:
        return 0, None, None, None
    mean = statistics.mean(ratios)
    if n < 2:
        return n, 100 * math.expm1(mean), None, None
    half = t95(n - 1) * statistics.stdev(ratios) / math.sqrt(n)
    return n, 100 * math.expm1(mean), 100 * math.expm1(mean - half), 100 * math.expm1(mean + half)


def verdict(low, high, loss):
    if low is None:
        return 'too few rounds'
    if high < -loss:
        return f'LOSS beyond {loss:g} %'
    if high < 0:
        return 'slower'
    if low > 0:
        return 'faster'
    return 'no difference'


def report(out, loss, quiet_parts=False, robust=False, max_drop=0, base=None):
    meta = json.loads((out / 'meta.json').read_text())
    runs = load_runs(out, robust, max_drop)
    builds = meta['builds']
    if base:
        # Against another build: the parts of an ablation (with A, without B, ...).
        if base not in builds:
            sys.exit(f'no build {base} in {out}: {", ".join(builds)}')
        builds = [base] + [b for b in builds if b != base]
    lower = meta['lowerIsBetter']
    done = [r for r in runs if r['outcome'] == 'completed']
    print()
    print(f"{meta['benchmark']}, configuration {meta['config']}, {meta['rounds']} rounds in rotated order; "
          f"{len(done)} of {len(runs)} runs used"
          + (f" ({sum(r['outcome'] == 'disturbed' for r in runs)} disturbed, "
             f"{sum(r['outcome'] not in ('completed', 'disturbed') for r in runs)} failed)" if len(done) < len(runs) else '')
          + f". Results: {out}")
    print(f'Differences are paired by round, relative to {builds[0]}, positive = faster; '
          '95 % interval (Student\'s t).')
    if robust:
        print('--robust: each run\'s score and suites are the median of its iterations after the first.')
    left_out = [r for r in runs if r['outcome'] == 'disturbed']
    if left_out:
        print(f'Left out as disturbed (an iteration more than {max_drop:g} % below the run\'s median, or the '
              f'run that much below its build\'s median): '
              + ', '.join(f"{r['build']} round {r['round'] + 1} "
                          + (f"(run -{r['slowBy']:.0f} %)" if 'slowBy' in r else f"(iteration -{r['iterationDrop']:.0f} %)")
                          for r in left_out))
    print()
    scores = {b: {r['round']: r['score'] for r in done if r['build'] == b} for b in builds}
    for b in builds:
        values = list(scores[b].values())
        if values:
            spread = statistics.stdev(values) / statistics.mean(values) * 100 if len(values) > 1 else 0
            print(f"  {b:24} score {statistics.mean(values):8.3f}  sd {spread:4.1f} %  runs {len(values)}: "
                  + ', '.join(f'{v:.2f}' for v in values))
    warnings = []
    for other in builds[1:]:
        base = builds[0]
        n, change, low, high = paired(scores[base], scores[other], False)
        print()
        if change is None:
            print(f'{other} vs {base}: no paired rounds')
            continue
        interval = f'[{low:+.2f} %, {high:+.2f} %]' if low is not None else ''
        word = verdict(low, high, loss)
        print(f'{other} vs {base}: score {change:+.2f} % {interval} over {n} rounds: {word}')
        # Each round's change, to see whether one disturbed run decides the interval.
        rounds = sorted(set(scores[base]) & set(scores[other]))
        changes = [100 * (scores[other][r] / scores[base][r] - 1) for r in rounds]
        # A busy host only ever slows a run down, so on a shared machine the best runs agree
        # better than the means; shown beside them, not used for the verdict.
        best = 100 * (max(scores[other].values()) / max(scores[base].values()) - 1)
        print('  by round: ' + ', '.join(f'{c:+.1f}' for c in changes)
              + f' %; median {statistics.median(changes):+.2f} %; best run against best run {best:+.2f} %')
        if word.startswith('LOSS'):
            warnings.append(f'WARNING: {other} is slower than {base}: the 95 % interval of the score '
                            f'{interval} lies wholly below -{loss:g} %.')
        parts = sorted({p for r in done for p in r.get('parts', {})})
        rows = []
        for part in parts:
            series = {b: {r['round']: r['parts'][part] for r in done if r['build'] == b and part in r.get('parts', {})}
                      for b in (base, other)}
            pn, pc, pl, ph = paired(series[base], series[other], lower)
            if pc is None:
                continue
            mean_base = statistics.mean(series[base].values())
            mean_other = statistics.mean(series[other].values())
            rows.append((part, mean_base, mean_other, pc, pl, ph, verdict(pl, ph, loss)))
        if rows:
            unit = 'ms' if lower else 'score'
            print(f"  {'suite':44} {base[:12] + ' ' + unit:>16} {other[:12] + ' ' + unit:>16} {'change':>8} "
                  f"{'95 % interval':>20}")
            for part, mb, mo, pc, pl, ph, word in rows:
                if quiet_parts and word == 'no difference':
                    continue
                interval = f'[{pl:+.1f}, {ph:+.1f}]' if pl is not None else ''
                print(f'  {part[:44]:44} {mb:16.2f} {mo:16.2f} {pc:+7.1f}% {interval:>20}  {word}')
    print()
    for warning in warnings:
        print(warning)
    return 3 if warnings else 0


# ---------------------------------------------------------------- main

def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    again = sub.add_parser('report', help='print the comparison of an earlier run directory again')
    again.add_argument('out', type=pathlib.Path)
    again.add_argument('--loss', type=float, default=2.0)
    again.add_argument('--changed-only', action='store_true', help='leave out suites with no difference')
    robust_help = ('Speedometer: compare each run\'s median iteration (after the first) instead of its mean, '
                   'for a shared or virtual machine whose load comes in bursts')
    again.add_argument('--robust', action='store_true', help=robust_help)
    drop_help = ('a run more than this many %% below its build\'s median score (from three runs on), or for '
                 'Speedometer with an iteration (after the first) that far below the run\'s median, is '
                 'disturbed: run again (up to --retries times) and left out (0 = keep all)')
    again.add_argument('--max-drop', type=float, default=15.0, help=drop_help)
    again.add_argument('--base', help='compare against this build instead of the first')
    run = sub.add_parser('run', help='measure')
    run.add_argument('--out', type=pathlib.Path, required=True, help='results directory (an existing one is resumed)')
    run.add_argument('--target', choices=['airos', 'linux'], required=True)
    run.add_argument('--ssh', default='', help='airos: command that runs a shell command on the machine')
    run.add_argument('--shell', default='', help='linux: command prefix (ssh HOST, docker exec -i NAME); empty = here')
    run.add_argument('--target-env', action='append', default=[], metavar='VAR=VALUE',
                     help='linux: environment for every run (WAYLAND_DISPLAY, XDG_RUNTIME_DIR, ...)')
    run.add_argument('--work', required=True, help='folder on the target for seeds, profiles and logs')
    run.add_argument('--build', action='append', required=True, metavar='NAME=PATH',
                     help='a build: air/OS folder or Linux command; the first is the baseline')
    run.add_argument('--env', action='append', default=[], metavar='NAME:VAR=VALUE', help='environment for one build')
    run.add_argument('--benchmark', choices=sorted(BENCHMARKS), default='speedometer')
    run.add_argument('--config', choices=['defaults', 'blocker', 'extensions', 'off'], default='defaults')
    run.add_argument('--generic-hiding', action='store_true',
                     help='serve Speedometer at --host-address, where generic hiding applies (implied by blocker)')
    run.add_argument('--xpi', action='append', default=[], metavar='[NAME:]PATH',
                     help='extensions: a package (or unpacked folder) on the target to install, for every build or '
                          'only for build NAME (the same folder under two names compares extensions)')
    run.add_argument('--seed', help='a prepared profile folder on the target to start from (MCP is set up in it)')
    run.add_argument('--rounds', type=int, default=6)
    run.add_argument('--iterations', type=int, default=10, help='Speedometer iterationCount (official: 10)')
    run.add_argument('--suites', default='', help='Speedometer suites / JetStream tests (comma-separated, diagnosis)')
    run.add_argument('--page', default='frames.html', help='page: a page of tools/bench/pages with its query')
    run.add_argument('--url', default='', help='benchmark address instead of the local Speedometer / browserbench.org')
    run.add_argument('--source', type=pathlib.Path, default=ROOT / '.cache/speedometer-3.1',
                     help='Speedometer 3.1 checkout (docs/performance.md)')
    run.add_argument('--port', type=int, default=8931, help='port of the local Speedometer server')
    run.add_argument('--server-bind', default='127.0.0.1', help='address the Speedometer server listens on')
    run.add_argument('--host-address', default='127.0.0.1', help='this machine as the target reaches it')
    run.add_argument('--tunnel', type=int, default=0, metavar='PORT',
                     help='forward the target\'s 127.0.0.1:PORT to the Speedometer server over --ssh/--shell '
                          '(ssh -R), so the page is a secure context and cross-origin isolated as on browserbench.org')
    run.add_argument('--mcp-url', default='',
                     help='the browser\'s MCP server as this machine reaches it (a VM\'s forwarded port, with '
                          '--mcp-network); default: forwarded over --ssh/--shell with ssh -L, or 127.0.0.1 here')
    run.add_argument('--mcp-port', type=int, default=7790, help='MCP port in the test profile (on the target)')
    run.add_argument('--mcp-network', action='store_true', help='MCP server on every interface (a remote target)')
    run.add_argument('--window', default='0,0,1279,799', help='airos: window frame L,T,R,B ("" leaves it)')
    run.add_argument('--settle-load', type=float, default=0.25, help='cores busy at most to count as settled')
    run.add_argument('--settle-min', type=float, default=10, help='seconds to wait at least after start')
    run.add_argument('--settle-max', type=float, default=240, help='seconds to wait at most')
    run.add_argument('--warm-seconds', type=float, default=30, help='seconds a warming start runs at least')
    run.add_argument('--cooldown', type=float, default=5, help='seconds between runs')
    run.add_argument('--timeout', type=int, default=3600, help='seconds per run')
    run.add_argument('--loss', type=float, default=2.0, help='warn when an interval lies wholly below -LOSS %%')
    run.add_argument('--self-test-slowdown', action='append', default=[], metavar='NAME=PERCENT',
                     help='check the tool: build NAME\'s Speedometer runs measure every time PERCENT longer '
                          '(serve-speedometer.py --slowdown); its score is 1 - 1/(1 + PERCENT/100) lower')
    run.add_argument('--robust', action='store_true', help=robust_help)
    run.add_argument('--max-drop', type=float, default=15.0, help=drop_help)
    run.add_argument('--retries', type=int, default=2, help='runs of one build in one round after disturbed ones')
    run.add_argument('--hook', default='', help='command run as HOOK start|stop BUILD ROUND around each measurement')
    args = parser.parse_args()
    if args.command == 'report':
        return report(args.out, args.loss, args.changed_only, args.robust, args.max_drop, args.base)
    if args.target == 'airos' and not args.ssh:
        parser.error('--target airos needs --ssh')
    if args.benchmark in ('speedometer', 'page') and not args.url and not (args.source / 'resources/benchmark-runner.mjs').is_file():
        parser.error(f'{args.source} is not a Speedometer 3.1 checkout (see docs/performance.md)')
    builds = []
    for item in args.build:
        name, _, path = item.partition('=')
        if not name or not path or any(b.name == name for b in builds):
            parser.error(f'--build {item}: NAME=PATH with a new NAME')
        builds.append(Build(name, path, {}))
    for item in args.env:
        name, _, assignment = item.partition(':')
        variable, _, value = assignment.partition('=')
        match = [b for b in builds if b.name == name]
        if not match or not variable:
            parser.error(f'--env {item}: NAME:VAR=VALUE for a NAME of --build')
        match[0].env[variable] = value
    if len(builds) < 2:
        parser.error('give at least two builds')
    args.generic_hiding = args.generic_hiding or args.config == 'blocker'
    if args.benchmark in ('speedometer', 'page') and not args.url:
        host = args.host_address if args.generic_hiding or not args.tunnel else '127.0.0.1'
        excepted = host in ('127.0.0.1', 'localhost') or host.startswith(('192.168.', '10.0.0.', '10.1.1.'))
        if args.generic_hiding and excepted:
            parser.error(f'generic hiding needs an address outside EasyList\'s exceptions, not {host} (--host-address)')
        if not args.generic_hiding and not excepted:
            log(f'note: {host} is not excepted from generic hiding as browserbench.org is (use --tunnel)')
    args.all_build_paths = sorted({b.path.split()[0] for b in builds})
    for item in args.self_test_slowdown:
        name, _, percent = item.partition('=')
        match = [b for b in builds if b.name == name]
        if not match or args.benchmark != 'speedometer' or args.url:
            parser.error(f'--self-test-slowdown {item}: NAME=PERCENT for a build, with the local Speedometer')
        match[0].slowdown = float(percent)
    args.packages = []
    for item in args.xpi:
        name, separator, path = item.partition(':')
        if separator and any(b.name == name for b in builds):
            args.packages.append((name, path))
        else:
            args.packages.append(('', item))

    target = AirOS(args) if args.target == 'airos' else Linux(args)
    benchmark = BENCHMARKS[args.benchmark](args)
    out = args.out.resolve()
    (out / 'runs').mkdir(parents=True, exist_ok=True)
    meta = {'benchmark': benchmark.name, 'config': args.config, 'rounds': args.rounds,
            'builds': [b.name for b in builds], 'paths': {b.name: b.path for b in builds},
            'env': {b.name: b.env for b in builds}, 'selfTestSlowdown': {b.name: b.slowdown for b in builds if b.slowdown},
            'lowerIsBetter': benchmark.lower_is_better,
            'iterations': args.iterations if args.benchmark == 'speedometer' else None, 'suites': args.suites,
            'url': benchmark.url(), 'target': args.target, 'xpi': args.xpi,
            'command': sys.argv}
    if (out / 'meta.json').exists():
        previous = json.loads((out / 'meta.json').read_text())
        if previous['builds'] != meta['builds'] or previous['config'] != meta['config'] \
                or previous['benchmark'] != meta['benchmark']:
            sys.exit(f'{out} holds another comparison ({previous["builds"]}, {previous["config"]})')
    (out / 'meta.json').write_text(json.dumps(meta, indent=1))

    def interrupted(signum, frame):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, interrupted)

    done = {(r['round'], r['build']) for r in load_runs(out) if r['outcome'] == 'completed'}
    tunnel = None
    try:
        # One ssh connection forwards the Speedometer server to the target (-R) and the browser's
        # MCP server, which listens on the target's loopback only, to this machine (-L).
        forwards = []
        if args.tunnel and args.benchmark in ('speedometer', 'page') and not args.url:
            forwards += ['-R', f'{args.tunnel}:127.0.0.1:{args.port}']
        remote = args.ssh or args.shell
        if not args.mcp_url:
            if remote:
                with socket.socket() as probe:
                    probe.bind(('127.0.0.1', 0))
                    local = probe.getsockname()[1]
                forwards += ['-L', f'127.0.0.1:{local}:127.0.0.1:{args.mcp_port}']
                args.mcp_url = f'http://127.0.0.1:{local}/mcp'
            else:
                args.mcp_url = f'http://127.0.0.1:{args.mcp_port}/mcp'
        if forwards:
            if not remote.startswith('ssh'):
                sys.exit('--tunnel and the MCP forward need --ssh/--shell to be an ssh command (or give --mcp-url)')
            command = shlex.split(remote) + ['-N', '-o', 'ExitOnForwardFailure=yes'] + forwards
            tunnel = subprocess.Popen(command, stdin=subprocess.DEVNULL)
            time.sleep(3)
            if tunnel.poll() is not None:
                sys.exit('the ssh forwards did not start: ' + ' '.join(command))
        target.shell(f'mkdir -p {shlex.quote(target.work)}')
        target.end_processes(args.all_build_paths)
        others = target.other_browsers(args.all_build_paths)
        if others:
            sys.exit('another Summit is running on the target; quit it first:\n  ' + '\n  '.join(others))
        seeds = Seeds(args, target, benchmark)
        seed = seeds.config_seed()
        warm = {}
        for build in builds:
            log(f'warming a {args.config} profile for {build.name}')
            warm[build.name] = seeds.warm(build, seed, out)
        for round_index in range(args.rounds):
            shift = round_index % len(builds)
            order = builds[shift:] + builds[:shift]
            for position, build in enumerate(order):
                if (round_index, build.name) in done:
                    continue
                for attempt in range(1 + max(0, args.retries)):
                    directory = out / 'runs' / f'r{round_index:02d}-{build.name}-{int(time.time())}'
                    log(f'round {round_index + 1}/{args.rounds}: {build.name}' + (' again' if attempt else ''))
                    record = run_one(args, target, benchmark, build, warm[build.name], round_index, position,
                                     directory)
                    if record['outcome'] == 'completed':
                        # Slow all through, against this build's other runs so far.
                        this = [r for r in load_runs(out, args.robust, args.max_drop)
                                if r.get('startedAt') == record['startedAt'] and r['build'] == build.name]
                        if this and this[0]['outcome'] == 'disturbed':
                            record['outcome'], record['slowBy'] = 'disturbed', this[0].get('slowBy')
                            (directory / 'run.json').write_text(json.dumps(record, indent=1))
                    time.sleep(args.cooldown)
                    if record['outcome'] in ('completed', 'disturbed'):
                        settled = record['settle']
                        log(f"  score {record['score']:.3f} in {record['seconds']:.0f} s "
                            f"(settled after {settled['seconds']} s{'' if settled['settled'] else ', NOT settled'})"
                            + ('' if record['outcome'] != 'disturbed' else
                               f"; DISTURBED: the run {record['slowBy']:.0f} % below the build's median"
                               if record.get('slowBy') is not None else
                               f"; DISTURBED: an iteration {record['iterationDrop']:.0f} % below the run's median"))
                    if record['outcome'] != 'disturbed':
                        break
    except KeyboardInterrupt:
        log('interrupted')
    finally:
        benchmark.stop()
        ended = target.end_processes(args.all_build_paths)
        if tunnel:
            tunnel.terminate()
        log('every test process ended' if ended else 'WARNING: some test processes are still running')
    return report(out, args.loss, robust=args.robust, max_drop=args.max_drop)


if __name__ == '__main__':
    sys.exit(main())
