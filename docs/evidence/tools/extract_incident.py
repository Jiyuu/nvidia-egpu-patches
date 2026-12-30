#!/usr/bin/env python3
"""Extract a sanitized, deduplicated kernel-journal excerpt for an incident window.

Usage:
  extract_incident.py --boot -1 --since "2026-12-30 09:45:55" --until "2026-12-30 09:52:30" > out.log
  extract_incident.py --input saved_short_iso.txt ... > out.log   (re-run on a saved journal dump)

What it does:
- Trace blocks ("cut here" ... "end trace", and hung-task reports "INFO: task" ... last "</TASK>") are kept whole.
  A later block whose call-trace function list is identical to an earlier one is replaced by one marker line.
- Every other line is kept only if it belongs to a subsystem relevant to the incident (PCIe hotplug, Thunderbolt,
  USB hub disconnect/re-enumeration, NVIDIA, DRM). Dropped lines are counted per source in the header.
- Of the kept lines, the first 3 of each message shape (numbers normalized) are printed; the rest are counted.
  The table at the end lists every shape that was cut, with its total count and first/last time.
- All output is sanitized by kjournal.redact().
"""
import argparse
import collections
import re
import sys
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kjournal  # noqa: E402

KEEP_RE = re.compile(
    r'pciehp|pcieport|thunderbolt|NVRM|nvidia|nvkms|\[drm|drm:|'
    r'^usb \S+: USB disconnect|^hub \S+: USB hub found|^usb \S+: new .*USB device number|sysrq')
BLOCK_START_RE = re.compile(r'-+\[ cut here \]-+|^INFO: task .* blocked for more than')
TRACE_FUNC_RE = re.compile(r'^\s+(\?\s+)?([A-Za-z_][\w.]*)\+0x')
KEEP_PER_SHAPE = 3


def read_lines(args):
    if args.input:
        with open(args.input, encoding='utf-8', errors='replace') as f:
            return f.read().splitlines()
    return kjournal.run_journal(args.boot, args.since, args.until, kernel=True)


def split_blocks(entries):
    """Return a list of items: ('line', entry) or ('block', [entries])."""
    items, i, n = [], 0, len(entries)
    while i < n:
        ts, ident, msg = entries[i]
        if BLOCK_START_RE.search(msg):
            hung = msg.startswith('INFO: task')
            block = [entries[i]]
            i += 1
            while i < n:
                block.append(entries[i])
                m = entries[i][2]
                i += 1
                if not hung and m.startswith('---[ end trace'):
                    break
                if hung and m.strip() == '</TASK>':
                    nxt = entries[i][2] if i < n else ''
                    if not (nxt.startswith('INFO: task') or nxt.startswith('task:')):
                        break
            items.append(('block', block))
        else:
            items.append(('line', entries[i]))
            i += 1
    return items


def block_signature(block):
    funcs = []
    for _, _, msg in block:
        m = TRACE_FUNC_RE.match(msg)
        if m and not m.group(1):
            funcs.append(m.group(2))
    return (kjournal.shape(block[0][2]), tuple(funcs))


def render_block(block):
    out, skipping_modules = [], False
    for ts, ident, msg in block:
        if msg.startswith('Modules linked in:'):
            out.append(f'{ts} {ident}: Modules linked in: <omitted>')
            skipping_modules = True
            continue
        if skipping_modules:
            # continuation lines of the module list run until the "CPU:" line of the report
            if not msg.startswith('CPU:'):
                continue
            skipping_modules = False
        out.append(f'{ts} {ident}: {kjournal.redact(msg)}')
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--boot', default='-1')
    ap.add_argument('--since')
    ap.add_argument('--until')
    ap.add_argument('--input')
    args = ap.parse_args()

    entries = list(kjournal.parse(read_lines(args)))
    items = split_blocks(entries)

    dropped = collections.Counter()
    shape_total = collections.Counter()
    shape_first, shape_last = {}, {}
    printed = collections.Counter()
    seen_blocks = {}
    body = []
    n_blocks = 0
    for kind, payload in items:
        if kind == 'block':
            n_blocks += 1
            sig = block_signature(payload)
            if sig in seen_blocks:
                body.append(f'{payload[0][0]} [trace block identical to block #{seen_blocks[sig]} '
                            f'(same first line shape and call-trace functions), {len(payload)} lines omitted]')
            else:
                seen_blocks[sig] = n_blocks
                body.append(f'----- trace block #{n_blocks} -----')
                body.extend(render_block(payload))
                body.append(f'----- end of trace block #{n_blocks} -----')
            continue
        ts, ident, msg = payload
        if not KEEP_RE.search(msg):
            src = msg.split(':', 1)[0].split(' ', 1)[0] or ident
            src = re.sub(r'\d+', 'N', src)
            dropped[src] += 1
            continue
        shp = kjournal.shape(msg)
        shape_total[shp] += 1
        shape_first.setdefault(shp, ts)
        shape_last[shp] = ts
        if printed[shp] < KEEP_PER_SHAPE:
            printed[shp] += 1
            body.append(f'{ts} {ident}: {kjournal.redact(msg)}')

    rpc = sum(1 for e in entries if 'rpcSendMessage failed' in e[2])
    progress = sum(1 for e in entries if 'Error while waiting for GPU progress' in e[2])

    print('# Sanitized kernel-journal excerpt (generated by docs/evidence/tools/extract_incident.py)')
    print(f'# Source: journalctl -b {args.boot} -k -o short-iso --since "{args.since}" --until "{args.until}"'
          if not args.input else f'# Source: {os.path.basename(args.input)}')
    print('# Times: local wall-clock as rendered by journalctl; hostname column and UTC offset removed.')
    print(f'# Input lines parsed: {len(entries)}; trace blocks: {n_blocks} '
          f'(distinct: {len(seen_blocks)}); kept-subsystem lines: {sum(shape_total.values())}; '
          f'dropped unrelated lines: {sum(dropped.values())}')
    print('# Dropped unrelated lines by source: ' +
          ', '.join(f'{k}={v}' for k, v in sorted(dropped.items(), key=lambda kv: -kv[1])))
    print(f'# rpcSendMessage-failed lines in window (all variants, inside and outside trace blocks): {rpc}')
    print(f'# "Error while waiting for GPU progress" lines in window: {progress}')
    print(f'# Rule: first {KEEP_PER_SHAPE} lines of each message shape are printed; counts of the rest are at the end.')
    print()
    for line in body:
        print(line)
    print()
    print(f'# Message shapes with more than {KEEP_PER_SHAPE} lines (shape: digits -> N, hex -> X/H)')
    print('# total | first | last | shape')
    for shp, c in sorted(shape_total.items(), key=lambda kv: -kv[1]):
        if c > KEEP_PER_SHAPE:
            print(f'# {c} | {shape_first[shp]} | {shape_last[shp]} | {kjournal.redact(shp)}')


if __name__ == '__main__':
    main()
