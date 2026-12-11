#!/usr/bin/env python3
"""Proxy-leak probes for Summit (#473): drive a Summit over MCP through the probe
pages of tests/privacy-proxy/fixture.py and report every request that did not
go through the proxy Summit was told to use.

  privacy-proxy-probe.py --url http://HOST:PORT/mcp --token TOKEN --fixture http://FIXTURE:8950
      [--window normal,private,tor] [--own] [--dns FILE] [--json OUT]

Summit must run with a profile whose proxy is the fixture's (the fixture serves
one: /setup/profile.json?proxy=http|socks; see tests/privacy-proxy/README.md),
its MCP server on, and private windows allowed to MCP clients. For --window tor,
Summit runs with SUMMIT_TOR_DIR=tests/privacy-proxy/fake-tor and
PROBE_TOR_UPSTREAM=FIXTURE:SOCKS_PORT (a stand-in tor that sends everything to
the fixture's SOCKS port; the fixture tells Tor requests by their isolation user
name). --own also asks for Summit's own requests (update check, filter lists,
a feed followed, the extension store page) and lists their proxy log lines.
--dns: tcpdump -n -l output of the browser machine's interface during the run
(name lookups of probe.test names there went around the proxy).

Leaks: a probe request the fixture's origin saw straight from the browser
machine, any datagram on the STUN or QUIC port, a TCP connection to the STUN
port not through the proxy, a WebRTC candidate with an address of the browser
machine, a probe name looked up on the browser machine, and in a Tor window any
request not through the SOCKS port with an isolation user name.
Exit status: 0 no leak, 1 leaks (listed), 2 the probes could not run.
"""
import argparse, importlib.util, json, os, re, sys, time, urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('selftest', os.path.join(HERE, 'privacy-selftest.py'))
selftest = importlib.util.module_from_spec(spec)
spec.loader.exec_module(selftest)

DOMAIN = 'probe.test'
PAGE_KINDS = ['favicon', 'feed', 'dnsprefetch', 'preconnect', 'prefetch', 'css', 'script', 'font', 'anchor', 'img', 'frame', 'ping',
              'video', 'audio', 'fetch', 'xhr', 'beacon', 'ws', 'sse', 'wt', 'stun']
SECURE_KINDS = ['s', 'sw-fetch', 'rp']


class Probe:
    def __init__(self, options):
        self.options = options
        self.fixture = options.fixture.rstrip('/')
        self.info = self.get('/setup/info')

    def get(self, path):
        with urllib.request.urlopen(self.fixture + path, timeout=15) as response:
            return json.loads(response.read().decode())

    def mcp(self, tool, arguments, timeout=60):
        return selftest.call(self.options.url, self.options.token, tool, arguments, timeout)

    def tabs(self):
        return self.mcp('tabs', {}).get('windows', [])

    def find_tab(self, needle):
        for window in self.tabs():
            for tab in window.get('tabs', []):
                if needle in (tab.get('url') or ''):
                    return tab['id'], window
        return None, None

    def wait_tab(self, needle, seconds=30):
        until = time.time() + seconds
        while time.time() < until:
            tab, window = self.find_tab(needle)
            if tab:
                return tab, window
            time.sleep(1)
        raise RuntimeError('no tab with ' + needle)

    def open(self, kind, url):
        """Opens url in a window of kind (normal: a tab of the front normal window); returns the tab id."""
        if kind == 'normal':
            self.mcp('open_tab', {'url': url})
        else:
            self.mcp('open_window', {'kind': kind, 'url': url})
        tab, _ = self.wait_tab(url.split('://', 1)[1].split('/', 1)[0] + '/' + url.split('/', 3)[3], 60)
        return tab

    def run_page(self, kind, url, run):
        tab = self.open(kind, url)
        try:
            return self.wait_done(tab, run)
        except Exception as error:  # noqa: BLE001 - recorded, the run goes on
            return {'error': str(error)}

    def wait_done(self, tab, run, seconds=90):
        """The page's results, as it posts them to the fixture when it is done."""
        until = time.time() + seconds
        while time.time() < until:
            for event in self.get('/events?since=%d' % self.start):
                if event['kind'] == 'page' and event.get('run') == run:
                    return event.get('results', event)
            time.sleep(2)
        return {'error': 'the page did not finish', 'tab': tab}

    def tor_ready(self, seconds=60):
        until = time.time() + seconds
        while time.time() < until:
            for window in self.tabs():
                state = window.get('torState')
                if state and (state.get('phase') == 'ready' or state.get('ready')):
                    return True
            time.sleep(1)
        return False


def kind_of_host(host):
    host = host.split(':')[0].strip('[]').lower()
    return host[:-len(DOMAIN) - 1] if host.endswith('.' + DOMAIN) else host


def analyse(events, runs, info, dns_lines, browser_addresses):
    leaks, through, notes = [], {}, []
    run_pattern = re.compile(r'/r/([^/]+)/([^/?.]+)')

    def run_of(path):
        match = run_pattern.search(path or '')
        return (match.group(1), match.group(2)) if match else (None, None)
    for event in events:
        kind = event['kind']
        if kind == 'origin':
            run, what = run_of(event['path'])
            if run is None:
                run = next((r for r in runs if 'run=' + r in event['path']), None)
                what = event['path'].split('?')[0]
            if run not in runs:
                continue
            if event['via'] == 'direct':
                leaks.append({'window': runs[run], 'what': what, 'how': 'reached the fixture straight from %s, not through the proxy' % event['peer'],
                              'request': '%s %s%s' % (event['method'], event['host'], event['path'])})
            else:
                through.setdefault(run, set()).add(what.rsplit('/', 1)[-1])
        elif kind in ('udp', 'tcp') and event.get('via') == 'direct':
            leaks.append({'window': 'any', 'what': 'webrtc/stun' if event['listener'] == 'stun' else 'webtransport/http3',
                          'how': '%s %s to port %s straight from %s' % (kind.upper(), 'datagram' if kind == 'udp' else 'connection',
                                                                       event['listener'], event['peer'])})
        elif kind == 'page':
            run = event.get('run')
            if run not in runs:
                continue
            results = event.get('results', {})
            rtc = results.get('webrtc')
            if isinstance(rtc, dict):
                for candidate in rtc.get('candidates', []):
                    if any(a in candidate for a in browser_addresses) or ' srflx ' in candidate:
                        leaks.append({'window': runs[run], 'what': 'webrtc', 'how': 'ICE candidate shows the address: ' + candidate})
    for line in dns_lines:
        for name in re.findall(r'([a-z0-9.-]+\.' + re.escape(DOMAIN) + r')\.?', line.lower()):
            leaks.append({'window': 'any', 'what': kind_of_host(name), 'how': 'name looked up on the browser machine: ' + line.strip()})
    return leaks, {k: sorted(v) for k, v in through.items()}, notes


def tor_checks(events, run):
    """In a Tor window everything goes through the SOCKS port with an isolation user name."""
    leaks, users = [], set()
    for event in events:
        if event['kind'] == 'proxy':
            mentions_run = run in event.get('target', '')
            if event['proxy'] == 'socks':
                if event.get('user'):
                    users.add(event['user'])
                elif mentions_run:
                    leaks.append({'window': 'tor', 'what': event['target'], 'how': 'SOCKS request without an isolation user name'})
            elif mentions_run:
                leaks.append({'window': 'tor', 'what': event['target'], 'how': 'went through the HTTP proxy, not tor'})
    return leaks, sorted(users)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--url', required=True)
    parser.add_argument('--token', required=True)
    parser.add_argument('--fixture', required=True)
    parser.add_argument('--window', default='normal,private', help='normal, private and/or tor (comma-separated)')
    parser.add_argument('--own', action='store_true', help="also Summit's own requests")
    parser.add_argument('--secure', action='store_true', help='also the https page (service worker, WebAuthn related origins)')
    parser.add_argument('--dns', help="tcpdump -n output of the browser machine's interface during the run")
    parser.add_argument('--browser-address', action='append', default=[], help="the browser machine's addresses (WebRTC check)")
    parser.add_argument('--json', help='write everything here')
    parser.add_argument('--tag', default=time.strftime('%H%M%S'))
    options = parser.parse_args()
    try:
        probe = Probe(options)
        start = probe.start = len(probe.get('/events'))
    except Exception as error:  # noqa: BLE001
        print('could not reach the fixture or Summit:', error, file=sys.stderr)
        return 2
    info, base = probe.info, probe.info['origin']
    runs, pages = {}, {}
    try:
        for window in [w for w in options.window.split(',') if w]:
            if window == 'tor':
                # A Tor window's start page, then the probe page once tor is "ready".
                probe.mcp('open_window', {'kind': 'tor'})
                if not probe.tor_ready():
                    pages['tor'] = {'error': 'tor never became ready'}
                    continue
            for names in (True, False):
                if window == 'tor' and not names:
                    continue  # tor gets names (socks5h); an address literal is the same path
                run = '%s-%s-%s' % (options.tag, window[0], 'n' if names else 'a')
                runs[run] = window
                host = 'a.' + DOMAIN if names else info['address']
                url = 'http://%s:%d/probe.html?run=%s&names=%d' % (host, base, run, int(names))
                if window == 'tor':
                    # Tor windows load https only, except onion services: the page
                    # and its resources from an onion name the fixture answers.
                    url = 'http://%s:%d/probe.html?run=%s&names=1&onion=1' % (info['onion'], base, run)
                if window == 'tor':
                    tab, _ = probe.wait_tab('', 5)
                    for w in probe.tabs():
                        if w.get('torState'):
                            tab = w['tabs'][0]['id']
                    probe.mcp('navigate', {'tab': tab, 'url': url})
                    time.sleep(2)
                    pages[run] = probe.wait_done(tab, run)
                else:
                    pages[run] = probe.run_page(window, url, run)
            if options.secure and window != 'tor':
                run = '%s-%s-s' % (options.tag, window[0])
                runs[run] = window
                pages[run] = probe.run_page(window, 'https://s.%s/secure.html?run=%s' % (DOMAIN, run), run)
        if options.own:
            run = options.tag + '-own'
            runs[run] = 'own'
            own = {}
            for name, tool, arguments in (('update check', 'updates', {'do': 'check'}),
                                          ('filter lists', 'content_blocker', {'update': True}),
                                          ('feed', 'feeds', {'action': 'follow', 'url': 'http://feed.%s:%d/r/%s/feed.xml' % (DOMAIN, base, run),
                                                             'title': 'probe', 'interval': 0})):
                try:
                    own[name] = probe.mcp(tool, arguments)
                except Exception as error:  # noqa: BLE001
                    own[name] = {'error': str(error)}
            try:
                feeds = probe.mcp('feeds', {})
                for feed in feeds.get('feeds', []):
                    if run in feed.get('url', ''):
                        probe.mcp('feeds', {'action': 'refresh', 'feed': feed['id']})
            except Exception as error:  # noqa: BLE001
                own['feed refresh'] = {'error': str(error)}
            # The store page's card (install button, Summit's own lookup of the item).
            own['store page'] = probe.mcp('open_tab', {'url': 'https://chromewebstore.google.com/detail/ublock-origin-lite/ddkjiahejlhfcafbddmgiahcphecmpfh'})
            time.sleep(15)
            pages['own'] = own
    except Exception as error:  # noqa: BLE001
        print('the probes could not run:', error, file=sys.stderr)
        return 2
    time.sleep(3)
    events = probe.get('/events?since=%d' % start)
    dns_lines = open(options.dns).read().splitlines() if options.dns else []
    leaks, through, _ = analyse(events, runs, info, dns_lines, options.browser_address)
    tor_users = []
    for run, window in runs.items():
        if window == 'tor':
            more, tor_users = tor_checks(events, run)
            leaks += more
    proxied = [e for e in events if e['kind'] == 'proxy']
    report = {'runs': runs, 'pages': pages, 'through_proxy': through, 'tor_isolation_users': tor_users,
              'proxy_targets': sorted({e['proxy'] + ' ' + e['target'].split('?')[0] for e in proxied}), 'leaks': leaks}
    if options.json:
        with open(options.json, 'w') as out:
            json.dump({**report, 'events': events}, out, indent=1)
    for run, window in runs.items():
        print('%-8s %s: through the proxy: %s' % (window, run, ', '.join(through.get(run, [])) or '-'))
        result = pages.get(run)
        if isinstance(result, dict):
            print('         page: ' + json.dumps({k: v for k, v in result.items() if k not in ('run',)})[:900])
    if tor_users:
        print('tor isolation user names:', ', '.join(tor_users))
    print('proxy saw:', *report['proxy_targets'], sep='\n  ')
    for leak in leaks:
        print('LEAK [%s] %s: %s%s' % (leak['window'], leak['what'], leak['how'], (' (' + leak['request'] + ')') if 'request' in leak else ''))
    print('leaks:', len(leaks))
    return 1 if leaks else 0


if __name__ == '__main__':
    sys.exit(main())
