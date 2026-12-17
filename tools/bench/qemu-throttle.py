#!/usr/bin/env python3
"""A real slowdown of the test VM for checking compare-builds.py (#613).

Used as its --hook: while a run of the named build is measured, the QEMU
process of the test VM is stopped for STOP ms in every PERIOD ms
(SIGSTOP/SIGCONT from this machine). The guest's clock keeps running, so in
theory everything takes PERIOD / (PERIOD - STOP) times as long. In practice a
pause costs the guest much more than its length (timers and frames due during
it pile up): 3 ms in every 100 ms cost about 13 % of a Speedometer score (one run) in
the bench VM, while 3 ms in every 500 ms was lost in the noise. So this is a slowdown of
unknown size; for a known one use compare-builds.py --self-test-slowdown.
Other builds run at full speed.

  compare-builds.py run ... --build a=/Data/b/x --build slow=/Data/b/x-copy \\
      --hook 'python3 tools/bench/qemu-throttle.py --pid-file VM/qemu.pid --build slow --stop-ms 3'

The hook is called as HOOK start|stop BUILD ROUND. The throttler's own
record (cycles, the share of wall time the VM was stopped) is appended to
--log.
"""
import argparse
import json
import os
import pathlib
import signal
import subprocess
import sys
import time


def throttle(pid, stop_ms, period_ms, log):
    running = True

    def finish(signum, frame):
        nonlocal running
        running = False
    signal.signal(signal.SIGTERM, finish)
    started = time.monotonic()
    stopped = 0.0
    cycles = 0
    try:
        while running:
            time.sleep((period_ms - stop_ms) / 1000)
            if not running:
                break
            began = time.monotonic()
            os.kill(pid, signal.SIGSTOP)
            try:
                time.sleep(stop_ms / 1000)
            finally:
                os.kill(pid, signal.SIGCONT)
            stopped += time.monotonic() - began
            cycles += 1
    finally:
        os.kill(pid, signal.SIGCONT)
        wall = time.monotonic() - started
        with open(log, 'a') as stream:
            stream.write(json.dumps({'cycles': cycles, 'wallSeconds': round(wall, 2),
                                     'stoppedShare': round(stopped / wall, 5) if wall else 0}) + '\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--pid-file', required=True, help='the QEMU process\'s pid file')
    parser.add_argument('--build', required=True, help='the build whose runs are slowed down')
    parser.add_argument('--stop-ms', type=float, default=3.0)
    parser.add_argument('--period-ms', type=float, default=100.0)
    parser.add_argument('--log', default='/tmp/qemu-throttle.jsonl')
    parser.add_argument('--run', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('event', nargs='?')
    parser.add_argument('name', nargs='?')
    parser.add_argument('round', nargs='?')
    args = parser.parse_args()
    pid = int(pathlib.Path(args.pid_file).read_text().split()[0])
    state = pathlib.Path(args.log + '.pid')
    if args.run:
        return throttle(pid, args.stop_ms, args.period_ms, args.log)
    if args.name != args.build:
        return 0
    if args.event == 'start':
        child = subprocess.Popen([sys.executable, __file__, '--run', '--pid-file', args.pid_file, '--build', args.build,
                                  '--stop-ms', str(args.stop_ms), '--period-ms', str(args.period_ms), '--log', args.log],
                                 start_new_session=True)
        state.write_text(str(child.pid))
    elif args.event == 'stop' and state.exists():
        child = int(state.read_text())
        try:
            os.kill(child, signal.SIGTERM)
            for _ in range(50):
                os.kill(child, 0)
                time.sleep(0.1)
        except ProcessLookupError:
            pass
        os.kill(pid, signal.SIGCONT)
        state.unlink()
    return 0


if __name__ == '__main__':
    sys.exit(main())
