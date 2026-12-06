#!/usr/bin/env python3
"""BrowserAudit (browseraudit.com) in a test copy of Summit on the test machine.

  browseraudit.py BUILD [--out FILE] [--keep] [--profile FOLDER] [--window normal|private|tor]

Starts $SUMMIT_REMOTE_DIR/BUILD/apps/Summit with a fresh profile and its MCP
server on, opens https://browseraudit.com/, turns result reporting off and
presses "Test me" (every default category: what a user who clicks the button
gets), waits for the suite to end (about 6 minutes), and writes a JSON report:
the pass / warning / critical / skip counts and every test that did not pass,
with its category, title and the reason BrowserAudit gives. Prints a summary.
The site shows no version: compare runs by their test count (the default
set had 431 tests on 6 December 2026) and the tests' ids.

First it checks one thing the site cannot: a cookie whose Expires is a minute
ahead of the server's Date must be kept when the server's clock is 10 minutes
behind this one. A machine whose clock runs fast lost BrowserAudit's
server-set test cookies that way and got 6 critical results (#489). This
script serves that page itself, on a free port of the address the test
machine reaches it by; the report's "clock_cookie" is "kept" or "dropped".

Environment: SUMMIT_SSH, SUMMIT_REMOTE_DIR (default /boot/home/interop) and
SUMMIT_HOST as in sp3.sh; AUDIT_ENV adds NAME=VALUE settings for that Summit.
Issue #489 has the first run.
"""
import argparse
import email.utils
import http.server
import json
import os
import pathlib
import shlex
import socket
import subprocess
import sys
import threading
import time

KIT = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(KIT))
import mcp  # noqa: E402

SSH = shlex.split(os.environ.get('SUMMIT_SSH', 'ssh -F /mnt/HaikuWork/x399/ssh/config ws-haiku'))
DIR = os.environ.get('SUMMIT_REMOTE_DIR', '/boot/home/interop')
HOST = os.environ.get('SUMMIT_HOST', '192.168.1.219')
PORT, TOKEN = 7843, 'browseraudit'
# The clock check's server pretends to be this far behind (see the docstring).
SKEW = 600


class ClockHandler(http.server.BaseHTTPRequestHandler):
    """/clock: a page. /clock/set: a cookie that lives 60 s by a Date SKEW s in the past. /clock/get: kept or dropped."""

    def date_time_string(self, timestamp=None):
        return email.utils.formatdate(time.time() - SKEW, usegmt=True)

    def do_GET(self):
        body, headers = b'', []
        if self.path == '/clock':
            body = b'<!DOCTYPE html><title>clock check</title>Cookie expiry against the server clock (#489)'
            headers.append(('Content-Type', 'text/html'))
        elif self.path == '/clock/set':
            expires = email.utils.formatdate(time.time() - SKEW + 60, usegmt=True)
            headers.append(('Set-Cookie', f'clockcheck=1; Path=/; Expires={expires}'))
        elif self.path == '/clock/get':
            body = b'kept' if 'clockcheck=1' in (self.headers.get('Cookie') or '') else b'dropped'
        else:
            self.send_error(404)
            return
        self.send_response(200)
        for name, value in headers + [('Cache-Control', 'no-store'), ('Content-Length', str(len(body)))]:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def start_clock_server():
    """Serves ClockHandler on the address the test machine reaches this one by; returns its /clock URL."""
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.connect((HOST, 9))
    address = probe.getsockname()[0]
    probe.close()
    server = http.server.ThreadingHTTPServer((address, 0), ClockHandler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return f'http://{address}:{server.server_address[1]}/clock'

# Runs in the page when the suite has ended: counts and the tests that did not pass.
COLLECT = r"""(async () => {
  const counts = {};
  for (const kind of ['pass', 'warning', 'critical', 'skip']) {
    const badge = document.getElementById('browseraudit-tally-' + kind);
    counts[kind] = badge ? Number(badge.textContent.trim()) : null;
  }
  const outcomeOf = item => item.classList.contains('list-group-item-danger') ? 'critical'
      : item.classList.contains('list-group-item-warning') ? 'warning'
      : item.classList.contains('list-group-item-info') ? 'skip'
      : item.querySelector('.glyphicon-ok') ? 'pass' : 'pending';
  const tests = [];
  for (const item of document.querySelectorAll('div.list-group-item[id^="browseraudit-test-"]')) {
    const path = [];
    for (let panel = item.closest('.panel'); panel; panel = panel.parentElement.closest('.panel')) {
      const title = panel.querySelector(':scope > .panel-heading .panel-title > a');
      if (title && panel.id !== 'browseraudit-test-results') path.unshift(title.textContent.trim());
    }
    const label = item.querySelector('.label');
    const test = {
      id: Number(item.id.replace('browseraudit-test-', '')),
      category: path.join(' / '),
      title: ((label ? label.textContent.trim() + ': ' : '') + item.querySelector('.test-title').textContent.trim()),
      outcome: outcomeOf(item),
    };
    if (test.outcome !== 'pass') {
      // The reason is written into the report box when it is first opened.
      const report = item.querySelector('.list-group-item-text');
      if (report && !report.textContent.trim())
        item.querySelector('a.list-group-item-heading').click();
      await new Promise(resolve => setTimeout(resolve, 50));
      const text = report ? report.innerText : '';
      const match = text.match(/for the following reason: ([^\n]*?)(?:Test function:|$)/);
      test.reason = match ? match[1].trim() : text.split('\n')[0];
    }
    tests.push(test);
  }
  const tally = {};
  for (const test of tests) tally[test.outcome] = (tally[test.outcome] || 0) + 1;
  return { url: location.href, userAgent: navigator.userAgent, scoreboard: counts, tally, tests };
})()"""


def ssh(command, detach=False):
    argv = SSH[:1] + (['-f', '-n'] if detach else []) + SSH[1:] + [command]
    return subprocess.run(argv, stdin=subprocess.DEVNULL, check=False)


def kill_test_copies():
    ssh(f"for sig in TERM KILL; do kill -$sig $(ps | grep -E '{DIR}/x[a-z0-9]*/(apps/Summit|lib/summit-webkit/)' "
        "| grep -v grep | awk '{print $(NF-3)}') 2>/dev/null; sleep 2; done; true")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('build', nargs='?', help='test copy folder under SUMMIT_REMOTE_DIR (package-extracted, RPATH patched)')
    parser.add_argument('--print-collect', action='store_true',
                        help='print the script that reads the results off the page (browseraudit-chrome.mjs uses it)')
    parser.add_argument('--out', help='JSON report (default results/browseraudit-BUILD-DATE.json in the kit folder)')
    parser.add_argument('--keep', action='store_true', help='leave Summit running afterwards')
    parser.add_argument('--profile', help='use this profile folder on the test machine as it is (default: a fresh '
                        'one in SUMMIT_REMOTE_DIR/paudit), e.g. to rerun in a profile that has seen the suite before')
    parser.add_argument('--window', choices=['normal', 'private', 'tor'], default='normal',
                        help='run the suite in a window of this kind (private windows have their own cookie store)')
    parser.add_argument('--timeout', type=int, default=3600)
    args = parser.parse_args()
    if args.print_collect:
        print(COLLECT)
        return 0
    if not args.build:
        parser.error('BUILD is required')
    out = pathlib.Path(args.out or KIT / 'results' / f"browseraudit-{args.build}-{time.strftime('%Y%m%d-%H%M')}.json")
    out.parent.mkdir(parents=True, exist_ok=True)

    x = f'{DIR}/{args.build}'
    profile = args.profile or f'{DIR}/paudit'
    kill_test_copies()
    if not args.profile:
        ssh(f'rm -rf {profile}; mkdir -p {profile}')
    # SUMMIT_MCP_PRIVATE: the tools see private and Tor windows too.
    env = (f'WEBKIT_EXEC_PATH={x}/lib/summit-webkit SUMMIT_MCP=1 SUMMIT_MCP_LOCAL=0 SUMMIT_MCP_PORT={PORT} '
           f'SUMMIT_MCP_TOKEN={TOKEN} SUMMIT_MCP_PRIVATE=1 {os.environ.get("AUDIT_ENV", "")}')
    clock_url = start_clock_server()
    ssh(f"cd {x} && exec env {env} {x}/apps/Summit --profile {profile} {clock_url} "
        f"> {DIR}/browseraudit-{args.build}.log 2>&1 < /dev/null", detach=True)

    client = None
    deadline = time.time() + args.timeout
    tab = None

    def call(tool, arguments, timeout=60):
        return mcp.text_of(client.call(tool, arguments, timeout=timeout))

    def evaluate(expression, timeout_ms=15000):
        reply = call('evaluate', {'tab': tab, 'expression': expression, 'timeout_ms': timeout_ms,
                                  'max_bytes': 8 << 20},
                     timeout=timeout_ms / 1000 + 30)
        try:
            value = json.loads(reply)
        except ValueError:
            return reply
        # Values other than strings come back described: {"type": "boolean", "value": true}.
        if isinstance(value, dict) and 'type' in value and 'value' in value:
            return value['value']
        return value

    state = 'clock'
    clock = None
    report = None
    while time.time() < deadline:
        time.sleep(10)
        try:
            if client is None:
                client = mcp.Client(f'http://{HOST}:{PORT}/mcp', TOKEN).init()
            if state == 'clock':
                tabs = json.loads(call('tabs', {}))
                ids = [t['id'] for w in tabs.get('windows', []) for t in w.get('tabs', [])
                       if (t.get('url') or t.get('address') or '') == clock_url and not t.get('loading')]
                if not ids:
                    print(f'{args.build}: waiting for the clock page', flush=True)
                    continue
                tab = ids[0]
                clock = evaluate("(async () => { await fetch('/clock/set', { cache: 'no-store' }); "
                                 "return (await fetch('/clock/get', { cache: 'no-store' })).text(); })()")
                print(f'{args.build}: cookie from a server clock {SKEW // 60} min behind: {clock}', flush=True)
                if args.window == 'normal':
                    call('navigate', {'tab': tab, 'url': 'https://browseraudit.com/'})
                tab = None
                state = 'start'
                continue
            if tab is None and args.window != 'normal' and state == 'start':
                call('open_window', {'kind': args.window, 'url': 'https://browseraudit.com/'})
                state = 'window'
                continue
            if tab is None:
                tabs = json.loads(call('tabs', {}))
                for window in tabs.get('windows', []):
                    if args.window != 'normal' and not window.get('private'):
                        continue
                    for t in window.get('tabs', []):
                        if 'browseraudit.com' in (t.get('url') or t.get('address') or '') and not t.get('loading'):
                            tab = t['id']
                if tab is None:
                    print(f'{args.build}: waiting for the page', flush=True)
                    continue
            if state in ('start', 'window'):
                # "Test me" goes to /test?categories=...&sendresults=false.
                where = evaluate("(() => { if (location.pathname === '/test') return 'running'; "
                                 "const off = document.getElementById('sendresults-off'); "
                                 "const go = document.querySelector('.browseraudit-start'); "
                                 "if (!off || !go) return 'not ready'; off.click(); go.click(); return 'clicked'; })()")
                if where == 'running':
                    state = 'running'
                    started = time.time()
                    print(f'{args.build}: suite running in tab {tab}', flush=True)
                continue
            # "The test suite has finished executing." (with result reporting off)
            text = evaluate("(document.getElementById('notification-bar') || document.body).innerText.slice(0, 200)")
            if not isinstance(text, str) or 'has finished executing' not in text:
                continue
            time.sleep(3)
            seconds = round(time.time() - started)
            report = evaluate(COLLECT, timeout_ms=120000)
            break
        except Exception as error:  # the browser may still be starting, or busy
            print(f'{args.build}: waiting ({error.__class__.__name__}: {str(error)[:120]})', flush=True)
            client = None if 'Connection' in str(error) or 'timed out' in str(error) else client
    if not args.keep:
        kill_test_copies()
    if not isinstance(report, dict):
        print(f'{args.build}: no result ({report!r:.200})')
        return 1
    report['build'] = args.build
    report['window'] = args.window
    report['clock_cookie'] = clock
    # The suite's run time (to within the 10 s polling): slow page loads show here first.
    report['seconds'] = seconds
    report['date'] = time.strftime('%Y-%m-%d %H:%M')
    out.write_text(json.dumps(report, indent=1) + '\n')
    tally = report['tally']
    print(f"{args.build}: {tally.get('pass', 0)} passed, {tally.get('warning', 0)} warnings, "
          f"{tally.get('critical', 0)} critical, {tally.get('skip', 0)} skipped"
          f" ({len(report['tests'])} tests in {seconds // 60} min {seconds % 60} s) -> {out}")
    if clock != 'kept':
        print(f'  CLOCK    a cookie from a server whose clock is {SKEW // 60} min behind was {clock} (#489)')
    for test in report['tests']:
        if test['outcome'] in ('critical', 'warning', 'skip', 'pending'):
            print(f"  {test['outcome']:8} {test['category']} :: {test['title']} -- {test.get('reason', '')}")
    return 0


if __name__ == '__main__':
    sys.exit(main())
