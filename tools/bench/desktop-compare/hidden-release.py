"""Run with run.py script hidden-release.py --gpu none --out DIR (#753).

Keep a visible tab, hide it and bring it back. The timer must fire only for
the hidden site, and the first page must still be available when selected.
"""
import os
from pathlib import Path
import sys
import time

sys.path.insert(0, '/kit')
import fixtures
import measure


class Options:
    size = '1280x800'
    renderer = 'pixman'
    browsers = os.getenv('TEST_BROWSER', 'summit')
    browser_env = [f'{browsers}:SUMMIT_HIDDEN_PROCESS_RELEASE_S=5', f'{browsers}:SUMMIT_HIDDEN_PROCESS_TRACE=1']


test = measure.Measurement(Options)
browser = test.browsers[0]
log = Path('/out/browser.log')
offset = log.stat().st_size


def releases():
    return log.read_bytes()[offset:].count(b': released memory in ')


try:
    test.start(browser, None, fixtures.url(1))
    time.sleep(7)
    if releases():
        test.fail('released a visible page or empty process')
    test.link(browser, 2)
    time.sleep(8)
    if releases() != 1:
        test.fail(f'expected one hidden page release, saw {releases()}')
    start = test.screen.key('ctrl+1')
    if not test.screen.color(fixtures.color(1), start, 10):
        test.fail('first tab failed to reappear')
finally:
    test.desk.stop()
