#!/usr/bin/env python3
"""Train Summit's Windows engine on the shared workload (#611, docs/pgo.md).

    pgo-guest.py OUT --ssh 'ssh -p 22401 -i KEY user@127.0.0.1' [--segment NAME ...]

The same training as pgo-train.ps1's, but with every segment of the shared
workload and for the Linux cross-build, whose engine runs in a Windows guest.
Runs on the machine that serves the workload (tools/pgo/serve.py, started
here on --port) and drives a Windows test account over SSH (OpenSSH server,
an administrator account signed in on the desktop): for each segment it ends
Summit, moves the profile (%LOCALAPPDATA%\\Summit) aside so the browser
starts fresh, starts the instrumented Summit on the desktop with its counters
in a directory of their own (SUMMIT_PGO_DIR) and the segment's URL, waits for
serve.py's OUT/serve/NAME.done (the live sites: opens one after the other,
45 s each), gives the processes 15 s to write their counters (they write
every 10 s: wtf/win/SummitPGOWriter.h), closes Summit and copies the
.profraw files to OUT/NAME/. Each segment is merged into
OUT/NAME.profdata and checked (tools/pgo/check-capture.py, MSVC names); then
tools/pgo/merge.py makes OUT/summit.profdata with the workload's weights.

The guest reaches the server as localhost (an SSH reverse forward), a secure
context, as Speedometer's cross-origin isolation needs. No wheel or key
input is sent: the training pages run without it. LLVM_PROFDATA names
llvm-profdata (the same LLVM version as clang-cl).
"""
import argparse
import base64
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
PGO = HERE.parent / 'pgo'
WORKLOAD = json.loads((PGO / 'workload.json').read_text())

# Starts Summit in the signed-in user's desktop session (a scheduled task:
# SSH sessions have no desktop) with the environment the training needs.
LAUNCH = r'''
$ErrorActionPreference = 'Stop'
Stop-Process -Name Summit -Force -ErrorAction SilentlyContinue
Start-Sleep 3
Get-Process | Where-Object { $_.ProcessName -like 'WebKit*' } | Stop-Process -Force -ErrorAction SilentlyContinue
$data = Join-Path $env:LOCALAPPDATA 'Summit'
if (Test-Path $data) { Move-Item $data "$data.pgo-$(Get-Date -Format yyyyMMddHHmmss)" }
$counters = Join-Path $env:USERPROFILE 'summit-pgo\SEGMENT'
if (Test-Path $counters) { Remove-Item -Recurse -Force $counters }
New-Item -ItemType Directory $counters | Out-Null
$bat = Join-Path $env:TEMP 'summit-pgo.cmd'
@(
  '@echo off',
  "set SUMMIT_PGO_DIR=$counters",
  'set JSC_numberOfGCMarkers=1',
  "start """" ""EXE"" ""URL"""
) -join "`r`n" | Set-Content -Encoding ascii $bat
$action = New-ScheduledTaskAction -Execute 'cmd.exe' -Argument "/c ""$bat"""
$principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited
Register-ScheduledTask -TaskName summit-pgo -Action $action -Principal $principal -Force | Out-Null
Start-ScheduledTask -TaskName summit-pgo
Start-Sleep 2
Unregister-ScheduledTask -TaskName summit-pgo -Confirm:$false
'''

# Opens a URL in the browser that LAUNCH started (a new tab: Summit hands it to
# the running instance).
OPEN = r'''
$ErrorActionPreference = 'Stop'
$action = New-ScheduledTaskAction -Execute "EXE" -Argument '"URL"'
$principal = New-ScheduledTaskPrincipal -UserId "$env:USERDOMAIN\$env:USERNAME" -LogonType Interactive -RunLevel Limited
Register-ScheduledTask -TaskName summit-pgo-open -Action $action -Principal $principal -Force | Out-Null
Start-ScheduledTask -TaskName summit-pgo-open
Start-Sleep 2
Unregister-ScheduledTask -TaskName summit-pgo-open -Confirm:$false
'''

# Closes the windows (Summit saves and ends its helpers), then ends what is left.
CLOSE = r'''
Get-Process Summit -ErrorAction SilentlyContinue | ForEach-Object { $_.CloseMainWindow() | Out-Null }
for ($i = 0; $i -lt 20 -and (Get-Process Summit -ErrorAction SilentlyContinue); $i++) { Start-Sleep 1 }
Stop-Process -Name Summit -Force -ErrorAction SilentlyContinue
Get-Process | Where-Object { $_.ProcessName -like 'WebKit*' } | Stop-Process -Force -ErrorAction SilentlyContinue
Get-ChildItem (Join-Path $env:USERPROFILE 'summit-pgo\SEGMENT') -Filter *.profraw | ForEach-Object { "{0} {1}" -f $_.Name, $_.Length }
'''


def powershell(ssh, script):
    # Not on standard input: PowerShell runs that line by line, as if typed.
    encoded = base64.b64encode(script.encode('utf-16-le')).decode()
    command = ssh + ['powershell', '-NoProfile', '-NonInteractive', '-EncodedCommand', encoded]
    result = subprocess.run(command, text=True, capture_output=True)
    if result.returncode:
        sys.exit(f'PowerShell in the guest failed: {result.stderr}')
    return result.stdout


def segment(args, ssh, name):
    spec = WORKLOAD['segments'][name]
    done = args.out / 'serve' / f'{name}.done'
    done.unlink(missing_ok=True)
    # Live sites report nothing: each is opened here and stays for a while.
    urls = spec.get('urls')
    url = urls[0] if urls else f'http://localhost:{args.port}/__pgo/segment/{name}'
    print(f'{name}: {url}', flush=True)
    powershell(ssh, LAUNCH.replace('SEGMENT', name).replace('EXE', args.exe).replace('URL', url))
    started = time.monotonic()
    timeout = spec.get('timeout', 0)
    for number in range(1, len(urls or ()) + 1):
        time.sleep(spec['dwell'] + 30)
        if number < len(urls):
            print(f'{name}: {urls[number]}', flush=True)
            powershell(ssh, OPEN.replace('EXE', args.exe).replace('URL', urls[number]))
    while not urls and not done.exists():
        if time.monotonic() - started > timeout:
            powershell(ssh, CLOSE.replace('SEGMENT', name))
            sys.exit(f'{name}: not finished after {timeout} s')
        time.sleep(5)
    print(f'{name}: finished in {time.monotonic() - started:.0f} s', flush=True)
    time.sleep(15)
    print(powershell(ssh, CLOSE.replace('SEGMENT', name)), end='', flush=True)
    raw = args.out / name
    raw.mkdir(parents=True, exist_ok=True)
    for old in raw.glob('*.profraw'):
        old.unlink()
    remote = f'{args.user_profile}/summit-pgo/{name}/*.profraw'
    subprocess.run(args.scp + [f'{args.host}:{remote}', str(raw)], check=True)
    files = sorted(str(path) for path in raw.glob('*.profraw'))
    if not files:
        sys.exit(f'{name}: no counters')
    profdata = args.out / f'{name}.profdata'
    subprocess.run([args.llvm_profdata, 'merge', '-o', str(profdata)] + files, check=True)
    subprocess.run([sys.executable, str(PGO / 'check-capture.py'), 'clang', str(profdata), '--names', 'msvc',
                    '--llvm-profdata', args.llvm_profdata], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('out', type=Path)
    parser.add_argument('--ssh', required=True, help='the ssh command for the guest, without a command')
    parser.add_argument('--scp', default='', help='the scp options for the guest (default: from --ssh)')
    parser.add_argument('--user-profile', default='C:/Users/Tester', help="the account's profile directory")
    parser.add_argument('--exe', default=r'$env:LOCALAPPDATA\Programs\Summit\Summit.exe', help='the instrumented Summit in the guest')
    parser.add_argument('--port', type=int, default=8940)
    parser.add_argument('--segment', action='append', choices=WORKLOAD['train'])
    parser.add_argument('--checkouts', type=Path, default=HERE.parents[1] / '.cache')
    parser.add_argument('--llvm-profdata', default=os.environ.get('LLVM_PROFDATA', 'llvm-profdata-20'))
    args = parser.parse_args()
    args.out = args.out.resolve()
    args.out.mkdir(parents=True, exist_ok=True)
    ssh = shlex.split(args.ssh)
    args.host = ssh[-1]
    # scp takes ssh's options, with -P for the port.
    options = ssh[1:-1]
    args.scp = shlex.split(args.scp) if args.scp else ['scp', '-q'] + [('-P' if option == '-p' else option) for option in options]
    server = subprocess.Popen([sys.executable, str(PGO / 'serve.py'), str(args.out / 'serve'), '--port', str(args.port),
                               '--speedometer', str(args.checkouts / 'speedometer-3.1'),
                               '--jetstream', str(args.checkouts / 'jetstream-3.0'),
                               '--motionmark', str(args.checkouts / 'motionmark-1.3.1')])
    forward = subprocess.Popen(ssh[:-1] + ['-N', '-o', 'ExitOnForwardFailure=yes', '-R', f'{args.port}:127.0.0.1:{args.port}', ssh[-1]])
    try:
        time.sleep(3)
        if server.poll() is not None or forward.poll() is not None:
            sys.exit('the server or the forward did not start')
        names = args.segment or WORKLOAD['train']
        for name in names:
            segment(args, ssh, name)
        if not args.segment:
            subprocess.run([sys.executable, str(PGO / 'merge.py'), 'clang', str(args.out / 'summit.profdata'), str(args.out)],
                           check=True, env={**os.environ, 'LLVM_PROFDATA': args.llvm_profdata})
            subprocess.run([sys.executable, str(PGO / 'check-capture.py'), 'clang', str(args.out / 'summit.profdata'),
                            '--merged', '--names', 'msvc', '--llvm-profdata', args.llvm_profdata], check=True)
    finally:
        forward.terminate()
        server.terminate()


if __name__ == '__main__':
    main()
