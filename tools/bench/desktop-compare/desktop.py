"""The test desktop inside the container: sway without a screen, screenwatch on it, and the browser under test."""
import json
import os
import re
import shutil
import signal
import subprocess
import threading
import time

import fixtures

DESKTOP = 'ff00ff'  # what shows where no window is
# The desktop's own services that a browser's first call starts; they stay when it quits.
SERVICES = ('at-spi', 'dbus-daemon', 'dconf-service', 'gvfs')
USER = 1000
HOME = '/home/bench'
RUNTIME = '/run/bench'
# evdev key codes (US keyboard).
KEYS = {'t': 20, 'n': 49, 'w': 17, 'p': 25, 'a': 30, 'g': 34, 'e': 18, 'tab': 15, 'escape': 1, 'enter': 28, 'delete': 111, 'l': 38, 'r': 19,
        '.': 52, '/': 53, ';': 39, '0': 11, **{str(i): i + 1 for i in range(1, 10)}}


def now():
    return time.clock_gettime(time.CLOCK_MONOTONIC) * 1e3


def read(path):
    try:
        with open(path, 'rb') as f:
            return f.read().decode('utf-8', 'replace')
    except OSError:
        return ''


def as_user(command, env, **more):
    return subprocess.Popen(command, env=env, user=USER, group=USER, extra_groups=os.getgroups(), cwd=HOME, **more)


# ------------------------------------------------------------- the browsers

def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        json.dump(data, f)


class Browser:
    """How a browser starts and where it keeps its files; nothing else differs between the two."""

    def __init__(self, name, command, folders, package):
        self.name, self.command, self.folders, self.package = name, command, folders, package
        self.env = {}
        self.engine = None  # the build ID that its processes must show, see check_engine

    def prepare(self, home):
        """A new profile whose first-run setup is done, and nothing else in it."""


class Summit(Browser):
    def __init__(self, *arguments):
        super().__init__(*arguments)
        self.engine = build_id(f'{self.folders[0]}/lib/{ENGINE}')

    def prepare(self, home):
        write(f'{home}/.config/summit/profile.json', {'version': 1, 'tabs': [], 'selected': 0, 'bookmarks': [], 'history': [], 'setupDone': True})


class Ardia(Browser):
    def prepare(self, home):
        data = f'{home}/.local/share/ardia-gpui'
        write(f'{data}/onboarding.json', {'version': 1, 'completedAt': 1})
        # The question whether to share crash reports, answered with "Not now".
        write(f'{data}/telemetry.json', {'version': 2, 'sharing': False, 'decidedAt': 1, 'askDoneAt': 1})
        # Without this it opens a tab with its release notes.
        write(f'{data}/release-notes.json', {'version': 1, 'lastVersion': read('/usr/lib/ardia/VERSION').strip(), 'pending': None})
        # Links from other programs open as tabs, as in Summit; the default is a small window of their own.
        write(f'{data}/session.json', {'version': 12, 'settings': {'openLinksInLittleArdia': False}})


def browser(name):
    """summit, ardia, or summit@NAME: Summit with the files of /overlay/NAME laid over a copy of /opt/summit. install()
    puts that copy at /opt/summit for the start."""
    base, _, overlay = name.partition('@')
    if name == 'ardia':
        return Ardia('ardia', ['/usr/bin/ardia'], ['/usr/lib/ardia'], ['ardia'])
    if not overlay:
        return Summit('summit', ['/usr/bin/summit'], ['/opt/summit'], ['summit-browser', 'summit-browser-gnome'])
    folder = f'/opt/summit-{overlay}'
    if not os.path.isdir(folder):
        install(None)
        subprocess.run(['cp', '-a', '/opt/summit', folder], check=True)
        subprocess.run(['cp', '-a', f'/overlay/{overlay}/.', folder], check=True)
    return Summit(name, ['/opt/summit/bin/summit'], [folder], [])


# ----------------------------------------------------- which build really runs

ENGINE = 'libWPEWebKit-2.0.so.1'
PROCESSES = ('summit-gnome', 'summit-kde', 'WPENetworkProcess', 'WPEWebProcess', 'WPEGPUProcess')
installed = '/opt/summit'


def install(browser):
    """Makes /opt/summit the browser's own folder. The interface finds its libraries (RUNPATH) and the engine its
    processes under /opt/summit, whatever folder the command is in: a copy elsewhere would run the image's engine."""
    global installed
    folder = browser.folders[0] if browser and browser.name.startswith('summit@') else '/opt/summit'
    if folder == installed:
        return
    if installed != '/opt/summit':
        subprocess.run(['umount', '/opt/summit'], check=True)
        installed = '/opt/summit'
    if folder != installed:
        subprocess.run(['mount', '--bind', folder, '/opt/summit'], check=True)
        installed = folder


def build_id(path):
    try:
        with open(path, 'rb') as f:
            head = f.read(1 << 20)
    except OSError:
        return None
    at = head.find(b'\x04\0\0\0\x14\0\0\0\x03\0\0\0GNU\0')
    return head[at + 16:at + 36].hex() if at >= 0 else None


def engines():
    """[(process, build ID of the engine it has mapped, or None)] of every Summit process, from /proc/PID/maps. The ID is
    read from the mapped file itself (map_files), so it holds for a sandbox with paths of its own too."""
    found = []
    for pid in filter(str.isdigit, os.listdir('/proc')):
        name = next((n for n in PROCESSES if n[:15] == read(f'/proc/{pid}/comm').strip()), None)
        if name:
            first = next((line.split() for line in read(f'/proc/{pid}/maps').splitlines() if ENGINE in line), None)
            found.append((name, build_id(f'/proc/{pid}/map_files/{first[0]}') if first else None))
    return found


class WrongEngine(Exception):
    """The figures would be another build's: ends the whole measurement."""


def check_engine(browser):
    """Stops when a process of the running Summit has another engine than the browser's own; returns {process: build ID}."""
    if not browser.engine:
        return None
    for _ in range(20):  # a process that just starts has not mapped it yet
        found = engines()
        if all(identifier for _, identifier in found):
            break
        time.sleep(0.1)
    names = {name for name, _ in found}
    if any(identifier != browser.engine for _, identifier in found) or not {'WPENetworkProcess', 'WPEWebProcess'} < names:
        raise WrongEngine(f'{browser.name} should run the engine {browser.engine}, but these run: {found}')
    return {name: browser.engine for name in sorted(names)}


# -------------------------------------------------------------- the desktop

class Screen:
    """screenwatch's events, kept in a list; waits look at those after a moment."""

    def __init__(self, env):
        self.events = []
        self.changed = threading.Condition()
        self.process = as_user(['/usr/local/bin/screenwatch'], env, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        threading.Thread(target=self.read, daemon=True).start()
        self.wait(lambda e: e['ev'] == 'frame', 0, 10)

    def read(self):
        for line in self.process.stdout:
            event = json.loads(line)
            with self.changed:
                self.events.append(event)
                self.changed.notify_all()

    def wait(self, test, since, timeout):
        """The first event at or after since (ms) that passes test, or None."""
        end = time.monotonic() + timeout
        i = 0
        with self.changed:
            while True:
                while i < len(self.events):
                    event = self.events[i]
                    i += 1
                    if event.get('t', 0) >= since and test(event):
                        return event
                left = end - time.monotonic()
                if left <= 0:
                    return None
                self.changed.wait(left)

    def frames(self, since, until=float('inf')):
        with self.changed:
            return [e for e in self.events if e['ev'] == 'frame' and since <= e['t'] <= until]

    def now_showing(self):
        with self.changed:
            return next(e for e in reversed(self.events) if e['ev'] == 'frame')

    def key(self, keys):
        """Sends "ctrl+t"; returns when it was sent."""
        *modifiers, key = keys.split('+')
        since = now()
        self.process.stdin.write(f"key {''.join(m + '+' for m in modifiers)}{KEYS[key]}\n".encode())
        self.process.stdin.flush()
        return self.wait(lambda e: e['ev'] == 'key', since, 5)['t']

    def type(self, text):
        codes = [f"shift+{KEYS[';']}" if c == ':' else str(KEYS[c]) for c in text]
        self.process.stdin.write(f"type {' '.join(codes)}\n".encode())
        self.process.stdin.flush()

    def color(self, color, since, timeout, share=0.3):
        event = self.wait(lambda e: e['ev'] == 'frame' and e['colors'].get(color, 0) >= share, since, timeout)
        return event and event['t']

    def quiet(self, seconds, timeout, small=0.002):
        """Waits until no more than a caret has changed for some seconds."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if not any(f['changed'] > small for f in self.frames(now() - seconds * 1e3)):
                return True
            time.sleep(0.05)
        return False


class Desktop:
    def __init__(self, size, renderer, log):
        self.log = log
        os.makedirs(RUNTIME, mode=0o700, exist_ok=True)
        os.chown(RUNTIME, USER, USER)
        for device in ('/dev/dri/renderD128', '/dev/dri/card0', '/dev/dri/card1'):
            if os.path.exists(device):
                os.setgroups(sorted({*os.getgroups(), os.stat(device).st_gid}))
        self.env = {'PATH': '/usr/local/bin:/usr/bin:/bin', 'HOME': HOME, 'USER': 'bench', 'LANG': 'C.UTF-8',
                    'XDG_RUNTIME_DIR': RUNTIME, 'XDG_SESSION_TYPE': 'wayland', 'XDG_CURRENT_DESKTOP': 'GNOME',
                    'DBUS_SESSION_BUS_ADDRESS': f'unix:path={RUNTIME}/bus'}
        if 'SUMMIT_SHELL' in os.environ:  # gnome or kde: which of Summit's interfaces /usr/bin/summit starts
            self.env['SUMMIT_SHELL'] = os.environ['SUMMIT_SHELL']
        config = f'{RUNTIME}/sway.conf'
        with open(config, 'w') as f:
            f.write(f'''output HEADLESS-1 resolution {size} scale 1
output * bg #{DESKTOP} solid_color
default_border none
default_floating_border none
workspace_layout tabbed
font pango:monospace 1
titlebar_padding 1
titlebar_border_thickness 0
focus_on_window_activation focus
xwayland disable
''')
        subprocess.run(['dbus-daemon', '--session', '--fork', f'--address=unix:path={RUNTIME}/bus'], env=self.env,
                       user=USER, group=USER, check=True)
        node = '/dev/dri/renderD128'
        more = {'WLR_RENDER_DRM_DEVICE': node} if os.path.exists(node) else {}
        self.sway = as_user(['sway', '--unsupported-gpu', '-c', config],
                            {**self.env, **more, 'WLR_BACKENDS': 'headless', 'WLR_RENDERER': renderer, 'WLR_HEADLESS_OUTPUTS': '1',
                             'WLR_LIBINPUT_NO_DEVICES': '1', 'SWAYSOCK': f'{RUNTIME}/sway.sock'},
                            stdout=log, stderr=log)
        for _ in range(200):
            sockets = [n for n in os.listdir(RUNTIME) if re.fullmatch(r'wayland-\d+', n)]
            if sockets:
                break
            time.sleep(0.05)
        self.env['WAYLAND_DISPLAY'] = sockets[0]
        time.sleep(1)
        self.screen = Screen(self.env)
        self.own = set(self.pids())

    def swaymsg(self, *words):
        out = subprocess.run(['swaymsg', '-s', f'{RUNTIME}/sway.sock', *words], capture_output=True, text=True).stdout
        return json.loads(out) if out.strip().startswith(('[', '{')) else out

    def windows(self):
        found = []

        def walk(node):
            if node.get('pid') and node.get('type') == 'con':
                found.append(node)
            for child in node.get('nodes', []) + node.get('floating_nodes', []):
                walk(child)
        walk(self.swaymsg('-t', 'get_tree'))
        return found

    @staticmethod
    def pids():
        return [int(n) for n in os.listdir('/proc') if n.isdigit()]

    def shot(self, path):
        subprocess.run(['grim', path], env=self.env)

    # --- the browser

    def browser_pids(self):
        """Everything that runs now and did not before the browser started, without this script's own children and
        the desktop's services."""
        own = {os.getpid()}
        found = []
        for pid in self.pids():
            if pid in self.own or pid in own:
                continue
            stat = read(f'/proc/{pid}/stat')
            if not stat or int(stat.rsplit(')', 1)[1].split()[1]) == os.getpid() and pid not in self.started:
                continue
            if stat.rsplit(')', 1)[1].split()[0] == 'Z' or stat.split('(', 1)[1].startswith(SERVICES):
                continue
            found.append(pid)
        return found

    started = set()
    ended = 0

    def fresh_home(self, browser, template=None):
        for name in os.listdir(HOME):
            path = f'{HOME}/{name}'
            shutil.rmtree(path) if os.path.isdir(path) and not os.path.islink(path) else os.unlink(path)
        if template:
            subprocess.run(['cp', '-a', f'{template}/.', HOME], check=True)
        else:
            browser.prepare(HOME)
            subprocess.run(['chown', '-R', f'{USER}:{USER}', HOME], check=True)

    def run(self, browser, *arguments):
        """Runs the browser's command; returns the moment before."""
        install(browser)
        t = now()
        process = as_user([*browser.command, *arguments], {**self.env, **browser.env}, stdin=subprocess.DEVNULL, stdout=self.log,
                          stderr=self.log, start_new_session=True)
        self.started = self.started | {process.pid}
        threading.Thread(target=process.wait, daemon=True).start()
        return t

    def stop(self):
        """Quits the browser as logging out does (SIGTERM to its main process), then ends what is left."""
        windows = {w['pid'] for w in self.windows()}
        for pid in windows:
            try:
                os.kill(pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
        end = time.monotonic() + 15
        while time.monotonic() < end and any(os.path.exists(f'/proc/{p}') and p in self.browser_pids() for p in windows):
            time.sleep(0.05)
        clean = time.monotonic() < end
        while time.monotonic() < end and self.browser_pids():
            time.sleep(0.02)
        self.ended = now()
        time.sleep(0.5)
        for _ in range(3):
            for pid in self.browser_pids():
                try:
                    os.kill(pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
            time.sleep(0.2)
        self.started = set()
        self.screen.wait(lambda e: e['ev'] == 'frame' and e['colors'].get(DESKTOP, 0) > 0.95, 0, 5)
        for _ in range(100):
            if self.screen.now_showing()['colors'].get(DESKTOP, 0) > 0.95:
                break
            time.sleep(0.05)
        with self.screen.changed:
            del self.screen.events[:-1]
        return clean


# ------------------------------------------------------------ measurements

def memory(pids):
    """Pss of the processes, in MiB: shared pages are divided between those that map them."""
    total, private, each = 0, 0, {}
    for pid in pids:
        text = read(f'/proc/{pid}/smaps_rollup')
        pss = re.search(r'^Pss:\s+(\d+)', text, re.M)
        if not pss:
            continue
        own = sum(int(v) for v in re.findall(r'^Private_(?:Clean|Dirty):\s+(\d+)', text, re.M))
        total += int(pss[1])
        private += own
        name = read(f'/proc/{pid}/comm').strip()
        each.setdefault(name, []).append(round(int(pss[1]) / 1024, 1))
    return {'pss': round(total / 1024, 1), 'private': round(private / 1024, 1), 'processes': len(pids), 'each': each}


def usage(pids):
    """CPU time (ms) and voluntary context switches of every thread: a thread that slept and ran again counts once."""
    result = {}
    for pid in pids:
        try:
            threads = os.listdir(f'/proc/{pid}/task')
        except OSError:
            continue
        name = read(f'/proc/{pid}/comm').strip()
        for tid in threads:
            ran = read(f'/proc/{pid}/task/{tid}/schedstat').split()
            slept = re.search(r'^voluntary_ctxt_switches:\s+(\d+)', read(f'/proc/{pid}/task/{tid}/status'), re.M)
            if ran and slept:
                result[pid, int(tid)] = (int(ran[0]) / 1e6, int(slept[1]), f"{name}/{read(f'/proc/{pid}/task/{tid}/comm').strip()}")
    return result


def usage_between(a, b, seconds):
    cpu = wake = 0
    threads = {}
    for key, (ran, slept, name) in b.items():
        before = a.get(key, (0, 0))
        cpu += ran - before[0]
        wake += slept - before[1]
        t = threads.setdefault(name, [0, 0])
        t[0] += ran - before[0]
        t[1] += slept - before[1]
    top = sorted(threads.items(), key=lambda kv: -kv[1][1])[:12]
    return {'cpu_percent': round(cpu / seconds / 10, 3), 'wakeups_per_s': round(wake / seconds, 2),
            'threads': {n: [round(c / seconds / 10, 3), round(w / seconds, 2)] for n, (c, w) in top}}


class Others:
    """The machine's other work on this container's CPUs over a while: what they did less what this container used."""

    def __init__(self):
        self.a = self.sample()

    @staticmethod
    def sample():
        used = re.search(r'^usage_usec (\d+)', read('/sys/fs/cgroup/cpu.stat'), re.M)
        stalled = re.search(r'^some .*total=(\d+)', read('/sys/fs/cgroup/cpu.pressure'), re.M)
        return (*cpu_times(), int(used[1]) / 1e4 if used else 0, int(stalled[1]) / 1e6 if stalled else 0, time.monotonic())

    def percent(self):
        a, b = self.a, self.sample()
        return round(max(0.0, 100 * ((b[0] - a[0]) - (b[2] - a[2])) / max(1, b[1] - a[1])), 1)

    def stalled(self):
        """The share of the time in which some thread here waited for a CPU, in percent."""
        a, b = self.a, self.sample()
        return round(100 * (b[3] - a[3]) / (b[4] - a[4]), 1)


def cpu_times():
    """Busy and all time of this container's CPUs, in ticks of 10 ms."""
    cpus = os.sched_getaffinity(0)
    busy = total = 0
    for line in read('/proc/stat').splitlines():
        m = re.match(r'cpu(\d+) (.*)', line)
        if m and int(m[1]) in cpus:
            v = [int(x) for x in m[2].split()[:8]]
            total += sum(v)
            busy += sum(v) - v[3] - v[4]
    return busy, total
