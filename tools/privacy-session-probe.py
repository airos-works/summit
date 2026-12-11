#!/usr/bin/env python3
"""Supercookies across clearing and fingerprints across sessions (#473): drive a
Summit over MCP through the /state/ pages of tests/privacy-proxy/fixture.py.

  privacy-session-probe.py --url http://HOST:PORT/mcp --token TOKEN --fixture http://FIXTURE:8950 \
      --run ID --phase PHASE [--private] [--json OUT]

The fixture keeps each run's state, so the phases can span a restart of Summit:

  set       a page stores the run's identifier in every store (cookies, storage,
            IndexedDB, CacheStorage, service worker, HTTP cache, ETag, favicon)
            and reads the canvas and audio fingerprints
  check     reads them back in the same session: everything must still be there
            (else the probe itself is broken) and the fingerprint the same
  clear     Clear History, site data and cache (the clear_data MCP tool, as
            Preferences › History and Data), then waits for the engine
  cleared   reads them back: nothing may be left
  restarted after Summit was restarted (by hand or --restart-command): the
            fingerprint must differ from set's (docs/fingerprinting.md: the
            noise secret lasts one run of Summit)
  all       set, check, clear, cleared; then restarted if --restart-command is given

--private runs set and check in a new private window, closes it, and checks in
another private window that the next private session starts empty.
The page needs a secure context, so it loads over the fixture's TLS port; the
profile must trust the fixture's certificate for its address (the profile.json
the fixture serves does). Exit status: 0 held, 1 exposed (listed), 2 could not run.
"""
import argparse, importlib.util, json, os, subprocess, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('selftest', os.path.join(HERE, 'privacy-selftest.py'))
selftest = importlib.util.module_from_spec(spec)
spec.loader.exec_module(selftest)

STORES = ('cookieJS', 'cookieHTTP', 'localStorage', 'indexedDB', 'cacheStorage', 'serviceWorker', 'httpCache', 'etag', 'favicon')


class Session:
    def __init__(self, options):
        self.options = options
        self.fixture = options.fixture.rstrip('/')
        with urllib.request.urlopen(self.fixture + '/setup/info', timeout=15) as response:
            self.info = json.loads(response.read().decode())

    def mcp(self, tool, arguments, timeout=60):
        return selftest.call(self.options.url, self.options.token, tool, arguments, timeout)

    def summary(self):
        with urllib.request.urlopen('%s/state/%s/summary' % (self.fixture, self.options.run), timeout=15) as response:
            return json.loads(response.read().decode())

    def page(self, phase, window='normal'):
        url = 'https://%s:%d/state/%s/page?phase=%s' % (self.info['address'], self.info['tls'], self.options.run, phase)
        if window == 'normal':
            self.mcp('open_tab', {'url': url})
        else:
            # A tab of the given (private) window: closing it keeps the session.
            self.mcp('open_tab', {'url': url, 'window': window})
        tab = None
        for _ in range(60):
            for w in self.mcp('tabs', {}).get('windows', []):
                for t in w.get('tabs', []):
                    if t.get('url') == url:
                        tab = t['id']
            if tab:
                break
            time.sleep(1)
        if not tab:
            raise RuntimeError('the page did not open: ' + url)
        # The page posts what it found to the fixture when it is done.
        result = None
        for _ in range(45):
            time.sleep(2)
            result = self.summary()['phases'].get(phase, {}).get('raw', {}).get('page')
            if result:
                break
        self.mcp('tab_control', {'action': 'close', 'tab': tab})
        if not result:
            raise RuntimeError('the %s page did not finish' % phase)
        return result

    def private_windows(self):
        return [w for w in self.mcp('tabs', {}).get('windows', []) if w.get('private') and not w.get('torState')]

    def private_window(self):
        """The key of an open private window (one is opened if there is none)."""
        windows = self.private_windows()
        if not windows:
            self.mcp('open_window', {'kind': 'private'})
            for _ in range(20):
                time.sleep(1)
                windows = self.private_windows()
                if windows:
                    break
        if not windows:
            raise RuntimeError('no private window')
        return windows[0]['key']

    def close_private_windows(self):
        for w in self.private_windows():
            for t in w.get('tabs', []):
                self.mcp('tab_control', {'action': 'close', 'tab': t['id']})

    def clear(self):
        answer = self.mcp('clear_data', {'what': ['history', 'site_data', 'cache']})
        for _ in range(60):
            if not answer.get('pending'):
                break
            time.sleep(1)
            answer = self.mcp('clear_data', {})
        time.sleep(2)
        return answer


def verdicts(summary, phase, expect_found, reference=None, expect_same_fingerprint=None):
    """[(check, status, detail)] for one phase."""
    data = summary['phases'].get(phase)
    if not data:
        return [(phase, 'untested', 'no report for this phase')]
    out = []
    for store in STORES:
        found = data['found'].get(store)
        if expect_found:
            out.append((store, 'works' if found else 'untested', 'the probe found its id again' if found else
                        'not found even without clearing: this store is not probed by this run'))
        else:
            out.append((store, 'exposed' if found else 'protected', 'still there' if found else 'gone'))
    if reference and expect_same_fingerprint is not None:
        ref = summary['phases'].get(reference, {}).get('fingerprint', {})
        for name in ('canvas', 'audio'):
            a, b = ref.get(name), data['fingerprint'].get(name)
            if not a or not b or str(a).startswith('error') or str(b).startswith('error'):
                out.append(('fingerprint-' + name, 'untested', '%s / %s' % (a, b)))
                continue
            same = a == b
            good = same == expect_same_fingerprint
            # Different where it should be is protected; the same where it should
            # be (one site, one session) is the documented stability.
            status = ('protected' if good else 'exposed') if not expect_same_fingerprint else ('stable' if good else 'unstable')
            out.append(('fingerprint-' + name, status,
                        '%s: %s, %s: %s (%s)' % (reference, a, phase, b, 'same' if same else 'different')))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--url', required=True)
    parser.add_argument('--token', required=True)
    parser.add_argument('--fixture', required=True)
    parser.add_argument('--run', required=True, help='a name for this run (the fixture keeps its state)')
    parser.add_argument('--phase', default='all', choices=['set', 'check', 'clear', 'cleared', 'restarted', 'all'])
    parser.add_argument('--private', action='store_true')
    parser.add_argument('--restart-command', help='a shell command that restarts Summit (for --phase all)')
    parser.add_argument('--json', help='write the fixture summary and verdicts here')
    options = parser.parse_args()
    try:
        session = Session(options)
    except Exception as error:  # noqa: BLE001
        print('could not reach the fixture:', error, file=sys.stderr)
        return 2
    checks = []
    try:
        if options.private:
            session.page('set', session.private_window())
            session.page('check', session.private_window())
            # The last private window closes: the private session ends.
            session.close_private_windows()
            time.sleep(3)
            session.page('cleared', session.private_window())
            session.close_private_windows()
            summary = session.summary()
            checks += [('check ' + c, s, d) for c, s, d in verdicts(summary, 'check', True, 'set', True)]
            checks += [('next private session ' + c, s, d) for c, s, d in verdicts(summary, 'cleared', False, 'set', False)]
        else:
            phases = ['set', 'check', 'clear', 'cleared'] if options.phase == 'all' else [options.phase]
            for phase in phases:
                if phase == 'clear':
                    print('clear:', json.dumps(session.clear()))
                else:
                    session.page(phase)
            if options.phase == 'all' and options.restart_command:
                subprocess.run(options.restart_command, shell=True, check=True)
                for _ in range(60):
                    try:
                        session.mcp('tabs', {}, 5)
                        break
                    except Exception:  # noqa: BLE001 - not up yet
                        time.sleep(2)
                session.page('restarted')
                phases.append('restarted')
            summary = session.summary()
            if 'check' in phases:
                checks += [('check ' + c, s, d) for c, s, d in verdicts(summary, 'check', True, 'set', True)]
            if 'cleared' in phases:
                checks += [('after clearing ' + c, s, d) for c, s, d in verdicts(summary, 'cleared', False, 'set', None)]
                # Same session: the noise secret lasts the run, clearing or not (as documented).
                checks += [('after clearing ' + c, 'info', d) for c, s, d in verdicts(summary, 'cleared', False, 'set', True) if c.startswith('fingerprint')]
            if 'restarted' in phases:
                checks += [('next session ' + c, s, d) for c, s, d in verdicts(summary, 'restarted', False, 'set', False)
                           if c.startswith('fingerprint')]
    except Exception as error:  # noqa: BLE001
        print('the run could not finish:', error, file=sys.stderr)
        return 2
    if options.json:
        with open(options.json, 'w') as out:
            json.dump({'summary': summary, 'checks': checks}, out, indent=1)
    for name, status, detail in checks:
        print('%10s  %s\n            %s' % (status, name, detail))
    failures = [name for name, status, _ in checks if status == 'exposed']
    print('exposed:', ', '.join(failures) if failures else 'none')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
