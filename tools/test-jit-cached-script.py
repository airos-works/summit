#!/usr/bin/env python3
"""Check FTL timing with an expired decoded script in an isolated air/OS guest.

Run in the guest with JSC_reportFTLCompileTimes=1 in the browser's environment.
Serve tests/fixtures over HTTP and supply SUMMIT_TEST_MCP_TOKEN to this test.
"""
import argparse
import json
import os
from pathlib import Path
import re
import time
from urllib.parse import urlsplit

from interop2026.mcp import Client, text_of
from native_crash_log import NativeCrashLog


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mcp-url', required=True)
    parser.add_argument('--tab', required=True)
    parser.add_argument('--fixture-url', required=True)
    parser.add_argument('--browser-log', required=True, type=Path, help='File receiving browser stderr')
    args = parser.parse_args()
    url = urlsplit(args.fixture_url)
    if url.scheme not in ('http', 'https') or not url.path.endswith('/jit-cached-script.html'):
        parser.error('Serve jit-cached-script.html and its external script over HTTP(S)')

    client = Client(args.mcp_url, os.environ['SUMMIT_TEST_MCP_TOKEN'])

    def call(name, **params):
        result = client.call(name, {'tab': args.tab, **params}, timeout=25)
        if result.get('isError'):
            raise RuntimeError(text_of(result))
        return json.loads(text_of(result))

    # A second navigation must not read the previous page's results.
    target = url._replace(query='run=' + str(time.time_ns()), fragment='').geturl()
    reports = Path.home() / 'config/var/log/Summit'
    with args.browser_log.open('rb') as log:
        log.seek(0, os.SEEK_END)
        existing = set(reports.glob('crash-*-WebProcess-*.txt'))
        crashes = NativeCrashLog()
        try:
            call('navigate', url=target)
            deadline = time.monotonic() + 90
            while time.monotonic() < deadline:
                time.sleep(1)
                state = call('evaluate', expression=(
                    f'location.href === {json.dumps(target)} && typeof results !== "undefined"'
                    ' && results.length === 10 && results'), timeout_ms=10000)
                if state.get('value'):
                    if state['value'] != [254744] + [57374744] * 9:
                        raise RuntimeError(f"Unexpected calculation results {state['value']}")
                    break
            else:
                raise RuntimeError('Timed out waiting for the cached script to finish')
        finally:
            # A compiler helper can be stopped in the debugger even when
            # another helper succeeds and the page reports all ten results.
            report = crashes.finish()
            if not report['passed']:
                raise RuntimeError(f'Native crash check failed {report}')
            new_reports = set(reports.glob('crash-*-WebProcess-*.txt')) - existing
            if new_reports:
                raise RuntimeError(f'New Summit crash reports {sorted(new_reports)}')
        if not re.search(rb'Optimized exerciseCachedScript#.* using FTL.* with FTL ', log.read()):
            raise RuntimeError('No new FTL timing for exerciseCachedScript in the browser log')
    print('PASS cached script calculations, FTL timing and native debugger checks')


if __name__ == '__main__':
    main()
