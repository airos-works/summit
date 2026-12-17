#!/usr/bin/env python3
# wakes.py SECONDS: per-process and per-thread wake-ups over SECONDS, for every
# process in this (container's) PID namespace. A wake-up = the thread blocked
# on its own and ran again: voluntary_ctxt_switches (the same event air/OS's
# wakecount counts: a switch-in after the thread blocked). CPU = utime+stime.
import os, sys, time
HZ = os.sysconf('SC_CLK_TCK')
def snap():
    out = {}
    for pid in os.listdir('/proc'):
        if not pid.isdigit(): continue
        try:
            cmd = open(f'/proc/{pid}/cmdline','rb').read().split(b'\0')[0].decode(errors='replace')
            threads = {}
            for tid in os.listdir(f'/proc/{pid}/task'):
                try:
                    st = open(f'/proc/{pid}/task/{tid}/status').read()
                    name = st.split('\n',1)[0].split('\t',1)[1]
                    vol = int(st.split('voluntary_ctxt_switches:\t')[1].split()[0])
                    stat = open(f'/proc/{pid}/task/{tid}/stat').read().rsplit(')',1)[1].split()
                    cpu = int(stat[11]) + int(stat[12])
                    threads[tid] = (name, vol, cpu)
                except Exception: pass
            out[pid] = (os.path.basename(cmd), threads)
        except Exception: pass
    return out
secs = float(sys.argv[1])
a = snap(); time.sleep(secs); b = snap()
total = 0
rows = []
for pid, (cmd, threads) in b.items():
    if pid not in a: continue
    old = a[pid][1]
    per = []
    w = c = 0
    for tid, (name, vol, cpu) in threads.items():
        if tid not in old: continue
        dw, dc = vol - old[tid][1], cpu - old[tid][2]
        w += dw; c += dc
        if dw: per.append((dw, name, tid))
    rows.append((w, c, pid, cmd, sorted(per, reverse=True)[:6]))
for w, c, pid, cmd, per in sorted(rows, reverse=True):
    if not w and not c: continue
    total += w
    print(f'{cmd[:28]:28s} pid {pid:>6s}: {w:7d} wakeups {w/secs:8.2f}/s cpu {c*1000//HZ:7d} ms {c*100/HZ/secs:6.2f}%')
    for dw, name, tid in per:
        print(f'      {name[:24]:24s} {dw/secs:8.2f}/s')
print(f'all: {total/secs:.2f}/s over {secs:.0f} s')
