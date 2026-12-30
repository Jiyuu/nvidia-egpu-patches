#!/usr/bin/env python3
"""Per-drop hang signature from the kernel journal.

For each (boot offset, PCIe hotplug slot port) pair given, this finds the first surprise-removal event on that
slot ("Link Down" followed by "Card not present") after an optional start time, and reports:
- kernel and NVIDIA driver version of that boot;
- time of the first Xid 79 after the drop;
- nvidia-modeset "Error while waiting for GPU progress" lines from the drop to the end of the boot:
  count, first and last time, min / median / max interval between consecutive lines, and the distinct
  "count:free:get:put" tails;
- hung-task reports that name a pciehp IRQ thread as the likely holder, and the holder's state;
- whether nvEvoMakeRoom appears in any hung-task call trace;
- whether the same slot later logged "Card present" or "Link Up" (re-enumeration) in that boot;
- time of the last journal entry of the boot.

Usage: drop_signature.py BOOT:PORT[:SINCE] ...    e.g.  -38:0000:00:03.1   -1:0000:00:01.1:2026-12-30T09:45
Output: a TSV table on stdout. All numbers are computed here; nothing is typed in by hand.
"""
import datetime as dt
import re
import statistics
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kjournal  # noqa: E402

PROGRESS_RE = re.compile(r'Error while waiting for GPU progress: (0x[0-9a-f]+:\d+) (\d+:\d+:\d+:\d+)')
HELD_RE = re.compile(r'blocked on a semaphore likely last held by task (irq/\d+-pciehp)')
HUNG_RE = re.compile(r'^INFO: task (.+?) blocked for more than (\d+) seconds')
DRV_RE = re.compile(r'NVRM: loading NVIDIA UNIX .*?Kernel Module(?: for x86_64)?\s+(\d+\.\d+(?:\.\d+)?)')
KVER_RE = re.compile(r'^Linux version (\S+)')


def to_dt(ts):
    return dt.datetime.strptime(ts, '%Y-%m-%dT%H:%M:%S')


def analyse(boot, port, since=None):
    entries = list(kjournal.parse(kjournal.run_journal(boot, kernel=True)))
    last_any = kjournal.run_journal(boot, kernel=False)[-1:]
    last_ts = next(kjournal.parse(last_any), (None,))[0]
    kver = next((m.group(1) for _, _, msg in entries for m in [KVER_RE.search(msg)] if m), '?')
    drv = next((m.group(1) for _, _, msg in entries for m in [DRV_RE.search(msg)] if m), '?')
    slot_re = re.compile(re.escape(port) + r': pciehp: Slot\([^)]*\): (Link Down|Card not present|Card present|Link Up)')
    drop_i = None
    for i, (ts, _, msg) in enumerate(entries):
        if since and ts < since:
            continue
        m = slot_re.search(msg)
        if m and m.group(1) == 'Link Down':
            nxt = [e for e in entries[i + 1:i + 4] if slot_re.search(e[2])]
            if nxt and 'Card not present' in nxt[0][2]:
                drop_i = i
                break
    if drop_i is None:
        return None
    drop_ts = entries[drop_i][0]
    after = entries[drop_i:]
    xid = next((ts for ts, _, msg in after if 'Xid' in msg and ': 79,' in msg), '-')
    prog = [(ts, PROGRESS_RE.search(msg)) for ts, _, msg in after if PROGRESS_RE.search(msg)]
    times = [to_dt(ts) for ts, _ in prog]
    gaps = [(b - a).total_seconds() for a, b in zip(times, times[1:])]
    tails = sorted({f'{m.group(1)} {m.group(2)}' for _, m in prog})
    hung = [m.group(1) for _, _, msg in after for m in [HUNG_RE.search(msg)] if m]
    holders = sorted({m.group(1) for _, _, msg in after for m in [HELD_RE.search(msg)] if m})
    holder_states = sorted({re.sub(r'\s+', ' ', msg.split('state:')[1].split()[0])
                            for _, _, msg in after
                            if msg.startswith('task:irq/') and 'pciehp' in msg and 'state:' in msg})
    makeroom = any('nvEvoMakeRoom+' in msg for _, _, msg in after)
    # nvkms entry point a blocked task sleeps in: first reliable frame after a semaphore down()
    blocked_in = set()
    for i, (_, _, msg) in enumerate(after):
        if re.match(r'^\s*(down|down_interruptible)\+0x', msg):
            for _, _, nxt in after[i + 1:i + 4]:
                fm = re.match(r'^\s*([A-Za-z_]\w*)\+0x', nxt)
                if fm:
                    blocked_in.add(fm.group(1))
                    break
    reenum = sum(1 for _, _, msg in after[1:]
                 if slot_re.search(msg) and slot_re.search(msg).group(1) in ('Card present', 'Link Up'))
    loop_h = ''
    if times and last_ts:
        loop_h = f'{(to_dt(last_ts) - times[0]).total_seconds() / 3600:.2f}'
    return {
        'boot': boot, 'port': port, 'kernel': kver, 'driver': drv, 'drop': drop_ts, 'xid79': xid,
        'progress_n': len(prog), 'progress_first': prog[0][0] if prog else '-',
        'progress_last': prog[-1][0] if prog else '-',
        'gap_min_s': f'{min(gaps):.0f}' if gaps else '-',
        'gap_median_s': f'{statistics.median(gaps):.0f}' if gaps else '-',
        'gap_max_s': f'{max(gaps):.0f}' if gaps else '-',
        'progress_tails': '; '.join(tails) if tails else '-',
        'hung_task_reports': len(hung), 'hung_tasks': ','.join(sorted(set(hung))) or '-',
        'blocked_in': ','.join(sorted(blocked_in)) or '-',
        'lock_holder': ','.join(holders) or '-', 'holder_state': ','.join(holder_states) or '-',
        'nvEvoMakeRoom_in_trace': 'yes' if makeroom else 'no',
        'slot_reenumerated': 'yes' if reenum else 'no',
        'boot_last_entry': last_ts or '-', 'hours_first_progress_to_boot_end': loop_h or '-',
        'seconds_drop_to_boot_end': f'{(to_dt(last_ts) - to_dt(drop_ts)).total_seconds():.0f}' if last_ts else '-',
    }


def main():
    rows = []
    for spec in sys.argv[1:]:
        boot, rest = spec.split(':', 1)
        parts = rest.split(':')
        port = ':'.join(parts[:3])
        since = ':'.join(parts[3:]) or None
        r = analyse(boot, port, since)
        if r:
            rows.append(r)
        else:
            print(f'# no surprise removal on {port} in boot {boot}', file=sys.stderr)
    if not rows:
        return
    cols = list(rows[0].keys())
    print('\t'.join(cols))
    for r in rows:
        print('\t'.join(str(r[c]) for c in cols))


if __name__ == '__main__':
    main()
