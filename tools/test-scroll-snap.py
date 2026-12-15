#!/usr/bin/env python3
"""Exercise scrolling through an isolated Summit's built-in MCP server.

Serve tests/fixtures, launch a test browser with MCP enabled, then pass its URL,
tab and fixture URL. Read its access token from SUMMIT_TEST_MCP_TOKEN.
This navigates and scrolls the specified tab.
"""
import argparse
import json
import os
import time
import urllib.request


def check_smooth_scrolling(call, evaluate, reset):
    # Snap animations can mask a build with ordinary wheel animation disabled.
    evaluate("vertical.style.scrollSnapType = 'none'; vertical.tabIndex = 0; true")
    for target in ('y', 'vertical'):
        for gesture in ('wheel', 'down'):
            reset()
            evaluate('vertical.focus()' if target == 'vertical' else 'vertical.blur()')
            point = evaluate("""(() => {
                const box = vertical.getBoundingClientRect();
                return {x: box.left + 8, y: document.activeElement === vertical ? box.top + 8 : box.bottom + 32};
            })()""")
            evaluate('beginScrollRecording(); true')
            if gesture == 'wheel':
                call('scroll', **point, dy=1, activate=True)
            else:
                call('press_key', key='down', activate=True)

            deadline = time.monotonic() + 5
            previous = None
            while time.monotonic() < deadline:
                time.sleep(.25)
                state = evaluate('scrollState()')
                if state[target] > 0 and state == previous:
                    break
                previous = state
            else:
                raise AssertionError(f'{target} {gesture} did not settle at a positive offset')
            positions = evaluate(f"""recording = false;
                scrollSamples.filter(s => s.kind === 'raf').map(s => s.{target})""")
            if not any(0 < y < state[target] for y in positions):
                raise AssertionError(f'{target} {gesture} jumped to {state[target]} with no intermediate frame')
            if any(value for axis, value in state.items() if axis != target):
                raise AssertionError(f'{target} {gesture} also moved another scroller {state}')
            print(f'PASS {target} {gesture} moved {state[target]} px over {len(set(positions))} positions', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mcp-url', required=True)
    parser.add_argument('--tab', required=True)
    parser.add_argument('--fixture-url', required=True)
    parser.add_argument('--smooth', action='store_true',
                        help='Check smooth wheel and arrow key scrolling with snap disabled')
    args = parser.parse_args()
    token = os.environ['SUMMIT_TEST_MCP_TOKEN']

    def call(name, **arguments):
        payload = {'jsonrpc': '2.0', 'id': 1, 'method': 'tools/call',
                   'params': {'name': name, 'arguments': {'tab': args.tab, **arguments}}}
        request = urllib.request.Request(args.mcp_url, data=json.dumps(payload).encode(),
                    headers={'Authorization': 'Bearer ' + token, 'Content-Type': 'application/json'})
        with urllib.request.urlopen(request, timeout=20) as response:
            answer = json.load(response)
        if 'error' in answer:
            raise RuntimeError(answer['error'])
        result = answer['result']
        if result.get('isError'):
            raise RuntimeError(result['content'])
        text = result['content'][0]['text']
        try:
            return json.loads(text)
        except ValueError:
            return text

    def evaluate(expression):
        result = call('evaluate', expression=expression, timeout_ms=5000)
        if isinstance(result, dict) and 'value' in result:
            return result['value']
        return result

    def check_position(axis, expected):
        # Wait for the animation, then check that it stays at the snap point.
        deadline = time.monotonic() + 3
        while True:
            state = evaluate('scrollState()')
            if state[axis] == expected or time.monotonic() >= deadline:
                break
            time.sleep(.05)
        time.sleep(.15)
        state = evaluate('scrollState()')
        other = 'vertical' if axis == 'horizontal' else 'horizontal'
        assert state == {'x': 0, 'y': 0, axis: expected, other: 0}, state
        print(f'PASS {axis}={expected}; page and other container stay still', flush=True)

    def reset():
        evaluate('recording=false; scrollTo(0,0); horizontal.scrollLeft=0; vertical.scrollTop=0; true')
        time.sleep(.4)

    call('navigate', url=args.fixture_url)
    deadline = time.monotonic() + 30
    while evaluate("typeof scrollState==='function'") is not True:
        assert time.monotonic() < deadline, 'Fixture did not load'
        time.sleep(.1)
    print(f"Display scale: {evaluate('devicePixelRatio')}", flush=True)
    if args.smooth:
        check_smooth_scrolling(call, evaluate, reset)
        return

    # At 175% the second card's snap position falls between device pixels.
    for axis in ['horizontal', 'vertical']:
        dimension = 'offsetWidth' if axis == 'horizontal' else 'offsetHeight'
        step = evaluate(f"{axis}.firstElementChild.{dimension}")
        reset()
        point = evaluate(f"(()=>{{const r={axis}.getBoundingClientRect();return {{x:r.x+r.width/2,y:r.y+r.height/2}}}})()")
        delta = {'dx': 1, 'dy': 0} if axis == 'horizontal' else {'dx': 0, 'dy': 1}
        for index in range(1, 5):
            call('scroll', **point, **delta, activate=True)
            check_position(axis, index * step)
        for index in range(3, -1, -1):
            call('scroll', **point, **{key: -value for key, value in delta.items()}, activate=True)
            check_position(axis, index * step)
        # A count of one takes the burst path, which used to discard x/y/dx.
        call('scroll', **point, **delta, count=1, activate=True)
        check_position(axis, step)
        reset()
        call('scroll', **point, **delta, count=3, interval_ms=650, activate=True)
        check_position(axis, 3 * step)
        for invalid in ({'x': -1}, {'y': -1}, {'dx': 1001}):
            try:
                call('scroll', **{**point, **delta, **invalid}, count=1, activate=True)
            except RuntimeError:
                print(f'PASS rejects invalid burst {invalid}', flush=True)
            else:
                raise AssertionError(f'Invalid burst accepted: {invalid}')
        check_position(axis, 3 * step)
    reset()
    point = evaluate("(()=>{const r=vertical.getBoundingClientRect();return {x:r.x+r.width/2,y:r.y+r.height/2}})()")
    step = evaluate('vertical.firstElementChild.offsetHeight')
    evaluate('vertical.scrollTop=2*vertical.firstElementChild.offsetHeight')
    check_position('vertical', 2 * step)
    for direction, index in [(-1, 1), (1, 2)]:
        # Shorts relays out its player as the active card changes during a notch.
        evaluate("""window.resizedDuringScroll=false;
            vertical.addEventListener('scroll', () => requestAnimationFrame(() => {
                vertical.style.width = vertical.style.width ? '' : '325px';
                vertical.getBoundingClientRect();
                window.resizedDuringScroll = true;
            }), {once:true}); true""")
        call('scroll', **point, dy=direction, activate=True)
        check_position('vertical', index * step)
        assert evaluate('window.resizedDuringScroll') is True

    # Once settled, layout still follows the snapped card when its position changes.
    evaluate("vertical.prepend(vertical.firstElementChild.cloneNode(true)); true")
    check_position('vertical', 3 * step)
    evaluate("vertical.firstElementChild.remove(); true")
    check_position('vertical', 2 * step)
    reset()
    print('SCROLL_SNAP_RESULT PASS (both axes, reversal, targeted bursts, invalid input)', flush=True)


if __name__ == '__main__':
    main()
