#!/usr/bin/env python3
"""Check live Summit renderer UIDs and isolation on the selected adb device (#708)."""
import argparse
import re
import subprocess


def adb(*args):
    return subprocess.check_output(['adb', *args], text=True, timeout=30)


def check_threads(pid):
    # Android itself also uses seccomp. Require Summit's successful TSYNC log
    # for this process as well as the sampled state of every live thread.
    log = adb('logcat', '-d', '--pid=' + pid, '-s', 'WPEAndroid:D')
    if 'Applied isolated renderer filter to all threads' not in log:
        raise SystemExit(f'{pid} has no filter installation log. Test immediately after launch.')
    status = adb('shell', f'cat /proc/{pid}/task/*/status')
    threads = status.split('Name:\t')[1:]
    if not threads or any('NoNewPrivs:\t1\n' not in thread or 'Seccomp:\t2\n' not in thread for thread in threads):
        raise SystemExit(f'{pid} has a missing thread status or filter')
    return len(threads)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', choices=('isolated', 'release'))
    args = parser.parse_args()
    package = 'works.airos.summit'
    processes = []
    for line in adb('shell', 'ps -A -o USER,PID,ARGS').splitlines():
        fields = line.split(None, 2)
        if len(fields) == 3 and fields[1].isdigit():
            processes.append(fields)
    browser = [user for user, _, name in processes if name == package]
    if len(browser) != 1:
        raise SystemExit('Start Summit and load a page on one Android user.')
    renderers = []
    for user, pid, name in processes:
        if name.startswith((package + ':WPENetworkProcess', package + ':WPEGPUProcess')) and user != browser[0]:
            raise SystemExit(f'Unexpected UID for {name}')
        if not name.startswith(package + ':WPEWebProcess'):
            continue
        if args.build == 'isolated':
            if not re.fullmatch(r'u\d+_i\d+', user) or user in renderers:
                raise SystemExit(f'{pid} lacks its own isolated UID ({user})')
            print(f'{pid} {user} with {check_threads(pid)} filtered threads')
        elif user != browser[0]:
            raise SystemExit(f'{pid} uses {user}, expected {browser[0]}')
        renderers.append(user)
    if not renderers:
        raise SystemExit('No live web processes')
    print(f'{args.build} passed for {len(renderers)} web processes')


if __name__ == '__main__':
    main()
