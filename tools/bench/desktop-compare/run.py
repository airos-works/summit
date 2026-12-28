#!/usr/bin/env python3
"""Summit and Ardia on the same Linux desktop: start, pages, tabs, windows, memory, idle use (#748).

Both browsers run from their .deb packages in one container (Dockerfile) on a sway desktop without a screen, and are
timed from outside: screenwatch.c copies every frame the compositor shows and types the keys. Nothing runs in the
browsers, no debugging port is open, and both get the same keys, pages, window size and scale.

  mkdir -p debs     # summit-browser_*_amd64.deb summit-browser-gnome_*_amd64.deb Ardia-*-linux-x64.deb
  docker build -t summit-desktop-compare:3 tools/bench/desktop-compare
  python3 tools/bench/desktop-compare/run.py times  --out results/times --rounds 12 --cpus 24-27,52-55
  python3 tools/bench/desktop-compare/run.py memory --out results/memory --rounds 3
  python3 tools/bench/desktop-compare/run.py idle   --out results/idle --rounds 3
  python3 tools/bench/desktop-compare/run.py background --out results/background
  python3 tools/bench/desktop-compare/run.py speedometer --out results/speedometer --rounds 5 --speedometer CHECKOUT
  python3 tools/bench/desktop-compare/run.py motionmark --out results/mm --motionmark CHECKOUT --rounds 3 \
      --browsers summit,summit@off --overlay off=EMPTY_DIR --same-engine --browser-env summit@off:SUMMIT_CANVAS_READ_RULE=0
  python3 tools/bench/desktop-compare/run.py report results/*    # the tables, from samples.jsonl

What is measured (measure.py does it, desktop.py has the desktop, fixtures.py the pages): see measure.py.

What both get: a home folder on a tmpfs (the profile), a page server in the container and no other network (--network
none), so that update checks and list downloads end at once; both with their sandboxes on.
First-run windows: a new profile holds the files that say the setup is done, and nothing else (desktop.py): Summit's
profile.json; Ardia's onboarding.json, telemetry.json (not sharing), release-notes.json (seen) and session.json with the
one setting that opens other programs' links as tabs instead of small windows of their own.

script FILE runs your own Python file in the container, for a trace or an experiment; these modules
are in /kit (see Measurement in measure.py).

--gpu nvidia passes the NVIDIA card and the driver libraries of --nvidia-root (the host's) to the container, --gpu dri a Mesa card
(/dev/dri), --gpu none draws everything with llvmpipe. --overlay NAME=DIR (files laid over
/opt/summit) tests another build of Summit than the image's; --browsers summit runs it alone, --browsers
summit,summit@NAME the package against an overlay, alternating. Every start reads from /proc/PID/maps which engine the
interface, network, web and GPU processes have, and writes the build ID ("engine" in samples.jsonl, first lines of the
report). The run ends when it is not the overlay's, not the one of --expect BROWSER=BUILDID, or the same in two
browsers; --same-engine allows the last, to compare a switch in an overlay's own bin/summit. --env SUMMIT_SHELL=kde
measures Summit's KDE interface (an image with summit-browser-kde and qt6-wayland as well); the report says which
program ran.
"""
import argparse
import glob
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent


def nvidia(root):
    """The card, and the user-space driver from a root folder (the host's, or a copy of the driver's files), which must
    have the kernel module's version. libnvidia-allocator must be there: the compositor's buffers come from it."""
    options = []
    for device in ['/dev/nvidia0', '/dev/nvidiactl', '/dev/nvidia-uvm', '/dev/nvidia-uvm-tools', '/dev/nvidia-modeset', '/dev/dri']:
        if os.path.exists(device):
            options += ['--device', device]
    lib = 'usr/lib/x86_64-linux-gnu'
    for pattern in (f'{lib}/lib*nvidia*.so*', f'{lib}/libcuda.so*', f'{lib}/gbm/nvidia*', 'usr/share/glvnd/egl_vendor.d/*nvidia*',
                    'usr/share/egl/egl_external_platform.d/*nvidia*', 'usr/share/vulkan/icd.d/nvidia*'):
        for f in glob.glob(f'{root}/{pattern}'):
            options += ['-v', f'{os.path.realpath(f)}:/{os.path.relpath(f, root)}:ro']
    return options


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('what', choices=['times', 'memory', 'idle', 'background', 'speedometer', 'motionmark', 'size', 'report', 'script'])
    parser.add_argument('folders', nargs='*', help='report: the result folders; script: a Python file to run inside')
    parser.add_argument('--out', type=pathlib.Path)
    parser.add_argument('--image', default='summit-desktop-compare:3')
    parser.add_argument('--name', default='summit-desktop-compare')
    parser.add_argument('--browsers', default='summit,ardia')
    parser.add_argument('--rounds', type=int, default=10)
    parser.add_argument('--max-others', type=float, default=25, help='percent of the CPUs other work may use in a round')
    parser.add_argument('--quiet-wait', type=float, default=1, help='minutes to wait before a session until others use under half of --max-others')
    parser.add_argument('--repeats', type=int, default=10, help='extra rounds for those that other work disturbed')
    parser.add_argument('--cpus', default='', help='cpuset (docker --cpuset-cpus)')
    parser.add_argument('--memory', default='16g')
    parser.add_argument('--gpu', choices=['nvidia', 'dri', 'none'], default='nvidia')
    parser.add_argument('--nvidia-root', type=pathlib.Path, default='/', help='where the NVIDIA user-space driver is')
    parser.add_argument('--size', default='1280x800')
    parser.add_argument('--overlay', action='append', default=[], metavar='NAME=DIR', help='files for /opt/summit, as browser summit@NAME')
    parser.add_argument('--expect', action='append', default=[], metavar='BROWSER=BUILDID', help='stop unless this browser has this engine (from 8 digits on)')
    parser.add_argument('--same-engine', action='store_true', help='two browsers may have the same engine: a switch is compared')
    parser.add_argument('--speedometer', type=pathlib.Path, help='a pristine Speedometer 3.1 checkout')
    parser.add_argument('--motionmark', type=pathlib.Path, help='a pristine MotionMark 1.3.1 checkout')
    parser.add_argument('--browser-env', action='append', default=[], metavar='BROWSER:SUMMIT_KEY=VALUE',
                        help='set a switch just for this browser, including warm-up (recorded in samples.jsonl)')
    parser.add_argument('--env', action='append', default=[], help='environment for the measurement')
    args = parser.parse_args()
    if args.what == 'report':
        sys.path.insert(0, str(HERE))
        import report
        return report.main(args.folders)
    if not args.out:
        parser.error('--out')
    if args.what in ('speedometer', 'motionmark') and not getattr(args, args.what):
        parser.error(f'{args.what} requires --{args.what}')
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    command = ['docker', 'run', '--rm', '--init', '--name', args.name, '--network', 'none', '--memory', args.memory, '--shm-size', '2g',
               '--cpu-shares', '100000',  # before the machine's other containers where they share these CPUs
               '--cap-add', 'SYS_ADMIN', '--cap-add', 'NET_ADMIN', '--cap-add', 'SYS_PTRACE', '--cap-add', 'PERFMON',
               '--security-opt', 'seccomp=unconfined', '--security-opt', 'apparmor=unconfined',
               # Summit's sandbox (bubblewrap) mounts a /proc of its own, which needs an unmasked one here.
               '--security-opt', 'systempaths=unconfined',
               '--tmpfs', '/home/bench:exec,size=4g', '--tmpfs', '/run', '--tmpfs', '/templates:exec,size=4g',
               '-v', f'{HERE}:/kit:ro', '-v', f'{out}:/out']
    if args.cpus:
        command += ['--cpuset-cpus', args.cpus]
    if args.gpu == 'nvidia':
        command += nvidia(args.nvidia_root.resolve())
    elif args.gpu == 'dri':
        command += ['--device', '/dev/dri']
    for overlay in args.overlay:
        name, folder = overlay.split('=', 1)
        command += ['-v', f'{pathlib.Path(folder).resolve()}:/overlay/{name}:ro']
    if args.speedometer:
        command += ['-v', f'{args.speedometer.resolve()}:/speedometer:ro', '-v', f'{HERE.parent}:/src/tools/bench:ro']
    if args.motionmark:
        command += ['-v', f'{args.motionmark.resolve()}:/motionmark:ro', '-v', f'{HERE.parents[1]}/pgo:/src/tools/pgo:ro']
    for pair in args.env:
        command += ['-e', pair]
    if args.what == 'script':
        script = pathlib.Path(args.folders[0]).resolve()
        command += ['-v', f'{script}:/script.py:ro', args.image, 'python3', '-Bu', '/script.py']
    else:
        command += [args.image, 'python3', '-Bu', '/kit/measure.py', args.what, '--browsers', args.browsers, '--rounds', str(args.rounds),
                    '--size', args.size, '--max-others', str(args.max_others), '--repeats', str(args.repeats),
                    '--quiet-wait', str(args.quiet_wait)]
        for pair in args.browser_env:
            command += ['--browser-env', pair]
        for pair in args.expect:
            command += ['--expect', pair]
        if args.same_engine:
            command += ['--same-engine']
        if args.gpu == 'none':  # sway's GLES renderer needs a card
            command += ['--renderer', 'pixman']
    return subprocess.run(command).returncode


if __name__ == '__main__':
    sys.exit(main())
